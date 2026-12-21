#pragma once
#include <string>
#include <vector>
#include "../backend/MusicBeatState.hpp"
#include "../backend/ModHandler.hpp"
#include "../backend/Paths.hpp"
#include "SparrowParser.hpp"
#include <citro2d.h>
#include <deque>
#include <unordered_map>

struct CreditEntry {
    bool isTitle = false;
    std::string text1; // For title, or name for entry
    std::string text2; // Description for entry
    float height = 0.0f;
    float t1Height = 0.0f;
    float t2Height = 0.0f;
    std::vector<std::string> t1LinesTop;
    std::vector<std::string> t2LinesTop;
    std::vector<std::string> t1LinesBottom;
    std::vector<std::string> t2LinesBottom;
};

struct CreditsGroup {
    std::string name;
    std::string iconFrame; // from sheet or empty for mod
    bool isMod = false;
    std::string modFolder;
    std::string musicPath;
    std::vector<CreditEntry> entries;
    std::vector<std::string> wrappedAlphabetName;
    
    // Mod icon loading
    C2D_Image modIcon = {nullptr, nullptr};
    C3D_Tex* manualTex = nullptr;
    Tex3DS_SubTexture* manualSub = nullptr;
    C2D_SpriteSheet modSheet = nullptr;
    bool iconLoaded = false;
    bool iconLoading = false;
};

class CreditsState : public MusicBeatState {
public:
    void init() override;
    void update(float dt) override;
    void draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) override;
    void exitState() override;

private:
    void drawScrollText(const std::string& text, float x, float y, float scale, bool centered, float border, u32 color, float wrapWidth = 0.0f);
    void drawCachedLines(const std::vector<std::string>& lines, float x, float y, float scale, bool centered, float border, u32 color, float wrapWidth);
    void prepareGroupCredits(CreditsGroup& group);
    void loadModIcon(CreditsGroup& group);
    void freeModIcon(CreditsGroup& group);
    void updateIconCache();
    void parseCreditsFile(CreditsGroup& group, const std::string& filePath);

    int curSelected = 0;
    int lastSelectedCheck = 0;
    float iconDebounceTimer = 0.0f;
    bool iconLoadPending = false;
    float scrollPercent = 0.0f;
    std::vector<CreditsGroup> groups;
    
    // Spritesheet for built-in icons
    C2D_SpriteSheet iconSheet = nullptr;
    std::vector<Frame> iconFrames;
    
    // Font details
    C2D_Font vcrFont = nullptr;
    C2D_TextBuf vcrFontBuf = nullptr;
    C2D_Font quanticoFont = nullptr;
    C2D_TextBuf quanticoFontBuf = nullptr;
    C2D_Font inconsolataFont = nullptr;
    C2D_TextBuf inconsolataFontBuf = nullptr;

    // Static text cache for UI labels
    C2D_Text textCreditsLetters[7];
    bool textCreditsLettersInit = false;
    C2D_Text marqueeTexts[4];
    float marqueeWidths[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    bool marqueeTextsInit = false;
    C2D_Text textMadeWith;
    bool textMadeWithInit = false;

    float textScrollTime = 0.0f;
    float loadingAngle = 0.0f;

    Thread iconThread = nullptr;
    LightLock iconLock;
    LightEvent iconEvent;
    volatile bool iconThreadRunning = false;
    std::deque<int> pendingIconQueue;
    std::deque<std::pair<int, AsyncTexPayload>> readyIconQueue;
    std::unordered_map<std::string, std::string> iconPathCache;
    static void iconThreadMain(void* arg);

    C2D_SpriteSheet bgSheet = nullptr;
    C2D_SpriteSheet bottomBGSheet = nullptr;
    C2D_Image topBG;
    C2D_Image bottomBG;

    // Menu state
    enum SubState {
        STATE_SELECTING,
        STATE_SCROLLING
    };
    SubState subState = STATE_SELECTING;

    // Scrolling credits state
    float scrollY = 240.0f;
    float scrollSpeed = 45.0f; // pixels per second
    float totalScrollHeight = 0.0f;
    bool musicPlaying = false;
};
