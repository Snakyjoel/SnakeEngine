#include "VideoState.hpp"
#include "../backend/AudioEngine.hpp"
#include "../backend/Macros.hpp"
#include "backend/Paths.hpp"
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

static void drawProgressRing(float cx, float cy, float r_in, float r_out, float progress, u32 color, float depth = 0.9f) {
    if (progress <= 0.0f) return;
    if (progress > 1.0f) progress = 1.0f;

    const int maxSegments = 40;
    int segmentsToDraw = (int)(progress * maxSegments);
    if (segmentsToDraw < 1) segmentsToDraw = 1;

    for (int i = 0; i < segmentsToDraw; i++) {
        float theta1 = -M_PI / 2.0f + ((float)i * 2.0f * M_PI / (float)maxSegments);
        float theta2 = -M_PI / 2.0f + (((float)i + 1.0f) * 2.0f * M_PI / (float)maxSegments);

        float cos1 = cosf(theta1);
        float sin1 = sinf(theta1);
        float cos2 = cosf(theta2);
        float sin2 = sinf(theta2);

        float ix1 = cx + r_in * cos1;
        float iy1 = cy + r_in * sin1;
        float ix2 = cx + r_in * cos2;
        float iy2 = cy + r_in * sin2;

        float ox1 = cx + r_out * cos1;
        float oy1 = cy + r_out * sin1;
        float ox2 = cx + r_out * cos2;
        float oy2 = cy + r_out * sin2;

        C2D_DrawTriangle(ox1, oy1, color, ix1, iy1, color, ix2, iy2, color, depth);
        C2D_DrawTriangle(ox1, oy1, color, ix2, iy2, color, ox2, oy2, color, depth);
    }
}

VideoState::VideoState(const std::string& videoPath, MusicBeatState* nextState, bool instantSkip)
    : m_nextState(nextState), m_instantSkip(instantSkip)
{
    std::string resolvedPath = videoPath;
    if (resolvedPath.find("romfs:/") != 0 && resolvedPath.find("sdmc:/") != 0) {
        std::string stem = resolvedPath;
        bool hasSnaky = (stem.size() >= 6 && stem.substr(stem.size() - 6) == ".snaky");
        bool hasMp4 = (stem.size() >= 4 && stem.substr(stem.size() - 4) == ".mp4");
        if (hasSnaky) stem.resize(stem.size() - 6);
        else if (hasMp4) stem.resize(stem.size() - 4);

        std::string snakyCand = Paths::getPath(stem + ".snaky", "videos");
        std::string mp4Cand = Paths::getPath(stem + ".mp4", "videos");
        FILE* fTest = fopen(snakyCand.c_str(), "rb");
        if (fTest) {
            fclose(fTest);
            resolvedPath = snakyCand;
        } else {
            FILE* fMp4 = fopen(mp4Cand.c_str(), "rb");
            if (fMp4) {
                fclose(fMp4);
                resolvedPath = mp4Cand;
            } else {
                resolvedPath = hasMp4 ? mp4Cand : snakyCand;
            }
        }
    }
    path = resolvedPath;
    tex[0].data = nullptr;
    tex[1].data = nullptr;
    displayedFrame = -1;
    videoTimer = 0.0f;
    failedToLoad = false;
    transitioning = false;
    skipProgress = 0.0f;
    ringAlpha = 0.0f;
}

VideoState::VideoState(const std::string& videoPath, MusicBeatState* nextState, bool /*unusedDebug*/, bool instantSkip)
    : VideoState(videoPath, nextState, instantSkip)
{
}

VideoState::~VideoState() {
    decoder.close();
    if (tex[0].data) C3D_TexDelete(&tex[0]);
    if (tex[1].data) C3D_TexDelete(&tex[1]);
}

void VideoState::init() {
    MusicPlayer::stop();

    if (!decoder.open(path, true)) {
        failedToLoad = true;
        return;
    }

    GPU_TEXCOLOR texFmt = (decoder.getFormat() == 1) ? GPU_RGBA4 : (decoder.getFormat() == 2 ? GPU_RGB8 : GPU_RGB565);
    for (int i = 0; i < 2; i++) {
        C3D_TexInit(&tex[i], 512, 256, texFmt);
        C3D_TexSetFilter(&tex[i], GPU_LINEAR, GPU_NEAREST);
        if (tex[i].data) {
            memset(tex[i].data, 0, tex[i].size);
            GSPGPU_FlushDataCache(tex[i].data, tex[i].size);
        }
    }

    uint16_t w = decoder.getWidth();
    uint16_t h = decoder.getHeight();

    subtex.width  = w;
    subtex.height = h;
    subtex.left   = 0.0f;
    subtex.top    = 1.0f;
    subtex.right  = (float)w / 512.0f;
    subtex.bottom = 1.0f - (float)h / 256.0f;

    img.tex    = &tex[0];
    img.subtex = &subtex;

    decoder.start();
    currentTex = 0;
    videoTimer = 0.0f;
    displayedFrame = -1;
}

void VideoState::processGPUTransfer(uint16_t* frameBuf, int ringSlot) {
    if (!frameBuf) return;

    currentTex = (currentTex + 1) % 2;

    if (decoder.getFormat() == 3) {
        decoder.convertYUV420ToRGB565Tex((const uint8_t*)frameBuf, &tex[currentTex]);
        decoder.releaseFrame(ringSlot);
        return;
    }

    GX_TRANSFER_FORMAT transferFmt = (decoder.getFormat() == 1) ? GX_TRANSFER_FMT_RGBA4 : (decoder.getFormat() == 2 ? GX_TRANSFER_FMT_RGB8 : GX_TRANSFER_FMT_RGB565);

    // Direct GPU DMA transfer from 512-pitch decoded buffer
    size_t bpp = (decoder.getFormat() == 2) ? 3 : 2;
    GSPGPU_FlushDataCache(frameBuf, 512 * 256 * bpp);
    C3D_SyncDisplayTransfer(
        (u32*)frameBuf,             GX_BUFFER_DIM(512, 256),
        (u32*)tex[currentTex].data, GX_BUFFER_DIM(512, 256),
        GX_TRANSFER_FLIP_VERT(0)   |
        GX_TRANSFER_OUT_TILED(1)   |
        GX_TRANSFER_RAW_COPY(0)    |
        GX_TRANSFER_IN_FORMAT(transferFmt)  |
        GX_TRANSFER_OUT_FORMAT(transferFmt) |
        GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO)
    );

    decoder.releaseFrame(ringSlot);
}

void VideoState::update(float dt) {
    if (transitioning) return;

    if (failedToLoad) {
        transitioning = true;
        if (m_instantSkip) {
            MusicBeatState::skipTransition = true;
        }
        switchState(m_nextState);
        return;
    }

    if (m_instantSkip) {
        u32 kDown = hidKeysDown();
        if (kDown != 0) {
            transitioning = true;
            MusicBeatState::skipTransition = true;
            switchState(m_nextState);
            return;
        }
    } else {
        u32 kHeld = hidKeysHeld();
        bool isHoldingSkip = (kHeld & (KEY_START | KEY_A));

        if (isHoldingSkip) {
            ringAlpha += dt * 4.0f;
            if (ringAlpha > 1.0f) ringAlpha = 1.0f;

            skipProgress += dt / 1.5f;
            if (skipProgress >= 1.0f) {
                skipProgress = 1.0f;
                transitioning = true;
                switchState(m_nextState);
                return;
            }
        } else {
            ringAlpha -= dt * 4.0f;
            if (ringAlpha < 0.0f) ringAlpha = 0.0f;

            skipProgress -= dt * 2.5f;
            if (skipProgress < 0.0f) skipProgress = 0.0f;
        }
    }

    float masterTime = 0.0f;
    if (decoder.hasAudioTrack()) {
        masterTime = decoder.getAudioMasterTime(videoTimer);
        if (masterTime < videoTimer) {
            masterTime = videoTimer;
        } else {
            videoTimer = masterTime;
        }
    } else {
        videoTimer += dt;
        masterTime = videoTimer;
    }

    float frameTime = 1.0f / (float)decoder.getFps();
    int targetFrame = (int)(masterTime / frameTime);
    decoder.setTargetFrame(targetFrame);

    uint16_t* latestFrameBuf = nullptr;
    int latestSlot = -1;

    while (displayedFrame < targetFrame) {
        uint16_t* buf = nullptr;
        int frameId = -1;
        int slot = -1;
        if (decoder.getNextFrame(&buf, frameId, slot)) {
            if (latestSlot != -1) {
                decoder.releaseFrame(latestSlot);
            }
            latestFrameBuf = buf;
            latestSlot = slot;
            displayedFrame = frameId;
        } else {
            break;
        }
    }

    if (latestFrameBuf && latestSlot != -1) {
        processGPUTransfer(latestFrameBuf, latestSlot);
    }

    if (decoder.isEnded()) {
        transitioning = true;
        if (m_instantSkip) {
            MusicBeatState::skipTransition = true;
        }
        switchState(m_nextState);
        return;
    }
}

void VideoState::draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) {
    if (!g_isRightEye && bottom) {
        C2D_SceneBegin(bottom);
        C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));

        if (!m_instantSkip && ringAlpha > 0.0f) {
            float cx = 285.0f;
            float cy = 205.0f;
            float r_in = 12.0f;
            float r_out = 16.0f;

            u8 alphaBack = (u8)(ringAlpha * 100.0f);
            u8 alphaFront = (u8)(ringAlpha * 255.0f);

            u32 colorBack = C2D_Color32(0, 0, 0, alphaBack);
            drawProgressRing(cx, cy, r_in, r_out, 1.0f, colorBack, 0.9f);

            u32 colorFront = C2D_Color32(255, 255, 255, alphaFront);
            drawProgressRing(cx, cy, r_in, r_out, skipProgress, colorFront, 0.91f);
        }
    }

    C2D_SceneBegin(top);
    C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));

    if (failedToLoad) return;

    if (displayedFrame >= 0 && tex[currentTex].data) {
        img.tex = &tex[currentTex];
        float w = (float)decoder.getWidth();
        float h_raw = (float)decoder.getHeight();
        float scaleX = 400.0f / (w > 0 ? w : 400.0f);
        float h = h_raw * scaleX;
        float y = (240.0f - h) / 2.0f;

        C2D_DrawImageAt(img, 0, y, 0.5f, nullptr, scaleX, scaleX);
    }
}
