#pragma once
#include "../backend/SpritesheetCache.hpp"
#include "../backend/MusicBeatState.hpp"
#include "../backend/ModHandler.hpp"
#include "../backend/Paths.hpp"
#include <vector>
#include <deque>
#include <citro2d.h>
#include <unordered_map>
#include <unordered_set>
#include <string>

#include "../objects/Alphabet.hpp"

struct MenuButton {
    Frame frame = {};
    bool hasValue = false;
};

struct ModIconEntry {
    C2D_SpriteSheet sheet = nullptr;
    C3D_Tex* manualTex = nullptr;
    Tex3DS_SubTexture* manualSub = nullptr;
    C2D_Image image = {nullptr, nullptr};
    int lastAccessFrame = 0;
};

struct ModDisplayInfo {
    std::string name;
    std::string desc;
    float nameWidth = 0.0f;
};

class ModsMenuState : public MusicBeatState {
public:
    void init() override;
    void update(float dt) override;
    void draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) override;
    void exitState() override;

private:
    void cacheDisplayInfo();
    std::vector<ModDisplayInfo> cachedDisplayInfo;

    enum MenuState {
        STATE_IDLE,
        STATE_CONVERT_MENU,
        STATE_CONVERTING
    };
    MenuState currentState = STATE_IDLE;
    std::vector<ModMetadata>& getActiveList();

    int curSelected = 0;
    int lastSelectedCheck = -1;
    float iconDebounceTimer = 0.0f;
    bool iconLoadPending = false;
    bool modsChanged = false;
    int subSelected = 0;
    C2D_Font vcrFont = nullptr;
    C2D_Font customFont = nullptr;
    C2D_TextBuf vcrFontBuf = nullptr;
    MenuButton btnArrowUp, btnArrowDown, btnTop, btnPlay, btnOnOff, btnConvertAssets, btnDone;

    std::unordered_map<std::string, ModIconEntry> modIconCache;
    int cacheFrameCount = 0;
    float timeSinceSelectionChange = 0.0f;
    C2D_SpriteSheet fallbackSheet = nullptr;
    C2D_Image fallbackIcon = {nullptr, nullptr};

    Thread iconThread = nullptr;
    LightLock iconLock;
    LightEvent iconEvent;
    volatile bool iconThreadRunning = false;
    std::deque<std::string> pendingIconFolders;
    std::unordered_set<std::string> pendingIconSet;
    std::deque<std::pair<std::string, AsyncTexPayload>> readyIconQueue;
    std::unordered_map<std::string, std::string> iconPathCache;

    void enqueueModIcon(int idx);
    static void iconThreadMain(void* arg);
    C2D_Image getModIcon(int idx);
    C2D_Image getFallbackIcon();
    void updateIconWindow();
    void enforceLRUCache(std::unordered_map<std::string, ModIconEntry>& cache, size_t maxSize);
    CachedSpritesheet* modMenuSheet = nullptr;
    Frame bgFrame;
    Frame bgwiresFrame;
    Frame batteryFrame;
    Frame baseIconFrame;
    Frame fallbackIconFrame;
    Frame convertFrame;
    Frame doneFrame;
    Frame downFrame;
    Frame upFrame;
    Frame topFrame;
    Frame topTextFrame;
    Frame toggleFrame;
    Frame wire4Frame;
    Frame wire5Frame;
    Frame wire6Frame;
    Frame wire7Frame;
    Frame wire8Frame;
    Frame wireGFFrame;

    float gridOffset = 0;
    float lerpSelected = 0;
    float lerpSubSelected = 0.0f;
    float textScrollTime = 0.0f;
    float loadingAngle = 0.0f;
    int touchedBtnIdx = -1;
    float btnAnimTimer = 0.0f;
    u32 targetColor = C2D_Color32(20, 20, 25, 255);
    u32 currentColor = C2D_Color32(20, 20, 25, 255);
    float conversionProgress = 0;
    std::string conversionStatus = "";
    std::vector<std::string> conversionTargets;
    int currentTargetIdx = 0;

    // Incremental Audio Conversion
    FILE* convFIn = nullptr;
    FILE* convFOut = nullptr;
    void* convVfPtr = nullptr; // OggVorbis_File* (void* to avoid include here)
    uint32_t convSamplesProcessed = 0;
    uint32_t convTotalSamples = 0;
    int convChannels = 0;
    void* convStatePtr = nullptr; // AdpcmEncoder::State*
    bool isAudioPhase = false;
    
    void reloadIcons();
    void startConversion();
    void processConversion();
    float drawWrappedText(const std::string& text, float x, float y, float scale, float wrapWidth, u32 color);
};
