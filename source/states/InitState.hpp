#pragma once
#include "../backend/MusicBeatState.hpp"
#include <citro2d.h>
#include <string>

class InitState : public MusicBeatState {
public:
    void init() override;
    void update(float dt) override;
    void draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) override;
    void exitState() override;

private:
    enum Step {
        STEP_SHOW_MODS = 0,
        STEP_RUN_MODS,
        STEP_RUN_WEEKS,
        STEP_RUN_OPTIONS,
        STEP_CHECK_UPDATES,
        STEP_FINISHING,
        STEP_DONE
    };

    Step step = STEP_SHOW_MODS;
    float elapsed = 0.0f;
    float updateWaitTimer = 0.0f;
    float finishTimer = 0.0f;
    float progress = 0.05f;
    int currentStepNum = 1;
    std::string statusLabel = "Parsing mods";
    C2D_TextBuf textBuf = nullptr;
    C2D_Font dsDigitalFont = nullptr;
    C2D_Font quanticoFont = nullptr;
    C2D_Font inconsolataFont = nullptr;
    C3D_Tex* vfdHexTex = nullptr;
    Tex3DS_SubTexture vfdHexSubtex{};
    C2D_Image vfdHexImg{};
};
