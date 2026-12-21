#include "JpegYuvDecoder.hpp"
#include <algorithm>
#include <cstring>

namespace {

static const uint8_t kZigZag[64] = {
    0,  1,  8, 16,  9,  2,  3, 10,
   17, 24, 32, 25, 18, 11,  4,  5,
   12, 19, 26, 33, 40, 48, 41, 34,
   27, 20, 13,  6,  7, 14, 21, 28,
   35, 42, 49, 56, 57, 50, 43, 36,
   29, 22, 15, 23, 30, 37, 44, 51,
   58, 59, 52, 45, 38, 31, 39, 46,
   53, 60, 61, 54, 47, 55, 62, 63
};

struct HuffTable {
    uint8_t bits[17] = {};
    uint8_t vals[256] = {};
    int maxCode[18] = {};
    int minCode[18] = {};
    int valPtr[18] = {};
    uint8_t fastLen[256] = {};
    uint8_t fastVal[256] = {};
    bool valid = false;

    void build() {
        memset(fastLen, 0, sizeof(fastLen));
        int code = 0;
        int k = 0;
        for (int len = 1; len <= 16; len++) {
            valPtr[len] = k;
            minCode[len] = code;
            if (bits[len] > 0) {
                for (int j = 0; j < bits[len] && len <= 8; j++) {
                    int symCode = code + j;
                    int shift = 8 - len;
                    int base = symCode << shift;
                    int count = 1 << shift;
                    uint8_t v = vals[k + j];
                    for (int m = 0; m < count; m++) {
                        fastLen[base + m] = (uint8_t)len;
                        fastVal[base + m] = v;
                    }
                }
                code += bits[len];
                maxCode[len] = code - 1;
                k += bits[len];
            } else {
                maxCode[len] = -1;
            }
            code <<= 1;
        }
        valid = true;
    }
};

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    uint32_t buf = 0;
    int bitsLeft = 0;
    bool eoi = false;

    void init(const uint8_t* p, size_t len) {
        data = p;
        size = len;
        pos = 0;
        buf = 0;
        bitsLeft = 0;
        eoi = false;
    }

    void resetAligned() {
        buf = 0;
        bitsLeft = 0;
        eoi = false;
    }

    bool fill(int n) {
        while (bitsLeft < n) {
            if (eoi || pos >= size) {
                eoi = true;
                buf <<= 8;
                bitsLeft += 8;
                continue;
            }
            uint8_t b = data[pos++];
            if (b == 0xFF) {
                if (pos < size && data[pos] == 0x00) {
                    pos++;
                } else if (pos < size && data[pos] >= 0xD0 && data[pos] <= 0xD7) {
                    pos++;
                    continue;
                } else {
                    eoi = true;
                    buf <<= 8;
                    bitsLeft += 8;
                    continue;
                }
            }
            buf = (buf << 8) | b;
            bitsLeft += 8;
        }
        return true;
    }

    int getBits(int n) {
        if (n == 0) return 0;
        fill(n);
        bitsLeft -= n;
        return (int)((buf >> bitsLeft) & ((1u << n) - 1u));
    }

    int getBit() {
        fill(1);
        bitsLeft--;
        return (int)((buf >> bitsLeft) & 1u);
    }

    int decodeHuff(const HuffTable& ht) {
        fill(8);
        uint8_t top8 = (uint8_t)((buf >> (bitsLeft - 8)) & 0xFF);
        uint8_t fl = ht.fastLen[top8];
        if (fl > 0) {
            bitsLeft -= fl;
            return ht.fastVal[top8];
        }
        int code = getBits(8);
        for (int len = 9; len <= 16; len++) {
            int b = getBit();
            code = (code << 1) | b;
            if (ht.maxCode[len] >= 0 && code <= ht.maxCode[len]) {
                int idx = ht.valPtr[len] + (code - ht.minCode[len]);
                return ht.vals[idx];
            }
        }
        return -1;
    }

    static int extendSign(int val, int bits) {
        if (bits == 0) return 0;
        int vt = 1 << (bits - 1);
        return (val < vt) ? (val + ((-1) << bits) + 1) : val;
    }
};

// Fixed-point 8x8 IDCT (AAN/Loeffler style integer approximation)
static void idct8x8(int32_t* block, uint8_t* out, int stride) {
    // 1D pass on rows
    for (int i = 0; i < 8; i++) {
        int32_t* row = block + i * 8;
        if ((row[1] | row[2] | row[3] | row[4] | row[5] | row[6] | row[7]) == 0) {
            int32_t dc = row[0] << 3;
            row[0] = row[1] = row[2] = row[3] = row[4] = row[5] = row[6] = row[7] = dc;
            continue;
        }

        int32_t x0 = (row[0] << 11) + 128;
        int32_t x1 = row[4] << 11;
        int32_t x2 = row[6];
        int32_t x3 = row[2];
        int32_t x4 = row[1];
        int32_t x5 = row[7];
        int32_t x6 = row[5];
        int32_t x7 = row[3];

        int32_t x8 = 565 * (x4 + x5);
        x4 = x8 + 2276 * x4;
        x5 = x8 - 3406 * x5;
        x8 = 2408 * (x6 + x7);
        x6 = x8 - 799 * x6;
        x7 = x8 - 4017 * x7;

        x8 = x0 + x1;
        x0 -= x1;
        x1 = 1108 * (x3 + x2);
        x2 = x1 - 3784 * x2;
        x3 = x1 + 1568 * x3;
        x1 = x4 + x6;
        x4 -= x6;
        x6 = x5 + x7;
        x5 -= x7;

        x7 = x8 + x3;
        x8 -= x3;
        x3 = x0 + x2;
        x0 -= x2;
        x2 = (181 * (x4 + x5) + 128) >> 8;
        x4 = (181 * (x4 - x5) + 128) >> 8;

        row[0] = (x7 + x1) >> 8;
        row[1] = (x3 + x2) >> 8;
        row[2] = (x0 + x4) >> 8;
        row[3] = (x8 + x6) >> 8;
        row[4] = (x8 - x6) >> 8;
        row[5] = (x0 - x4) >> 8;
        row[6] = (x3 - x2) >> 8;
        row[7] = (x7 - x1) >> 8;
    }

    // 1D pass on columns
    for (int i = 0; i < 8; i++) {
        int32_t x0 = (block[8 * 0 + i] << 8) + 8192;
        int32_t x1 = block[8 * 4 + i] << 8;
        int32_t x2 = block[8 * 6 + i];
        int32_t x3 = block[8 * 2 + i];
        int32_t x4 = block[8 * 1 + i];
        int32_t x5 = block[8 * 7 + i];
        int32_t x6 = block[8 * 5 + i];
        int32_t x7 = block[8 * 3 + i];

        int32_t x8 = 565 * (x4 + x5) + 4;
        x4 = (x8 + 2276 * x4) >> 3;
        x5 = (x8 - 3406 * x5) >> 3;
        x8 = 2408 * (x6 + x7) + 4;
        x6 = (x8 - 799 * x6) >> 3;
        x7 = (x8 - 4017 * x7) >> 3;

        x8 = x0 + x1;
        x0 -= x1;
        x1 = 1108 * (x3 + x2) + 4;
        x2 = (x1 - 3784 * x2) >> 3;
        x3 = (x1 + 1568 * x3) >> 3;
        x1 = x4 + x6;
        x4 -= x6;
        x6 = x5 + x7;
        x5 -= x7;

        x7 = x8 + x3;
        x8 -= x3;
        x3 = x0 + x2;
        x0 -= x2;
        x2 = (181 * (x4 + x5) + 128) >> 8;
        x4 = (181 * (x4 - x5) + 128) >> 8;

        auto clampU8 = [](int32_t v) -> uint8_t {
            v = (v >> 14) + 128;
            return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        };

        out[0 * stride + i] = clampU8(x7 + x1);
        out[1 * stride + i] = clampU8(x3 + x2);
        out[2 * stride + i] = clampU8(x0 + x4);
        out[3 * stride + i] = clampU8(x8 + x6);
        out[4 * stride + i] = clampU8(x8 - x6);
        out[5 * stride + i] = clampU8(x0 - x4);
        out[6 * stride + i] = clampU8(x3 - x2);
        out[7 * stride + i] = clampU8(x7 - x1);
    }
}

static bool decodeBlock(BitReader& br, const HuffTable& dcHt, const HuffTable& acHt,
                        const uint8_t* qtab, int32_t& dcPred, int32_t* coeffs) {
    memset(coeffs, 0, sizeof(int32_t) * 64);
    int s = br.decodeHuff(dcHt);
    if (s < 0) return false;
    int diff = BitReader::extendSign(br.getBits(s & 0x0F), s & 0x0F);
    dcPred += diff;
    coeffs[0] = dcPred * (int32_t)qtab[0];

    int k = 1;
    while (k < 64) {
        int rs = br.decodeHuff(acHt);
        if (rs < 0) return false;
        if (rs == 0x00) break;
        int run = (rs >> 4) & 0x0F;
        int sz = rs & 0x0F;
        if (sz == 0) {
            if (run == 15) {
                k += 16;
                continue;
            }
            break;
        }
        k += run;
        if (k >= 64) break;
        int val = BitReader::extendSign(br.getBits(sz), sz);
        coeffs[kZigZag[k]] = val * (int32_t)qtab[k];
        k++;
    }
    return true;
}

} // namespace

bool JpegYuvDecoder::decodeToYUV420(const uint8_t* jpegData, size_t jpegSize,
                                     uint8_t* dstYuv, uint16_t expectedW, uint16_t expectedH) {
    if (!jpegData || jpegSize < 16 || !dstYuv || expectedW == 0 || expectedH == 0) return false;

    uint8_t qTables[4][64] = {};
    HuffTable dcTables[4];
    HuffTable acTables[4];
    uint16_t imgW = 0, imgH = 0;
    uint8_t numComp = 0;
    struct CompInfo {
        uint8_t id = 0, hSamp = 1, vSamp = 1, qId = 0;
        uint8_t dcId = 0, acId = 0;
        int32_t dcPred = 0;
    } comps[3];
    uint16_t restartInterval = 0;
    const uint8_t* scanData = nullptr;
    size_t scanSize = 0;

    size_t pos = 0;
    if (jpegData[0] != 0xFF || jpegData[1] != 0xD8) return false;
    pos = 2;

    while (pos + 2 <= jpegSize) {
        if (jpegData[pos] != 0xFF) { pos++; continue; }
        while (pos < jpegSize && jpegData[pos] == 0xFF) pos++;
        if (pos >= jpegSize) break;
        uint8_t marker = jpegData[pos++];
        if (marker == 0xD9) break;
        if (marker == 0x00 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (pos + 2 > jpegSize) break;
        uint16_t segLen = ((uint16_t)jpegData[pos] << 8) | jpegData[pos + 1];
        if (segLen < 2 || pos + segLen > jpegSize) break;
        const uint8_t* seg = jpegData + pos + 2;
        size_t segDataLen = segLen - 2;

        if (marker == 0xDB) { // DQT
            size_t p = 0;
            while (p + 1 <= segDataLen) {
                uint8_t pq = seg[p] >> 4;
                uint8_t tq = seg[p] & 0x0F;
                p++;
                if (pq == 0 && tq < 4 && p + 64 <= segDataLen) {
                    memcpy(qTables[tq], seg + p, 64);
                    p += 64;
                } else {
                    break;
                }
            }
        } else if (marker == 0xC4) { // DHT
            size_t p = 0;
            while (p + 17 <= segDataLen) {
                uint8_t tc = (seg[p] >> 4) & 1;
                uint8_t th = seg[p] & 0x0F;
                p++;
                if (th >= 4) break;
                HuffTable& ht = tc ? acTables[th] : dcTables[th];
                int sum = 0;
                for (int i = 1; i <= 16; i++) {
                    ht.bits[i] = seg[p++];
                    sum += ht.bits[i];
                }
                if (sum > 256 || p + sum > segDataLen) break;
                memcpy(ht.vals, seg + p, sum);
                p += sum;
                ht.build();
            }
        } else if (marker == 0xC0) { // SOF0
            if (segDataLen < 6) return false;
            imgH = ((uint16_t)seg[1] << 8) | seg[2];
            imgW = ((uint16_t)seg[3] << 8) | seg[4];
            numComp = seg[5];
            if (numComp != 3 || segDataLen < 6 + 9) return false;
            for (int c = 0; c < 3; c++) {
                comps[c].id = seg[6 + c * 3];
                comps[c].hSamp = seg[6 + c * 3 + 1] >> 4;
                comps[c].vSamp = seg[6 + c * 3 + 1] & 0x0F;
                comps[c].qId = seg[6 + c * 3 + 2];
            }
        } else if (marker == 0xDD) { // DRI
            if (segDataLen >= 2) restartInterval = ((uint16_t)seg[0] << 8) | seg[1];
        } else if (marker == 0xDA) { // SOS
            if (segDataLen < 1 + 3 * 2 + 3) return false;
            uint8_t n = seg[0];
            if (n != 3) return false;
            for (int i = 0; i < 3; i++) {
                uint8_t cid = seg[1 + i * 2];
                uint8_t tdta = seg[1 + i * 2 + 1];
                for (int c = 0; c < 3; c++) {
                    if (comps[c].id == cid) {
                        comps[c].dcId = tdta >> 4;
                        comps[c].acId = tdta & 0x0F;
                    }
                }
            }
            scanData = seg + segDataLen;
            scanSize = jpegSize - (size_t)(scanData - jpegData);
            break;
        }
        pos += segLen;
    }

    if (!scanData || imgW == 0 || imgH == 0) return false;

    uint16_t outW = expectedW;
    uint16_t outH = expectedH;
    uint32_t ySize = (uint32_t)outW * outH;
    uint32_t halfW = outW / 2;
    uint32_t uSize = halfW * (outH / 2);
    uint8_t* dstY = dstYuv;
    uint8_t* dstU = dstY + ySize;
    uint8_t* dstV = dstU + uSize;

    int maxH = std::max<int>({comps[0].hSamp, comps[1].hSamp, comps[2].hSamp});
    int maxV = std::max<int>({comps[0].vSamp, comps[1].vSamp, comps[2].vSamp});
    int mcuW = maxH * 8;
    int mcuH = maxV * 8;
    int mcusX = (imgW + mcuW - 1) / mcuW;
    int mcusY = (imgH + mcuH - 1) / mcuH;

    BitReader br;
    br.init(scanData, scanSize);

    int32_t coeffs[64];
    uint8_t blkY[256];
    uint8_t blkU[64];
    uint8_t blkV[64];
    int mcuCount = 0;

    for (int my = 0; my < mcusY; my++) {
        for (int mx = 0; mx < mcusX; mx++) {
            if (restartInterval > 0 && mcuCount > 0 && (mcuCount % restartInterval) == 0) {
                comps[0].dcPred = comps[1].dcPred = comps[2].dcPred = 0;
                br.resetAligned();
            }
            mcuCount++;

            // Decode Y blocks
            int yCnt = comps[0].hSamp * comps[0].vSamp;
            for (int v = 0; v < comps[0].vSamp; v++) {
                for (int h = 0; h < comps[0].hSamp; h++) {
                    if (!decodeBlock(br, dcTables[comps[0].dcId], acTables[comps[0].acId],
                                     qTables[comps[0].qId], comps[0].dcPred, coeffs)) {
                        return false;
                    }
                    int bx = mx * mcuW + h * 8;
                    int by = my * mcuH + v * 8;
                    if (bx + 8 <= outW && by + 8 <= outH) {
                        idct8x8(coeffs, dstY + by * outW + bx, outW);
                    } else {
                        idct8x8(coeffs, blkY, 8);
                        for (int r = 0; r < 8 && by + r < outH; r++) {
                            int copyW = std::min(8, (int)outW - bx);
                            if (copyW > 0) memcpy(dstY + (by + r) * outW + bx, blkY + r * 8, copyW);
                        }
                    }
                }
            }

            // Decode U & V blocks (4:2:0 direct, or 4:2:2 / 4:4:4 downsampled)
            for (int c = 1; c <= 2; c++) {
                uint8_t* dstC = (c == 1) ? dstU : dstV;
                uint8_t* tmpC = (c == 1) ? blkU : blkV;
                for (int v = 0; v < comps[c].vSamp; v++) {
                    for (int h = 0; h < comps[c].hSamp; h++) {
                        if (!decodeBlock(br, dcTables[comps[c].dcId], acTables[comps[c].acId],
                                         qTables[comps[c].qId], comps[c].dcPred, coeffs)) {
                            return false;
                        }
                        if (comps[0].hSamp == 2 && comps[0].vSamp == 2 && comps[c].hSamp == 1 && comps[c].vSamp == 1) {
                            int cx = mx * 8;
                            int cy = my * 8;
                            if (cx + 8 <= (int)halfW && cy + 8 <= (int)(outH / 2)) {
                                idct8x8(coeffs, dstC + cy * halfW + cx, halfW);
                            } else {
                                idct8x8(coeffs, tmpC, 8);
                                for (int r = 0; r < 8 && cy + r < (int)(outH / 2); r++) {
                                    int copyW = std::min(8, (int)halfW - cx);
                                    if (copyW > 0) memcpy(dstC + (cy + r) * halfW + cx, tmpC + r * 8, copyW);
                                }
                            }
                        } else if (yCnt == 2 && comps[c].hSamp == 1 && comps[c].vSamp == 1) {
                            // 4:2:2 (16x8 MCU -> 8x4 chroma)
                            idct8x8(coeffs, tmpC, 8);
                            int cx = mx * 8;
                            int cy = my * 4;
                            for (int r = 0; r < 4 && cy + r < (int)(outH / 2); r++) {
                                int copyW = std::min(8, (int)halfW - cx);
                                if (copyW > 0) memcpy(dstC + (cy + r) * halfW + cx, tmpC + (r * 2) * 8, copyW);
                            }
                        } else {
                            // 4:4:4 (8x8 MCU -> 4x4 chroma)
                            idct8x8(coeffs, tmpC, 8);
                            int cx = mx * 4;
                            int cy = my * 4;
                            for (int r = 0; r < 4 && cy + r < (int)(outH / 2); r++) {
                                for (int k = 0; k < 4 && cx + k < (int)halfW; k++) {
                                    dstC[(cy + r) * halfW + cx + k] = tmpC[(r * 2) * 8 + k * 2];
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return true;
}
