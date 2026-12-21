#pragma once

#include <cstdint>
#include <cstddef>

class JpegYuvDecoder {
public:
    static bool decodeToYUV420(const uint8_t* jpegData, size_t jpegSize,
                                uint8_t* dstYuv, uint16_t expectedW, uint16_t expectedH);
};
