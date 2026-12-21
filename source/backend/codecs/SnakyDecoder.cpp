#include "SnakyDecoder.hpp"
#include "AdpcmDecoder.hpp"
#include <string.h>
#include <malloc.h>
#include <algorithm>

SnakyDecoder::SnakyDecoder() {
    for (int i = 0; i < RING_SIZE; i++) {
        decodeBuf[i] = nullptr;
        ringFrameIds[i] = -1;
    }
    memset(&zstream, 0, sizeof(zstream));
    compressedBuf.resize(512 * 1024);
    uncompressedBuf.resize(PADDED_WIDTH * PADDED_HEIGHT * 3);
}

SnakyDecoder::~SnakyDecoder() {
    close();
}

bool SnakyDecoder::open(const std::string& videoPath, bool includeAudio) {
    close();
    path = videoPath;
    includeAudioTrack = includeAudio;

    file = fopen(path.c_str(), "rb");
    if (!file) {
        return false;
    }

    setvbuf(file, nullptr, _IOFBF, 512 * 1024);

    uint8_t magic8[8] = {};
    if (fread(magic8, 1, 8, file) == 8 && memcmp(magic8, "SNKY", 4) != 0 &&
        (memcmp(magic8 + 4, "ftyp", 4) == 0 || memcmp(magic8 + 4, "moov", 4) == 0 || memcmp(magic8 + 4, "mdat", 4) == 0)) {
        if (mp4Demuxer.parse(file)) {
            isMp4 = true;
            width = (mp4Demuxer.getWidth() / 8) * 8;
            height = (mp4Demuxer.getHeight() / 8) * 8;
            if (width == 0) width = mp4Demuxer.getWidth();
            if (height == 0) height = mp4Demuxer.getHeight();
            fps = mp4Demuxer.getFps();
            format = 3; // YUV420 planar -> hardware Y2R
            totalFrames = mp4Demuxer.getVideoSampleCount();
            hasAudio = false;
            if (includeAudioTrack && mp4Demuxer.hasAudioTrack() && mp4Demuxer.getAudioObjectType() == 0xDD) {
                hasAudio = initMp4VorbisAudio();
            }
            fseek(file, 0, SEEK_SET);
        }
    } else {
        fseek(file, 0, SEEK_SET);
        readHeader();
    }

    if (width == 0 || height == 0) {
        fclose(file);
        file = nullptr;
        mp4Demuxer.clear();
        isMp4 = false;
        return false;
    }

    // Allocate linear buffers in 3DS FCRAM (YUV420 uses exact planar size, RGB uses 512x256 pitch)
    size_t bufBytes = 0;
    if (format == 3) {
        bufBytes = (size_t)width * height + ((size_t)(width / 2) * (height / 2)) * 2;
        y2rInitialized = R_SUCCEEDED(y2rInit());
        if (y2rInitialized) {
            Y2RU_GetTransferEndEvent(&y2rEndEvent);
        }
    } else {
        size_t bpp = (format == 2) ? 3 : 2;
        bufBytes = PADDED_WIDTH * PADDED_HEIGHT * bpp;
    }
    for (int i = 0; i < RING_SIZE; i++) {
        decodeBuf[i] = (uint16_t*)linearAlloc(bufBytes);
        if (decodeBuf[i]) memset(decodeBuf[i], 0, bufBytes);
        ringFrameIds[i] = -1;
    }

    // Initialize persistent zlib inflater
    if (isZlib) {
        zstream.zalloc = Z_NULL;
        zstream.zfree = Z_NULL;
        zstream.opaque = Z_NULL;
        zstream.avail_in = 0;
        zstream.next_in = Z_NULL;
        if (inflateInit(&zstream) == Z_OK) {
            zstreamInitialized = true;
        }
    }

    // Initialize NDSP audio buffer if present & requested
    if (hasAudio && includeAudioTrack) {
        ndspChnSetPaused(5, true);
        ndspChnReset(5);
        ndspChnSetInterp(5, NDSP_INTERP_LINEAR);
        ndspChnSetRate(5, audioRate);
        ndspChnSetFormat(5, channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);

        int maxChunkSamples = std::max((int)(audioRate / 5), 4096);
        audioBufferData = (int16_t*)linearAlloc(maxChunkSamples * channels * 2 * AUDIO_BUF_COUNT);

        float mix[12];
        memset(mix, 0, sizeof(mix));
        mix[0] = 1.0f;
        mix[1] = 1.0f;
        ndspChnSetMix(5, mix);
        ndspChnSetPaused(5, false);

        memset(waveBuf, 0, sizeof(waveBuf));
        for (int i = 0; i < AUDIO_BUF_COUNT; i++) {
            waveBuf[i].data_vaddr = &audioBufferData[i * maxChunkSamples * channels];
            waveBuf[i].status = NDSP_WBUF_FREE;
        }
    }

    LightLock_Init(&decodeLock);
    LightEvent_Init(&eventDecodeRequest, RESET_ONESHOT);

    return true;
}

void SnakyDecoder::start() {
    if (!file || threadRunning) return;

    threadRunning = true;
    writeIdx = 0;
    readIdx = 0;
    ringCount = 0;
    lockedReadIdx = -1;
    currentFrame = 0;
    audioSamplesPlayed = 0;
    videoEnded = false;
    skipToNextKey = false;
    adpcmState.predictor = 0;
    adpcmState.stepIndex = 0;
    adpcmStateR.predictor = 0;
    adpcmStateR.stepIndex = 0;

    // Prefer affinity Core 1 (SysCore with up to 80% CPU limit) so video decoding doesn't starve the main gameplay core
    decodeThread = threadCreate(threadMain, this, 32 * 1024, 0x22, 1, false);
    if (!decodeThread) {
        // Fallback to ANY core if Core 1 not allowed in current environment
        decodeThread = threadCreate(threadMain, this, 32 * 1024, 0x28, -2, false);
    }
}

void SnakyDecoder::stop() {
    threadRunning = false;
    LightEvent_Signal(&eventDecodeRequest);
    if (decodeThread) {
        threadJoin(decodeThread, 2000000000ULL); // 2s safe timeout
        threadFree(decodeThread);
        decodeThread = nullptr;
    }
}

void SnakyDecoder::close() {
    stop();

    if (vorbisInitialized) {
        vorbis_block_clear(&vBlock);
        vorbis_dsp_clear(&vDsp);
        vorbis_comment_clear(&vComment);
        vorbis_info_clear(&vInfo);
        vorbisInitialized = false;
    }
    mp4AudioIdx = 0;
    mp4AudioSamplesDecoded = 0;
    mp4PacketSeq = 0;

    if (y2rInitialized) {
        y2rExit();
        y2rInitialized = false;
        y2rEndEvent = 0;
    }
    isMp4 = false;
    mp4Demuxer.clear();

    if (zstreamInitialized) {
        inflateEnd(&zstream);
        zstreamInitialized = false;
    }

    if (file) {
        fclose(file);
        file = nullptr;
    }

    for (int i = 0; i < RING_SIZE; i++) {
        if (decodeBuf[i]) {
            linearFree(decodeBuf[i]);
            decodeBuf[i] = nullptr;
        }
        ringFrameIds[i] = -1;
    }

    if (hasAudio && includeAudioTrack && audioBufferData) {
        ndspChnWaveBufClear(5);
        linearFree(audioBufferData);
        audioBufferData = nullptr;
    }
}

void SnakyDecoder::readHeader() {
    char magic[4];
    if (fread(magic, 1, 4, file) != 4) return;
    if (strncmp(magic, "SNKY", 4) != 0) return;

    uint16_t version;
    fread(&version, 2, 1, file);
    isZlib = (version >= 0x0200);
    isBlockCodec = (version >= 0x0300);
    fread(&width, 2, 1, file);
    fread(&height, 2, 1, file);
    fread(&fps, 1, 1, file);
    fread(&format, 1, 1, file);
    fread(&totalFrames, 4, 1, file);

    fread(&audioRate, 2, 1, file);
    fread(&channels, 1, 1, file);
    fread(&audioFormat, 1, 1, file);

    uint32_t offsets[3];
    fread(offsets, 4, 3, file);

    hasAudio = (audioFormat == 1 || audioFormat == 2);
}

float SnakyDecoder::getAudioMasterTime(float fallbackTimer) {
    if (!hasAudio || !includeAudioTrack) return fallbackTimer;
    updateAudioTracking();
    LightLock_Lock(&decodeLock);
    uint64_t samples = audioSamplesPlayed;
    LightLock_Unlock(&decodeLock);
    uint32_t pos = ndspChnGetSamplePos(5);
    return (float)(samples + pos) / (float)audioRate;
}

void SnakyDecoder::updateAudioTracking() {
    if (!hasAudio || !includeAudioTrack) return;
    LightLock_Lock(&decodeLock);
    for (int i = 0; i < AUDIO_BUF_COUNT; i++) {
        if (waveBuf[i].status == NDSP_WBUF_DONE) {
            audioSamplesPlayed += waveBuf[i].nsamples;
            waveBuf[i].status = NDSP_WBUF_FREE;
        }
    }
    LightLock_Unlock(&decodeLock);
}
//skibidi
void SnakyDecoder::setTargetFrame(int targetFrame) {
    targetFrameCached = targetFrame;
}

bool SnakyDecoder::getNextFrame(uint16_t** outBuffer, int& outFrameId, int& outRingSlot) {
    LightLock_Lock(&decodeLock);
    if (ringCount <= 0) {
        LightLock_Unlock(&decodeLock);
        return false;
    }

    outRingSlot = readIdx;
    readIdx = (readIdx + 1) % RING_SIZE;
    ringCount--;
    lockedReadIdx = outRingSlot;
    outBuffer[0] = decodeBuf[outRingSlot];
    outFrameId = ringFrameIds[outRingSlot];
    LightLock_Unlock(&decodeLock);

    LightEvent_Signal(&eventDecodeRequest);
    return true;
}

void SnakyDecoder::releaseFrame(int slotIndex) {
    LightLock_Lock(&decodeLock);
    if (lockedReadIdx == slotIndex) {
        lockedReadIdx = -1;
    }
    LightLock_Unlock(&decodeLock);
    LightEvent_Signal(&eventDecodeRequest);
}

bool SnakyDecoder::initMp4VorbisAudio() {
    const auto& cfg = mp4Demuxer.getAudioConfig();
    if (cfg.size() < 6) return false;

    const uint8_t* pkts[3] = {};
    size_t lens[3] = {};
    if (cfg[0] == 2) {
        size_t pos = 1;
        for (int i = 0; i < 2; i++) {
            size_t len = 0;
            while (pos < cfg.size()) {
                uint8_t b = cfg[pos++];
                len += b;
                if (b < 255) break;
            }
            lens[i] = len;
        }
        if (pos + lens[0] + lens[1] > cfg.size()) return false;
        pkts[0] = cfg.data() + pos;
        pkts[1] = pkts[0] + lens[0];
        pkts[2] = pkts[1] + lens[1];
        lens[2] = cfg.size() - (pos + lens[0] + lens[1]);
    } else {
        size_t pos = 0;
        for (int i = 0; i < 3; i++) {
            if (pos + 2 > cfg.size()) return false;
            size_t len = ((size_t)cfg[pos] << 8) | cfg[pos + 1];
            pos += 2;
            if (pos + len > cfg.size()) return false;
            pkts[i] = cfg.data() + pos;
            lens[i] = len;
            pos += len;
        }
    }

    vorbis_info_init(&vInfo);
    vorbis_comment_init(&vComment);
    for (int i = 0; i < 3; i++) {
        ogg_packet op;
        memset(&op, 0, sizeof(op));
        op.packet = (unsigned char*)pkts[i];
        op.bytes = (long)lens[i];
        op.b_o_s = (i == 0) ? 1 : 0;
        op.packetno = i;
        if (vorbis_synthesis_headerin(&vInfo, &vComment, &op) != 0) {
            vorbis_comment_clear(&vComment);
            vorbis_info_clear(&vInfo);
            return false;
        }
    }

    if (vorbis_synthesis_init(&vDsp, &vInfo) != 0 || vorbis_block_init(&vDsp, &vBlock) != 0) {
        vorbis_dsp_clear(&vDsp);
        vorbis_comment_clear(&vComment);
        vorbis_info_clear(&vInfo);
        return false;
    }

    vorbisInitialized = true;
    audioRate = (uint16_t)vInfo.rate;
    channels = (uint8_t)std::max(1, std::min(2, vInfo.channels));
    audioFormat = 3;
    mp4AudioIdx = 0;
    mp4AudioSamplesDecoded = 0;
    mp4PacketSeq = 3;
    return true;
}

void SnakyDecoder::feedMp4AudioUpToFrame(int frameIdx) {
    if (!vorbisInitialized || !audioBufferData) return;
    uint32_t totalAud = mp4Demuxer.getAudioSampleCount();
    uint64_t targetSamples = (uint64_t)(((double)(frameIdx + 1) / (double)getFps()) * (double)audioRate);
    int maxBufSamples = std::max((int)(audioRate / 5), 4096);

    while (mp4AudioIdx < totalAud && mp4AudioSamplesDecoded < targetSamples) {
        int idx = -1;
        updateAudioTracking();
        for (int i = 0; i < AUDIO_BUF_COUNT; i++) {
            if (waveBuf[i].status == NDSP_WBUF_FREE) {
                idx = i;
                break;
            }
        }
        if (idx == -1) break;

        uint64_t off = 0;
        uint32_t sz = 0;
        if (!mp4Demuxer.getAudioSample(mp4AudioIdx++, off, sz) || sz == 0) continue;
        if (sz > mp4AudioPktBuf.size()) mp4AudioPktBuf.resize(sz);
        if (fseek(file, (long)off, SEEK_SET) != 0 || fread(mp4AudioPktBuf.data(), 1, sz, file) != sz) break;

        ogg_packet op;
        memset(&op, 0, sizeof(op));
        op.packet = mp4AudioPktBuf.data();
        op.bytes = (long)sz;
        op.packetno = mp4PacketSeq++;
        if (vorbis_synthesis(&vBlock, &op) == 0) {
            vorbis_synthesis_blockin(&vDsp, &vBlock);
        }

        ogg_int32_t** pcm = nullptr;
        int samplesOut = 0;
        int written = 0;
        int16_t* dst = waveBuf[idx].data_pcm16;
        while ((samplesOut = vorbis_synthesis_pcmout(&vDsp, &pcm)) > 0) {
            int take = std::min(samplesOut, maxBufSamples - written);
            for (int s = 0; s < take; s++) {
                for (int c = 0; c < channels; c++) {
                    int chIdx = (c < vInfo.channels) ? c : 0;
                    int32_t val = pcm[chIdx][s] >> 9;
                    if (val > 32767) val = 32767;
                    else if (val < -32768) val = -32768;
                    dst[(written + s) * channels + c] = (int16_t)val;
                }
            }
            vorbis_synthesis_read(&vDsp, take);
            written += take;
            if (written >= maxBufSamples) break;
        }
        if (written > 0) {
            waveBuf[idx].nsamples = (u32)written;
            DSP_FlushDataCache(dst, (u32)(written * channels * 2));
            ndspChnWaveBufAdd(5, &waveBuf[idx]);
            mp4AudioSamplesDecoded += (uint64_t)written;
        }
    }
}

void SnakyDecoder::decodeChunk() {
    if (!file) return;

    if (isMp4) {
        if (hasAudio && includeAudioTrack) {
            feedMp4AudioUpToFrame(currentFrame + 2);
        }
        if (currentFrame >= (int)totalFrames) {
            videoEnded = true;
            return;
        }
        if ((targetFrameCached - currentFrame) > RING_SIZE) {
            currentFrame++;
            return;
        }
        uint64_t off = 0;
        uint32_t sz = 0;
        if (!mp4Demuxer.getVideoSample((uint32_t)currentFrame, off, sz) || sz == 0) {
            currentFrame++;
            return;
        }
        if (sz > compressedBuf.size()) compressedBuf.resize(sz);
        if (fseek(file, (long)off, SEEK_SET) != 0 || fread(compressedBuf.data(), 1, sz, file) != sz) {
            videoEnded = true;
            return;
        }
        uint8_t* dstBytes = (uint8_t*)decodeBuf[writeIdx];
        if (!dstBytes) return;
        uint32_t totalBytes = (uint32_t)width * height + ((uint32_t)(width / 2) * (height / 2)) * 2;
        if (!JpegYuvDecoder::decodeToYUV420(compressedBuf.data(), sz, dstBytes, width, height)) {
            memset(dstBytes, 0, totalBytes);
        }
        GSPGPU_FlushDataCache(dstBytes, totalBytes);
        ringFrameIds[writeIdx] = currentFrame;
        LightLock_Lock(&decodeLock);
        writeIdx = (writeIdx + 1) % RING_SIZE;
        ringCount++;
        LightLock_Unlock(&decodeLock);
        currentFrame++;
        return;
    }

    // Read 4-byte chunk header (1 byte type + 3 bytes little-endian payload size) in one syscall
    uint32_t chunkHdr = 0;
    if (fread(&chunkHdr, 4, 1, file) != 1) {
        videoEnded = true;
        return;
    }
    uint8_t type = (uint8_t)(chunkHdr & 0xFF);
    uint32_t size = (chunkHdr >> 8) & 0xFFFFFF;

    if (type == 0x03) { // AUDIO
        if (hasAudio && includeAudioTrack) {
            int idx = -1;
            while (threadRunning) {
                updateAudioTracking();
                for (int i = 0; i < AUDIO_BUF_COUNT; i++) {
                    if (waveBuf[i].status == NDSP_WBUF_FREE) {
                        idx = i;
                        break;
                    }
                }
                if (idx != -1) break;
                svcSleepThread(1000000);
            }

            if (idx != -1) {
                if (audioFormat == 2) {
                    if (size > adpcmAudioBuf.size()) adpcmAudioBuf.resize(size);
                    fread(adpcmAudioBuf.data(), 1, size, file);
                    uint32_t samplesDecoded = 0;
                    if (channels == 2) {
                        AdpcmDecoder::decodeIMAStereo(adpcmAudioBuf.data(), size, waveBuf[idx].data_pcm16, samplesDecoded, adpcmState, adpcmStateR);
                    } else {
                        AdpcmDecoder::decodeIMA(adpcmAudioBuf.data(), size, waveBuf[idx].data_pcm16, samplesDecoded, adpcmState);
                    }
                    waveBuf[idx].nsamples = samplesDecoded / channels;
                } else {
                    size_t readBytes = fread(waveBuf[idx].data_pcm16, 1, size, file);
                    waveBuf[idx].nsamples = readBytes / (channels * 2);
                }
                DSP_FlushDataCache(waveBuf[idx].data_pcm16, waveBuf[idx].nsamples * channels * 2);
                ndspChnWaveBufAdd(5, &waveBuf[idx]);
            } else {
                fseek(file, size, SEEK_CUR);
            }
        } else {
            fseek(file, size, SEEK_CUR);
        }
    }
    else if (type == 0x01 || type == 0x02) { // VIDEO KEY (0x01) / DELTA (0x02)
        // Fast-seek through DELTA chunks when behind target frame
        if (type == 0x02 && skipToNextKey) {
            fseek(file, isZlib ? (size + 3) : size, SEEK_CUR);
            currentFrame++;
            return;
        }
        if (type == 0x01) skipToNextKey = false;

        uint8_t* data = nullptr;
        uint32_t uncompSize = 0;

        if (isZlib) {
            uint32_t uncompWord = 0;
            fread(&uncompWord, 3, 1, file);
            uncompSize = uncompWord & 0xFFFFFF;

            if (size > compressedBuf.size()) compressedBuf.resize(size);
            if (uncompSize > uncompressedBuf.size()) uncompressedBuf.resize(uncompSize);

            fread(compressedBuf.data(), 1, size, file);

            // Fast Inflation via persistent z_stream
            if (zstreamInitialized) {
                inflateReset(&zstream);
                zstream.next_in = compressedBuf.data();
                zstream.avail_in = size;
                zstream.next_out = uncompressedBuf.data();
                zstream.avail_out = uncompressedBuf.size();
                inflate(&zstream, Z_FINISH);
            } else {
                uLongf destLen = uncompSize;
                uncompress((Bytef*)uncompressedBuf.data(), &destLen, (const Bytef*)compressedBuf.data(), size);
            }

            data = uncompressedBuf.data();
        } else {
            if (size > uncompressedBuf.size()) uncompressedBuf.resize(size);
            fread(uncompressedBuf.data(), 1, size, file);
            data = uncompressedBuf.data();
            uncompSize = size;
        }

        uint8_t* end = data + uncompSize;
        uint16_t* destBase = decodeBuf[writeIdx];
        if (!destBase) return;

        // If KEY frame (0x01), clear padded frame buffer.
        // If DELTA frame (0x02), carry forward the previous frame buffer (only active height rows).
        size_t bpp = (format == 2) ? 3 : 2;
        size_t frameBufBytes = (format == 3)
            ? ((size_t)width * height + ((size_t)(width / 2) * (height / 2)) * 2)
            : (PADDED_WIDTH * height * bpp);
        if (type == 0x01) {
            memset(destBase, 0, frameBufBytes);
        } else if (type == 0x02) {
            int prevIdx = (writeIdx + RING_SIZE - 1) % RING_SIZE;
            if (decodeBuf[prevIdx] && decodeBuf[prevIdx] != destBase) {
                memcpy(destBase, decodeBuf[prevIdx], frameBufBytes);
            }
        }

        if (format == 3 && isBlockCodec) { // 8x8 YUV420 Macroblock + Motion Vector Codec (v0x0300)
            uint8_t* dstBytes = (uint8_t*)destBase;
            uint32_t ySize = (uint32_t)width * height;
            uint32_t halfW = width / 2;
            uint32_t halfH = height / 2;
            uint32_t uSize = halfW * halfH;
            uint32_t totalBytes = ySize + uSize * 2;
            uint32_t blocksX = width / 8;
            uint32_t blocksY = height / 8;
            uint32_t totalBlocks = blocksX * blocksY;

            int prevIdx = (writeIdx + RING_SIZE - 1) % RING_SIZE;
            const uint8_t* prevBytes = (type == 0x02 && decodeBuf[prevIdx] && decodeBuf[prevIdx] != destBase)
                ? (const uint8_t*)decodeBuf[prevIdx]
                : dstBytes;

            uint8_t* dstY = dstBytes;
            uint8_t* dstU = dstY + ySize;
            uint8_t* dstV = dstU + uSize;
            const uint8_t* prevY = prevBytes;
            const uint8_t* prevU = prevY + ySize;
            const uint8_t* prevV = prevU + uSize;

            uint32_t blkIdx = 0;
            while (data < end && blkIdx < totalBlocks) {
                uint8_t op = *data++;
                if (op == 0x00) break;

                if (op == 0x01) { // SKIP blocks
                    uint16_t count = *(uint16_t*)data;
                    data += 2;
                    blkIdx += count;
                } else if (op == 0x02) { // RAW 8x8 YUV420 blocks (96 bytes/block)
                    uint16_t count = *(uint16_t*)data;
                    data += 2;
                    for (uint16_t k = 0; k < count && blkIdx < totalBlocks; k++, blkIdx++) {
                        uint32_t bx = (blkIdx % blocksX) * 8;
                        uint32_t by = (blkIdx / blocksX) * 8;
                        uint32_t cx = bx >> 1;
                        uint32_t cy = by >> 1;
                        for (int r = 0; r < 8; r++) {
                            memcpy(dstY + (by + r) * width + bx, data + r * 8, 8);
                        }
                        data += 64;
                        for (int r = 0; r < 4; r++) {
                            memcpy(dstU + (cy + r) * halfW + cx, data + r * 4, 4);
                        }
                        data += 16;
                        for (int r = 0; r < 4; r++) {
                            memcpy(dstV + (cy + r) * halfW + cx, data + r * 4, 4);
                        }
                        data += 16;
                    }
                } else if (op == 0x03) { // MOTION blocks (count, dx, dy)
                    uint8_t count = *data++;
                    int8_t dx = (int8_t)*data++;
                    int8_t dy = (int8_t)*data++;
                    for (uint8_t k = 0; k < count && blkIdx < totalBlocks; k++, blkIdx++) {
                        int bx = (int)((blkIdx % blocksX) * 8);
                        int by = (int)((blkIdx / blocksX) * 8);
                        int sx = std::max(0, std::min((int)width - 8, bx + (int)dx));
                        int sy = std::max(0, std::min((int)height - 8, by + (int)dy));
                        for (int r = 0; r < 8; r++) {
                            memcpy(dstY + (by + r) * width + bx, prevY + (sy + r) * width + sx, 8);
                        }
                        int cx = bx >> 1, cy = by >> 1;
                        int scx = sx >> 1, scy = sy >> 1;
                        for (int r = 0; r < 4; r++) {
                            memcpy(dstU + (cy + r) * halfW + cx, prevU + (scy + r) * halfW + scx, 4);
                            memcpy(dstV + (cy + r) * halfW + cx, prevV + (scy + r) * halfW + scx, 4);
                        }
                    }
                } else {
                    break;
                }
            }

            GSPGPU_FlushDataCache(destBase, totalBytes);
        } else if (format == 3) { // Planar YUV420 (Y + U + V contiguous)
            uint8_t* dstBytes = (uint8_t*)destBase;
            uint32_t uSize = (uint32_t)(width / 2) * (height / 2);
            uint32_t totalBytes = (uint32_t)width * height + uSize * 2;
            uint32_t pos = 0;

            while (data < end) {
                uint8_t op = *data++;
                if (op == 0x00) break;

                if (op == 0x01) {
                    uint16_t count = *(uint16_t*)data;
                    data += 2;
                    pos += count;
                } else if (op == 0x02) {
                    uint16_t count = *(uint16_t*)data;
                    data += 2;
                    if (pos + count <= totalBytes) {
                        memcpy(dstBytes + pos, data, count);
                    }
                    pos += count;
                    data += count;
                }
            }

            GSPGPU_FlushDataCache(destBase, totalBytes);
        } else {
            // Fast Direct-Strided RLE Opcode Unpacker with zero per-chunk software division
            uint32_t currX = 0;
            uint32_t currY = 0;

            while (data < end) {
                uint8_t op = *data++;
                if (op == 0x00) break; // End of frame

                if (op == 0x01) { // SKIP - fast subtraction loop, zero division cycles
                    uint16_t count = *(uint16_t*)data;
                    data += 2;
                    currX += count;
                    while (currX >= width) {
                        currX -= width;
                        currY++;
                    }
                } else if (op == 0x02) { // COPY
                    uint16_t count = *(uint16_t*)data;
                    data += 2;

                    if (format == 1) { // RGB444 packed (12-bit / 1.5 bytes per pixel)
                        for (uint32_t k = 0; k < count; k += 2) {
                            uint16_t* rowPtr = destBase + (currY << 9);
                            if (k + 1 < count) { // Pair of pixels (3 bytes -> 2 GPU_RGBA4 pixels)
                                uint8_t b0 = data[0];
                                uint8_t b1 = data[1];
                                uint8_t b2 = data[2];
                                data += 3;

                                uint16_t p0 = (uint16_t)((b0 << 8) | (b1 & 0xF0) | 0x0F);
                                uint16_t p1 = (uint16_t)(((b1 & 0x0F) << 12) | (b2 << 4) | 0x0F);

                                rowPtr[currX] = p0;
                                currX++;
                                if (currX == width) { currX = 0; currY++; }

                                rowPtr = destBase + (currY << 9);
                                rowPtr[currX] = p1;
                                currX++;
                                if (currX == width) { currX = 0; currY++; }
                            } else { // Single trailing odd pixel (2 bytes -> 1 GPU_RGBA4 pixel)
                                uint8_t b0 = data[0];
                                uint8_t b1 = data[1];
                                data += 2;

                                uint16_t p0 = (uint16_t)((b0 << 8) | (b1 & 0xF0) | 0x0F);
                                rowPtr[currX] = p0;
                                currX++;
                                if (currX == width) { currX = 0; currY++; }
                            }
                        }
                    } else if (format == 2) { // RGB888 (24-bit BGR)
                        uint8_t* destBytes = (uint8_t*)destBase;
                        uint32_t copied = 0;
                        while (copied < count) {
                            uint32_t spaceInRow = width - currX;
                            uint32_t chunk = std::min((uint32_t)(count - copied), spaceInRow);

                            uint8_t* rowPtr = destBytes + ((currY << 9) + currX) * 3;
                            const uint8_t* srcPtr = data + (copied * 3);
                            memcpy(rowPtr, srcPtr, chunk * 3);

                            copied += chunk;
                            currX += chunk;
                            if (currX >= width) {
                                currX = 0;
                                currY++;
                            }
                        }
                        data += count * 3;
                    } else { // 16-bit per pixel formats (RGB565) - Fast strided unpack without inner software division
                        uint32_t copied = 0;
                        while (copied < count) {
                            uint32_t spaceInRow = width - currX;
                            uint32_t chunk = std::min((uint32_t)(count - copied), spaceInRow);

                            uint16_t* rowPtr = destBase + (currY << 9) + currX;
                            const uint16_t* srcPtr = (const uint16_t*)(data + (copied * 2));

                            if (chunk == 1) {
                                rowPtr[0] = srcPtr[0];
                            } else if (chunk == 2) {
                                rowPtr[0] = srcPtr[0];
                                rowPtr[1] = srcPtr[1];
                            } else if (chunk == 3) {
                                rowPtr[0] = srcPtr[0];
                                rowPtr[1] = srcPtr[1];
                                rowPtr[2] = srcPtr[2];
                            } else if (chunk == 4) {
                                rowPtr[0] = srcPtr[0];
                                rowPtr[1] = srcPtr[1];
                                rowPtr[2] = srcPtr[2];
                                rowPtr[3] = srcPtr[3];
                            } else {
                                memcpy(rowPtr, srcPtr, chunk * 2);
                            }

                            copied += chunk;
                            currX += chunk;
                            if (currX >= width) {
                                currX = 0;
                                currY++;
                            }
                        }
                        data += count * 2;
                    }
                }
            }

            // Flush CPU cache in decoder thread (Core 1) so main thread GPU transfer is immediate
            GSPGPU_FlushDataCache(destBase, PADDED_WIDTH * height * bpp);
        }

        ringFrameIds[writeIdx] = currentFrame;

        LightLock_Lock(&decodeLock);
        writeIdx = (writeIdx + 1) % RING_SIZE;
        ringCount++;
        LightLock_Unlock(&decodeLock);

        currentFrame++;
    } else {
        fseek(file, size, SEEK_CUR);
    }
}

bool SnakyDecoder::convertYUV420ToRGB565Tex(const uint8_t* yuvBuf, C3D_Tex* dstTex) {
    if (!yuvBuf || !dstTex || !dstTex->data || width == 0 || height == 0) return false;
    if (!y2rInitialized || (width % 8) != 0 || (height % 8) != 0) return false;

    uint32_t ySize = (uint32_t)width * height;
    uint32_t uSize = (uint32_t)(width / 2) * (height / 2);
    const uint8_t* yPtr = yuvBuf;
    const uint8_t* uPtr = yPtr + ySize;
    const uint8_t* vPtr = uPtr + uSize;

    Y2RU_ConversionParams params;
    memset(&params, 0, sizeof(params));
    params.input_format = INPUT_YUV420_INDIV_8;
    params.output_format = OUTPUT_RGB_16_565;
    params.rotation = ROTATION_NONE;
    params.block_alignment = BLOCK_8_BY_8;
    params.input_line_width = width;
    params.input_lines = height;
    params.standard_coefficient = COEFFICIENT_ITU_R_BT_601;
    params.alpha = 0xFF;

    Y2RU_SetConversionParams(&params);
    Y2RU_SetTransferEndInterrupt(true);
    Y2RU_SetSendingY(yPtr, ySize, width, 0);
    Y2RU_SetSendingU(uPtr, uSize, width / 2, 0);
    Y2RU_SetSendingV(vPtr, uSize, width / 2, 0);
    Y2RU_SetReceiving(dstTex->data, width * height * 2, width * 8 * 2, (PADDED_WIDTH - width) * 8 * 2);
    Y2RU_StartConversion();

    if (y2rEndEvent) {
        svcWaitSynchronization(y2rEndEvent, 50000000ULL);
    } else {
        bool busy = true;
        while (busy) {
            Y2RU_IsBusyConversion(&busy);
            if (busy) svcSleepThread(50000);
        }
    }
    return true;
}

void SnakyDecoder::threadMain(void* arg) {
    SnakyDecoder* self = (SnakyDecoder*)arg;

    while (self->threadRunning) {
        if (self->isPaused) {
            svcSleepThread(1000000);
            continue;
        }

        if (self->videoEnded) {
            bool audioPlaying = false;
            if (self->hasAudio && self->includeAudioTrack) {
                self->updateAudioTracking();
                for (int i = 0; i < AUDIO_BUF_COUNT; i++) {
                    if (self->waveBuf[i].status != NDSP_WBUF_FREE) {
                        audioPlaying = true;
                    }
                }
            }
            if (!audioPlaying) {
                break;
            }
            svcSleepThread(1000000);
            continue;
        }

        bool canWrite = false;
        LightLock_Lock(&self->decodeLock);
        canWrite = (self->ringCount < RING_SIZE) && (self->writeIdx != self->lockedReadIdx);
        LightLock_Unlock(&self->decodeLock);

        if (canWrite) {
            // Trigger skip flag when decoder thread is behind target frame
            self->skipToNextKey = (self->targetFrameCached - self->currentFrame) > RING_SIZE;
            self->decodeChunk();
        } else {
            LightEvent_Wait(&self->eventDecodeRequest);
            LightEvent_Clear(&self->eventDecodeRequest);
        }
    }
}
