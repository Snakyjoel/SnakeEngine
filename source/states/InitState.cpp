#include "InitState.hpp"
#include "TitleState.hpp"
#include "egg/EggDialogueState.hpp"
#include "../backend/ModHandler.hpp"
#include "../backend/WeekData.hpp"
#include "../backend/UpdateChecker.hpp"
#include "../backend/savedata/OptionManager.hpp"
#include "../backend/savedata/ClientPrefs.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

extern C2D_Font globalVCRFont;

namespace {
constexpr float FADE_TIME = 0.45f;
constexpr float UPDATE_TIMEOUT = 3.0f;
constexpr int TOTAL_STEPS = 5;
constexpr int PIECES_COUNT = 16;

inline float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

inline float smoothstep(float e0, float e1, float x) {
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

inline float fractf(float x) {
    return x - std::floor(x);
}

void buildVfdHexTexture(C3D_Tex** outTex, Tex3DS_SubTexture& outSubtex, C2D_Image& outImg) {
    const int size = 64;
    size_t bufSize = (size_t)size * size * 4;
    uint32_t* swizzled = (uint32_t*)linearAlloc(bufSize);
    if (!swizzled) return;
    std::memset(swizzled, 0, bufSize);

    const float sy = 1.7320508f;
    const float invNorm = 1.0f / std::sqrt(1.0f + 3.0f); // 0.5
    const float nx = 1.0f * invNorm;
    const float ny = sy * invNorm;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 8.0f;
            float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * (4.0f * sy);

            float hx1 = std::floor(u) + 0.5f;
            float hy1 = std::floor(v / sy) + 0.5f;
            float hx2 = std::floor(u - 0.5f) + 0.5f;
            float hy2 = std::floor((v - 1.0f) / sy) + 0.5f;

            float ox1 = u - hx1;
            float oy1 = v - hy1 * sy;
            float ox2 = u - (hx2 + 0.5f);
            float oy2 = v - (hy2 + 0.5f) * sy;

            float px, py;
            if (ox1 * ox1 + oy1 * oy1 < ox2 * ox2 + oy2 * oy2) {
                px = std::fabs(ox1);
                py = std::fabs(oy1);
            } else {
                px = std::fabs(ox2);
                py = std::fabs(oy2);
            }

            float edgeDist = std::max(px * nx + py * ny, px);
            float outline = smoothstep(0.39f, 0.50f, edgeDist);
            float colorMix = outline * 0.30f;
            float sinBand = smoothstep(-3.0f, 1.0f, std::sin(v * 3.0f));
            float combined = colorMix * 0.5f + sinBand * 0.5f;
            float noise = fractf(std::sin(u * 12.9898f + v * 78.233f) * 43758.5453f);
            float alpha = clamp01(combined * 0.90f + noise * 0.10f);
            u8 aByte = static_cast<u8>(alpha * 255.0f);

            uint32_t pxCol = static_cast<uint32_t>(aByte); // R=0, G=0, B=0, A=aByte
            uint32_t i = (x & 7) | ((y & 7) << 8);
            i = (i ^ (i << 2)) & 0x1313;
            i = (i ^ (i << 1)) & 0x1515;
            uint32_t tx = x >> 3, ty = y >> 3;
            uint32_t tileStart = (ty * (size >> 3) + tx) << 6;
            uint32_t localIdx = (i & 0xFF) | (((i >> 8) & 0xFF) << 1);
            swizzled[tileStart + localIdx] = pxCol;
        }
    }

    C3D_Tex* tex = new C3D_Tex();
    std::memset(tex, 0, sizeof(C3D_Tex));
    if (!C3D_TexInit(tex, size, size, GPU_RGBA8)) {
        delete tex;
        linearFree(swizzled);
        return;
    }
    C3D_TexUpload(tex, swizzled);
    C3D_TexFlush(tex);
    linearFree(swizzled);

    outSubtex.width = size;
    outSubtex.height = size;
    outSubtex.left = 0.0f;
    outSubtex.top = 1.0f;
    outSubtex.right = 1.0f;
    outSubtex.bottom = 0.0f;

    outImg.tex = tex;
    outImg.subtex = &outSubtex;
    *outTex = tex;
}

inline u32 vfdColor(float alpha) {
    u8 a = static_cast<u8>(clamp01(alpha) * 255.0f);
    return C2D_Color32(164, 255, 17, a);
}

inline u32 blackColor(float alpha) {
    u8 a = static_cast<u8>(clamp01(alpha) * 255.0f);
    return C2D_Color32(0, 0, 0, a);
}

void drawVfdText(C2D_Font font, C2D_TextBuf buf, const char* str, float x, float y, float z, float scale, u32 color, bool rightAlign = false, bool centerAlign = false) {
    C2D_Font useFont = font ? font : globalVCRFont;
    if (!useFont || !buf || !str) return;
    C2D_Text txt;
    C2D_TextFontParse(&txt, useFont, buf, str);
    C2D_TextOptimize(&txt);
    float tw = 0.0f, th = 0.0f;
    C2D_TextGetDimensions(&txt, scale, scale, &tw, &th);
    float drawX = x;
    if (rightAlign) drawX -= tw;
    else if (centerAlign) drawX -= tw * 0.5f;
    C2D_DrawText(&txt, C2D_WithColor, drawX, y, z, scale, scale, color);
}

void drawVfdOverlay(const C2D_Image* hexImg, float width, float height, float elapsed) {
    if (hexImg && hexImg->tex) {
        for (float y = 0.0f; y < height; y += 64.0f) {
            for (float x = 0.0f; x < width; x += 64.0f) {
                C2D_DrawImageAt(*hexImg, x, y, 0.85f, nullptr, 1.0f, 1.0f);
            }
        }
    }
    float flicker = std::sin(elapsed * 100.0f) * 0.05f + 1.0f;
    u8 scanAlpha = static_cast<u8>(clamp01(0.24f * flicker) * 255.0f);
    u32 lineCol = C2D_Color32(0, 0, 0, scanAlpha);
    for (float y = 1.0f; y < height; y += 2.0f) {
        C2D_DrawRectSolid(0.0f, y, 0.9f, width, 1.0f, lineCol);
    }
}
}

void InitState::init() {
    textBuf = C2D_TextBufNew(1024);
    dsDigitalFont = C2D_FontLoad("romfs:/fonts/DS-DIGIB.bcfnt");
    quanticoFont = C2D_FontLoad("romfs:/fonts/Quantico-Bold.bcfnt");
    inconsolataFont = C2D_FontLoad("romfs:/fonts/Inconsolata-Black.bcfnt");
    buildVfdHexTexture(&vfdHexTex, vfdHexSubtex, vfdHexImg);

    step = STEP_SHOW_MODS;
    elapsed = 0.0f;
    updateWaitTimer = 0.0f;
    finishTimer = 0.0f;
    progress = 0.10f;
    currentStepNum = 1;
    statusLabel = "Parsing mods";

    if (ClientPrefs::checkForUpdates) {
        UpdateChecker::startCheck();
    }
}

void InitState::update(float dt) {
    elapsed += dt;

    switch (step) {
        case STEP_SHOW_MODS:
            step = STEP_RUN_MODS;
            break;
        case STEP_RUN_MODS:
            ModHandler::get().scanMods();
            statusLabel = "Parsing weeks";
            currentStepNum = 2;
            progress = 0.35f;
            step = STEP_RUN_WEEKS;
            break;
        case STEP_RUN_WEEKS:
            WeekData::reloadWeekFiles(true);
            statusLabel = "Parsing options";
            currentStepNum = 3;
            progress = 0.60f;
            step = STEP_RUN_OPTIONS;
            break;
        case STEP_RUN_OPTIONS:
            OptionManager::get().init();
            statusLabel = "Checking for updates";
            currentStepNum = 4;
            progress = 0.85f;
            updateWaitTimer = 0.0f;
            step = STEP_CHECK_UPDATES;
            break;
        case STEP_CHECK_UPDATES:
            updateWaitTimer += dt;
            if (!ClientPrefs::checkForUpdates || UpdateChecker::isFinished() || !UpdateChecker::isChecking() || updateWaitTimer >= UPDATE_TIMEOUT) {
                statusLabel = "Finishing up";
                currentStepNum = 5;
                progress = 1.0f;
                finishTimer = 0.0f;
                step = STEP_FINISHING;
            }
            break;
        case STEP_FINISHING:
            finishTimer += dt;
            if (finishTimer >= FADE_TIME) {
                step = STEP_DONE;
                MusicBeatState::skipTransition = true;
                if (ClientPrefs::acceptedEgg && !ClientPrefs::acceptedChallenge) {
                    switchState(new EggDialogueState());
                } else {
                    switchState(new TitleState());
                }
            }
            break;
        case STEP_DONE:
            break;
    }
}

void InitState::draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) {
    beginScreen(top);
    C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));

    if (textBuf) C2D_TextBufClear(textBuf);

    float fadeAlpha = 1.0f;
    if (step == STEP_FINISHING || step == STEP_DONE) {
        float t = clamp01(finishTimer / FADE_TIME);
        float ease = (t < 0.5f)
            ? (1.0f - std::sqrt(1.0f - 4.0f * t * t)) * 0.5f
            : (std::sqrt(1.0f - std::pow(-2.0f * t + 2.0f, 2.0f)) + 1.0f) * 0.5f;
        fadeAlpha = 1.0f - ease;
    }

    int ellipsisCount = (static_cast<int>(elapsed / 0.5f) % 3) + 1;
    std::string ellipsis(ellipsisCount, '.');

    float barBoxY = 150.0f;
    float barBoxH = 16.0f;

    // progressLines top & bottom border
    C2D_DrawRectSolid(0.0f, barBoxY, 0.4f, 400.0f, 1.5f, vfdColor(fadeAlpha));
    C2D_DrawRectSolid(0.0f, barBoxY + barBoxH, 0.4f, 400.0f, 1.5f, vfdColor(fadeAlpha));

    float barPadding = 8.0f;
    float maxBarWidth = 400.0f - barPadding * 2.0f;
    float pieceGap = 3.0f;
    float pieceStride = maxBarWidth / static_cast<float>(PIECES_COUNT);
    float pieceW = pieceStride - pieceGap;
    float pieceH = 8.0f;
    float pieceY = barBoxY + 4.0f;
    int piecesToRender = static_cast<int>(progress * static_cast<float>(PIECES_COUNT));

    for (int i = 0; i < PIECES_COUNT; ++i) {
        float pieceAlpha = (i <= piecesToRender ? 0.9f : 0.1f) * fadeAlpha;
        float px = barPadding + static_cast<float>(i) * pieceStride;
        C2D_DrawRectSolid(px, pieceY, 0.5f, pieceW, pieceH, vfdColor(pieceAlpha));
    }

    // progressLeftText
    float leftY = 108.0f;
    char stepLine[48];
    std::snprintf(stepLine, sizeof(stepLine), "%d/%d %s", currentStepNum, TOTAL_STEPS, ellipsis.c_str());
    drawVfdText(dsDigitalFont, textBuf, statusLabel.c_str(), barPadding, leftY, 0.5f, 0.64f, vfdColor(fadeAlpha));
    drawVfdText(dsDigitalFont, textBuf, stepLine, barPadding, leftY + 18.0f, 0.5f, 0.64f, vfdColor(fadeAlpha));

    // rTextGroup: NATURAL STEREO + ENHANCED + [DSP] [FNF]
    float rx = 244.0f;
    float ry = leftY;
    drawVfdText(inconsolataFont, textBuf, "NATURAL STEREO", rx, ry - 2.0f, 0.5f, 0.62f, vfdColor(fadeAlpha));
    drawVfdText(inconsolataFont, textBuf, "ENHANCED", rx - 6.0f, ry + 20.5f, 0.5f, 0.38f, vfdColor(fadeAlpha), true);

    float pillY = ry + 18.5f;
    float pillH = 13.0f;
    C2D_DrawRectSolid(rx, pillY, 0.35f, 64.0f, pillH, vfdColor(0.1f * fadeAlpha));
    C2D_DrawRectSolid(rx, pillY, 0.45f, 30.0f, pillH, vfdColor(fadeAlpha));
    C2D_DrawRectSolid(rx + 33.0f, pillY, 0.45f, 30.0f, pillH, vfdColor(fadeAlpha));
    drawVfdText(quanticoFont, textBuf, "DSP", rx + 15.0f, pillY + 0.5f, 0.55f, 0.42f, blackColor(fadeAlpha), false, true);
    drawVfdText(quanticoFont, textBuf, "FNF", rx + 48.0f, pillY + 0.5f, 0.55f, 0.42f, blackColor(fadeAlpha), false, true);

    // progressRightText
    char pctText[16];
    std::snprintf(pctText, sizeof(pctText), "%d%%", static_cast<int>(std::floor(progress * 100.0f)));
    drawVfdText(dsDigitalFont, textBuf, pctText, 400.0f - barPadding, 208.0f, 0.5f, 0.50f, vfdColor(fadeAlpha), true);

    drawVfdOverlay(vfdHexTex ? &vfdHexImg : nullptr, 400.0f, 240.0f, elapsed);

    beginScreen(bottom);
    C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
    drawVfdText(inconsolataFont, textBuf, "SNAKE ENGINE", 160.0f, 110.0f, 0.5f, 0.55f, vfdColor(0.35f * fadeAlpha), false, true);
    drawVfdOverlay(vfdHexTex ? &vfdHexImg : nullptr, 320.0f, 240.0f, elapsed);
}

void InitState::exitState() {
    if (vfdHexTex) {
        C3D_TexDelete(vfdHexTex);
        delete vfdHexTex;
        vfdHexTex = nullptr;
    }
    if (dsDigitalFont) {
        C2D_FontFree(dsDigitalFont);
        dsDigitalFont = nullptr;
    }
    if (quanticoFont) {
        C2D_FontFree(quanticoFont);
        quanticoFont = nullptr;
    }
    if (inconsolataFont) {
        C2D_FontFree(inconsolataFont);
        inconsolataFont = nullptr;
    }
    if (textBuf) {
        C2D_TextBufDelete(textBuf);
        textBuf = nullptr;
    }
}
