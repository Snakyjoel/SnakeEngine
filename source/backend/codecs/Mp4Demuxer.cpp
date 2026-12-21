#include "Mp4Demuxer.hpp"
#include <algorithm>
#include <cstring>

uint16_t Mp4Demuxer::readBE16(FILE* f) {
    uint8_t b[2] = {0, 0};
    fread(b, 1, 2, f);
    return ((uint16_t)b[0] << 8) | b[1];
}

uint32_t Mp4Demuxer::readBE32(FILE* f) {
    uint8_t b[4] = {0, 0, 0, 0};
    fread(b, 1, 4, f);
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

uint64_t Mp4Demuxer::readBE64(FILE* f) {
    uint64_t hi = readBE32(f);
    uint64_t lo = readBE32(f);
    return (hi << 32) | lo;
}

void Mp4Demuxer::clear() {
    valid = false;
    width = 0;
    height = 0;
    fps = 24;
    videoCodec = 0;
    mp4vObjectType = 0;
    videoSamples.clear();
    audioRate = 32000;
    audioChannels = 2;
    audioObjType = 0;
    audioConfig.clear();
    audioSamples.clear();
}

bool Mp4Demuxer::getVideoSample(uint32_t idx, uint64_t& outOffset, uint32_t& outSize) const {
    if (idx >= videoSamples.size()) return false;
    outOffset = videoSamples[idx].offset;
    outSize = videoSamples[idx].size;
    return true;
}

bool Mp4Demuxer::getAudioSample(uint32_t idx, uint64_t& outOffset, uint32_t& outSize) const {
    if (idx >= audioSamples.size()) return false;
    outOffset = audioSamples[idx].offset;
    outSize = audioSamples[idx].size;
    return true;
}

bool Mp4Demuxer::parse(FILE* file) {
    clear();
    if (!file) return false;

    fseek(file, 0, SEEK_END);
    uint64_t fileSize = (uint64_t)ftell(file);
    fseek(file, 0, SEEK_SET);

    parseContainer(file, fileSize, nullptr);
    return isValid();
}

void Mp4Demuxer::parseContainer(FILE* f, uint64_t endPos, TrackParseState* trk) {
    while ((uint64_t)ftell(f) + 8 <= endPos) {
        uint64_t boxStart = (uint64_t)ftell(f);
        uint32_t size32 = readBE32(f);
        uint32_t type = readBE32(f);
        uint64_t headerSize = 8;
        uint64_t boxSize = size32;

        if (size32 == 1) {
            if (boxStart + 16 > endPos) break;
            boxSize = readBE64(f);
            headerSize = 16;
        } else if (size32 == 0) {
            boxSize = endPos - boxStart;
        }
        if (boxSize < headerSize || boxStart + boxSize > endPos) break;
        uint64_t boxEnd = boxStart + boxSize;

        if (type == fourcc('m','o','o','v') || type == fourcc('m','d','i','a') ||
            type == fourcc('m','i','n','f') || type == fourcc('s','t','b','l')) {
            parseContainer(f, boxEnd, trk);
        } else if (type == fourcc('t','r','a','k')) {
            TrackParseState localTrk;
            parseContainer(f, boxEnd, &localTrk);
            if ((localTrk.isVideo && !valid) || (localTrk.isAudio && audioSamples.empty())) {
                buildSampleTable(localTrk);
            }
        } else if (trk && type == fourcc('h','d','l','r')) {
            fseek(f, (long)(boxStart + headerSize + 8), SEEK_SET);
            uint32_t handler = readBE32(f);
            if (handler == fourcc('v','i','d','e')) trk->isVideo = true;
            else if (handler == fourcc('s','o','u','n')) trk->isAudio = true;
        } else if (trk && type == fourcc('m','d','h','d')) {
            uint8_t ver = 0;
            fread(&ver, 1, 1, f);
            fseek(f, 3, SEEK_CUR);
            fseek(f, (ver == 1) ? 16 : 8, SEEK_CUR);
            trk->timescale = readBE32(f);
        } else if (trk && type == fourcc('s','t','s','d')) {
            parseStsd(f, boxEnd, trk);
        } else if (trk && type == fourcc('s','t','t','s')) {
            fseek(f, 4, SEEK_CUR);
            uint32_t count = readBE32(f);
            if (count > 0) {
                readBE32(f); // sampleCount
                trk->firstSampleDelta = readBE32(f);
            }
        } else if (trk && type == fourcc('s','t','s','z')) {
            fseek(f, 4, SEEK_CUR);
            trk->constSampleSize = readBE32(f);
            trk->sampleCount = readBE32(f);
            if (trk->constSampleSize == 0 && trk->sampleCount > 0 && trk->sampleCount < 1000000) {
                trk->sampleSizes.resize(trk->sampleCount);
                for (uint32_t i = 0; i < trk->sampleCount; i++) {
                    trk->sampleSizes[i] = readBE32(f);
                }
            }
        } else if (trk && type == fourcc('s','t','s','c')) {
            fseek(f, 4, SEEK_CUR);
            uint32_t count = readBE32(f);
            if (count < 1000000) {
                trk->stsc.resize(count);
                for (uint32_t i = 0; i < count; i++) {
                    trk->stsc[i].firstChunk = readBE32(f);
                    trk->stsc[i].samplesPerChunk = readBE32(f);
                    readBE32(f); // sampleDescIdx
                }
            }
        } else if (trk && type == fourcc('s','t','c','o')) {
            fseek(f, 4, SEEK_CUR);
            uint32_t count = readBE32(f);
            if (count < 1000000) {
                trk->chunkOffsets.resize(count);
                for (uint32_t i = 0; i < count; i++) {
                    trk->chunkOffsets[i] = readBE32(f);
                }
            }
        } else if (trk && type == fourcc('c','o','6','4')) {
            fseek(f, 4, SEEK_CUR);
            uint32_t count = readBE32(f);
            if (count < 1000000) {
                trk->chunkOffsets.resize(count);
                for (uint32_t i = 0; i < count; i++) {
                    trk->chunkOffsets[i] = readBE64(f);
                }
            }
        }

        fseek(f, (long)boxEnd, SEEK_SET);
    }
}

void Mp4Demuxer::parseStsd(FILE* f, uint64_t endPos, TrackParseState* trk) {
    fseek(f, 4, SEEK_CUR);
    uint32_t entryCount = readBE32(f);
    if (entryCount == 0 || (uint64_t)ftell(f) + 8 > endPos) return;

    uint64_t entryStart = (uint64_t)ftell(f);
    uint32_t entrySize = readBE32(f);
    uint32_t codec = readBE32(f);
    if (entrySize < 8 || entryStart + entrySize > endPos) return;

    trk->codec = codec;
    if (trk->isVideo && entrySize >= 36) {
        fseek(f, (long)(entryStart + 32), SEEK_SET);
        trk->width = readBE16(f);
        trk->height = readBE16(f);
    } else if (trk->isAudio && entrySize >= 36) {
        fseek(f, (long)(entryStart + 24), SEEK_SET);
        trk->audioChannels = (uint8_t)readBE16(f);
        fseek(f, (long)(entryStart + 32), SEEK_SET);
        trk->audioRate = (uint16_t)(readBE32(f) >> 16);
    }

    size_t childOff = trk->isAudio ? 36 : 86;
    if (entryStart + childOff < entryStart + entrySize) {
        fseek(f, (long)(entryStart + childOff), SEEK_SET);
        while ((uint64_t)ftell(f) + 8 <= entryStart + entrySize) {
            uint64_t subStart = (uint64_t)ftell(f);
            uint32_t subSz = readBE32(f);
            uint32_t subType = readBE32(f);
            if (subSz < 8 || subStart + subSz > entryStart + entrySize) break;
            if (subType == fourcc('e','s','d','s') && subSz > 16) {
                std::vector<uint8_t> esds(subSz - 8);
                fread(esds.data(), 1, esds.size(), f);
                for (size_t i = 0; i + 2 < esds.size(); i++) {
                    if (esds[i] == 0x04) {
                        size_t j = i + 1;
                        while (j < esds.size() && (esds[j] & 0x80)) j++;
                        if (j + 1 < esds.size()) trk->objType = esds[j + 1];
                    } else if (esds[i] == 0x05) {
                        size_t j = i + 1;
                        uint32_t len = 0;
                        int cnt = 0;
                        while (j < esds.size() && cnt < 4) {
                            uint8_t b = esds[j++];
                            len = (len << 7) | (b & 0x7F);
                            cnt++;
                            if (!(b & 0x80)) break;
                        }
                        if (len > 0 && j + len <= esds.size()) {
                            trk->config.assign(esds.begin() + j, esds.begin() + j + len);
                        }
                        break;
                    }
                }
            }
            fseek(f, (long)(subStart + subSz), SEEK_SET);
        }
    }
}

void Mp4Demuxer::buildSampleTable(const TrackParseState& trk) {
    if (trk.sampleCount == 0 || trk.chunkOffsets.empty() || trk.stsc.empty()) {
        return;
    }
    if (trk.isVideo && (trk.width == 0 || trk.height == 0)) {
        return;
    }

    std::vector<SampleLocation> outSamples(trk.sampleCount);
    uint32_t sampleIdx = 0;
    uint32_t numChunks = (uint32_t)trk.chunkOffsets.size();

    for (uint32_t stscIdx = 0; stscIdx < trk.stsc.size() && sampleIdx < trk.sampleCount; stscIdx++) {
        uint32_t startChunk = trk.stsc[stscIdx].firstChunk - 1;
        uint32_t endChunk = (stscIdx + 1 < trk.stsc.size()) ? (trk.stsc[stscIdx + 1].firstChunk - 1) : numChunks;
        endChunk = std::min(endChunk, numChunks);
        uint32_t spc = trk.stsc[stscIdx].samplesPerChunk;

        for (uint32_t c = startChunk; c < endChunk && sampleIdx < trk.sampleCount; c++) {
            uint64_t off = trk.chunkOffsets[c];
            for (uint32_t s = 0; s < spc && sampleIdx < trk.sampleCount; s++) {
                uint32_t sz = trk.constSampleSize ? trk.constSampleSize : trk.sampleSizes[sampleIdx];
                outSamples[sampleIdx].offset = off;
                outSamples[sampleIdx].size = sz;
                off += sz;
                sampleIdx++;
            }
        }
    }

    if (sampleIdx < trk.sampleCount) {
        outSamples.resize(sampleIdx);
    }
    if (outSamples.empty()) return;

    if (trk.isVideo) {
        width = trk.width;
        height = trk.height;
        videoCodec = trk.codec;
        mp4vObjectType = trk.objType;
        if (trk.timescale > 0 && trk.firstSampleDelta > 0) {
            uint32_t calcFps = (trk.timescale + trk.firstSampleDelta / 2) / trk.firstSampleDelta;
            fps = (uint8_t)std::max<uint32_t>(1, std::min<uint32_t>(60, calcFps));
        }
        videoSamples = std::move(outSamples);
        valid = true;
    } else if (trk.isAudio) {
        audioRate = trk.audioRate ? trk.audioRate : 32000;
        audioChannels = trk.audioChannels ? trk.audioChannels : 2;
        audioObjType = trk.objType;
        audioConfig = trk.config;
        audioSamples = std::move(outSamples);
    }
}
