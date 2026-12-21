#pragma once

#include <cstdint>
#include <cstdio>
#include <vector>
#include <string>

class Mp4Demuxer {
public:
    struct SampleLocation {
        uint64_t offset = 0;
        uint32_t size = 0;
    };

    bool parse(FILE* file);
    void clear();

    bool isValid() const { return valid && !videoSamples.empty(); }
    uint16_t getWidth() const { return width; }
    uint16_t getHeight() const { return height; }
    uint8_t getFps() const { return fps > 0 ? fps : 24; }
    uint32_t getVideoCodecFourcc() const { return videoCodec; }
    uint8_t getMp4vObjectType() const { return mp4vObjectType; }

    uint32_t getVideoSampleCount() const { return (uint32_t)videoSamples.size(); }
    bool getVideoSample(uint32_t idx, uint64_t& outOffset, uint32_t& outSize) const;

    bool hasAudioTrack() const { return !audioSamples.empty(); }
    uint16_t getAudioRate() const { return audioRate; }
    uint8_t getAudioChannels() const { return audioChannels; }
    uint8_t getAudioObjectType() const { return audioObjType; }
    const std::vector<uint8_t>& getAudioConfig() const { return audioConfig; }
    uint32_t getAudioSampleCount() const { return (uint32_t)audioSamples.size(); }
    bool getAudioSample(uint32_t idx, uint64_t& outOffset, uint32_t& outSize) const;

private:
    bool valid = false;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t fps = 24;
    uint32_t videoCodec = 0;
    uint8_t mp4vObjectType = 0;
    std::vector<SampleLocation> videoSamples;

    uint16_t audioRate = 32000;
    uint8_t audioChannels = 2;
    uint8_t audioObjType = 0;
    std::vector<uint8_t> audioConfig;
    std::vector<SampleLocation> audioSamples;

    struct TrackParseState {
        bool isVideo = false;
        bool isAudio = false;
        uint16_t width = 0;
        uint16_t height = 0;
        uint16_t audioRate = 0;
        uint8_t audioChannels = 0;
        uint32_t codec = 0;
        uint8_t objType = 0;
        std::vector<uint8_t> config;
        uint32_t timescale = 0;
        uint32_t firstSampleDelta = 0;
        std::vector<uint32_t> sampleSizes;
        uint32_t constSampleSize = 0;
        uint32_t sampleCount = 0;
        std::vector<uint64_t> chunkOffsets;
        struct StscEntry { uint32_t firstChunk; uint32_t samplesPerChunk; };
        std::vector<StscEntry> stsc;
    };

    static uint16_t readBE16(FILE* f);
    static uint32_t readBE32(FILE* f);
    static uint64_t readBE64(FILE* f);
    static constexpr uint32_t fourcc(char a, char b, char c, char d) {
        return ((uint32_t)(uint8_t)a << 24) | ((uint32_t)(uint8_t)b << 16) |
               ((uint32_t)(uint8_t)c << 8) | (uint32_t)(uint8_t)d;
    }

    void parseContainer(FILE* f, uint64_t endPos, TrackParseState* trk);
    void parseStsd(FILE* f, uint64_t endPos, TrackParseState* trk);
    void buildSampleTable(const TrackParseState& trk);
};
