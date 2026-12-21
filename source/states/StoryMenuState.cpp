#include "StoryMenuState.hpp"
#include "PlayState.hpp"
#include "MainMenuState.hpp"
#include "VideoState.hpp"
#include "../backend/ModHandler.hpp"
#include "../backend/AudioEngine.hpp"
#include "../backend/Paths.hpp"
#include "../objects/ButtonPrompt.hpp"
#include "../backend/savedata/ClientPrefs.hpp"
#include "Highscores.hpp"
#include <cmath>
#include <sstream>
#include <algorithm>
#include <3ds.h>

static std::string lastDifficultyName = "Normal";

static void drawRotatedRect(float cx, float cy, float w, float h, float angleRad, u32 color, float depth) {
    float c = cosf(angleRad), s = sinf(angleRad);
    float hw = w * 0.5f, hh = h * 0.5f;

    auto rot = [&](float dx, float dy, float& ox, float& oy) {
        ox = cx + dx * c - dy * s;
        oy = cy + dx * s + dy * c;
    };

    float x1, y1, x2, y2, x3, y3, x4, y4;
    rot(-hw, -hh, x1, y1);
    rot( hw, -hh, x2, y2);
    rot( hw,  hh, x3, y3);
    rot(-hw,  hh, x4, y4);

    C2D_DrawTriangle(x1, y1, color, x2, y2, color, x3, y3, color, depth);
    C2D_DrawTriangle(x1, y1, color, x3, y3, color, x4, y4, color, depth);
}

static inline void setBottomScissor(float x, float y, float w, float h) {
    C2D_Flush();
    float sLeft = y;
    float sRight = y + h;
    float sTop = x;
    float sBottom = x + w;

    if (sLeft < 0.0f) sLeft = 0.0f;
    if (sRight > 240.0f) sRight = 240.0f;
    if (sTop < 0.0f) sTop = 0.0f;
    if (sBottom > 320.0f) sBottom = 320.0f;

    u32 phys_left   = (u32)(240.0f - sRight);
    u32 phys_right  = (u32)(240.0f - sLeft);
    u32 phys_top    = (u32)(320.0f - sBottom);
    u32 phys_bottom = (u32)(320.0f - sTop);

    C3D_SetScissor(GPU_SCISSOR_NORMAL, phys_left, phys_top, phys_right, phys_bottom);
}

static inline void disableBottomScissor() {
    C2D_Flush();
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}


StoryMenuState::StoryMenuState() {
    LightLock_Init(&loadLock);
    LightEvent_Init(&loadEvent, RESET_ONESHOT);
}

StoryMenuState::~StoryMenuState() {
    exitState();
}

void StoryMenuState::init() {
    ModHandler::get().currentModFolder = "";

    accuracyDisplay.load();

    MusicPlayer::playMenuMusic();

    VCRFontFix();

    curSelected = 0;
    if (WeekData::weeksLoaded.empty()) {
        WeekData::reloadWeekFiles();
    }
    
    selectableWeeks.clear();
    for (const auto& weekName : WeekData::weeksList) {
        if (WeekData::weeksLoaded.find(weekName) != WeekData::weeksLoaded.end()) {
            WeekData& data = WeekData::weeksLoaded[weekName];
            if (!data.hideStoryMode) {
                selectableWeeks.push_back(weekName);
            }
        }
    }

    cachedWeekDisplayNames.clear();
    cachedWeekLocked.clear();
    for (const auto& wName : selectableWeeks) {
        std::string dn = WeekData::weeksLoaded[wName].weekName;
        if (dn.empty()) dn = WeekData::weeksLoaded[wName].storyName;
        for (char& c : dn) c = (char)toupper((unsigned char)c);
        cachedWeekDisplayNames.push_back(dn);
        cachedWeekLocked.push_back(weekIsLocked(wName));
    }

    if (!selectableWeeks.empty()) {
        updateDifficulties();
        updateSongList();
        updateHeaderInfo();
    }
 
    uiSheet = C2D_SpriteSheetLoad("romfs:/preload/images/storymenu/campaign_menu_UI_assets.t3x");
    uiFrames.clear();
    if (uiSheet) {
        C2D_Image mainImg = C2D_SpriteSheetGetImage(uiSheet, 0);
        if (mainImg.tex) C3D_TexSetFilter(mainImg.tex, GPU_LINEAR, GPU_LINEAR);

        SparrowParser::parseXml("romfs:/preload/images/storymenu/campaign_menu_UI_assets.xml", uiFrames);
        float rw = mainImg.subtex->right - mainImg.subtex->left;
        float rh = mainImg.subtex->bottom - mainImg.subtex->top;

        for (auto& f : uiFrames) {
            f.tex = mainImg.tex;
            f.uv.width = (u16)f.w;
            f.uv.height = (u16)f.h;
            f.uv.left = mainImg.subtex->left + ((float)f.x * rw / (float)mainImg.subtex->width);
            f.uv.top = mainImg.subtex->top + ((float)f.y * rh / (float)mainImg.subtex->height);
            f.uv.right = mainImg.subtex->left + ((float)(f.x + f.w) * rw / (float)mainImg.subtex->width);
            f.uv.bottom = mainImg.subtex->top + ((float)(f.y + f.h) * rh / (float)mainImg.subtex->height);
        }

        auto getUIFrame = [&](const std::string& name) -> Frame* {
            for (size_t i = 0; i < uiFrames.size(); i++) {
                if (uiFrames[i].name.find(name) == 0) {
                    return &uiFrames[i];
                }
            }
            return nullptr;
        };
        arrowLeftFrame      = getUIFrame("arrow left");
        arrowPushLeftFrame  = getUIFrame("arrow push left");
        arrowRightFrame     = getUIFrame("arrow right");
        arrowPushRightFrame = getUIFrame("arrow push right");
        lockFrame           = getUIFrame("lock");
    }

    // TRACKS
    if (tracksSheet) { C2D_SpriteSheetFree(tracksSheet); tracksSheet = nullptr; }
    tracksSheet = C2D_SpriteSheetLoad("romfs:/preload/images/menus/Menu_Tracks.t3x");
    if (tracksSheet) {
        tracksImg = C2D_SpriteSheetGetImage(tracksSheet, 0);
    } else {
        tracksImg = {};
    }

    auto loadAtlas = [](const std::string& imgPath, const std::string& xmlPath, C2D_SpriteSheet& sheet, std::vector<Frame>& frames) {
        frames.clear();
        sheet = C2D_SpriteSheetLoad(imgPath.c_str());
        if (sheet) {
            C2D_Image mainImg = C2D_SpriteSheetGetImage(sheet, 0);
            if (mainImg.tex) C3D_TexSetFilter(mainImg.tex, GPU_LINEAR, GPU_LINEAR);
            SparrowParser::parseXml(xmlPath, frames);
            float rw = mainImg.subtex->right - mainImg.subtex->left;
            float rh = mainImg.subtex->bottom - mainImg.subtex->top;
            for (auto& f : frames) {
                f.tex = mainImg.tex;
                f.uv.width = (u16)f.w;
                f.uv.height = (u16)f.h;
                f.uv.left = mainImg.subtex->left + ((float)f.x * rw / (float)mainImg.subtex->width);
                f.uv.top = mainImg.subtex->top + ((float)f.y * rh / (float)mainImg.subtex->height);
                f.uv.right = mainImg.subtex->left + ((float)(f.x + f.w) * rw / (float)mainImg.subtex->width);
                f.uv.bottom = mainImg.subtex->top + ((float)(f.y + f.h) * rh / (float)mainImg.subtex->height);
            }
        }
    };

    loadAtlas("romfs:/preload/images/storymenu/weeksLevels.t3x", "romfs:/preload/images/storymenu/weeksLevels.xml", baseLevelsSheet, baseLevelsFrames);
    loadAtlas("romfs:/preload/images/storymenu/weeksLevelsBanners.t3x", "romfs:/preload/images/storymenu/weeksLevelsBanners.xml", baseBannersSheet, baseBannersFrames);
    loadAtlas("romfs:/preload/images/storymenu/storyDiff.t3x", "romfs:/preload/images/storymenu/storyDiff.xml", baseDiffSheet, baseDiffFrames);

    showSongList        = false;
    transitionProgress  = 0.0f;
    songScrollY         = 0.0f;
    songTargetScrollY   = 0.0f;
    songMaxScrollY      = 0.0f;
    songTouchActive     = false;

    // Reset confirm animation
    selectedWeek   = false;
    confirmTimer   = 0.0f;
    flickerTimer   = 0.0f;
    flickerVisible = true;
    pendingDiffSuffix.clear();
    pendingIntroVideo.clear();

    // Background loading thread
    lastSelectedCheck = -1;
    lastDiffCheck     = -1;
    loadingAngle      = 0.0f;
    bannerExistsCache.clear();
    weekSheets.clear();
    pendingWeekIndices.clear();
    activeBgSheet   = nullptr;  activeBgName.clear();
    activeDiffSheet = nullptr;  activeDiffName.clear();

    LightLock_Init(&loadLock);
    LightEvent_Init(&loadEvent, RESET_ONESHOT);
    threadRunning = true;
    s32 prio;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    loadThread = threadCreate(threadMain, this, 32 * 1024, prio + 1, 1, false);
    if (!loadThread) {
        loadThread = threadCreate(threadMain, this, 32 * 1024, prio + 1, -2, false);
    }

    triggerWindowLoad();
    triggerDiffLoad();
}

bool StoryMenuState::weekIsLocked(const std::string& weekName) {
    if (WeekData::weeksLoaded.find(weekName) == WeekData::weeksLoaded.end()) return false;
    const WeekData& data = WeekData::weeksLoaded[weekName];
    if (data.startUnlocked) return false;
    if (data.weekBefore.empty()) return true;

    // Check by data.weekBefore
    if (Highscores::isWeekCompleted(data.weekBefore)) return false;

    // Also check if weekBefore matches another week's fileName or weekName
    if (WeekData::weeksLoaded.find(data.weekBefore) != WeekData::weeksLoaded.end()) {
        const WeekData& beforeData = WeekData::weeksLoaded.at(data.weekBefore);
        if (Highscores::isWeekCompleted(beforeData.fileName)) return false;
        if (Highscores::isWeekCompleted(beforeData.weekName)) return false;
    }

    return true;
}

void StoryMenuState::updateDifficulties() {
    curWeekDiffs.clear();
    if (selectableWeeks.empty()) return;
    WeekData& data = WeekData::weeksLoaded[selectableWeeks[curSelected]];
    std::string diffs = data.difficulties;
    
    if (diffs.empty()) {
        curWeekDiffs = {"Easy", "Normal", "Hard"};
    } else {
        std::stringstream ss(diffs);
        std::string d;
        while (std::getline(ss, d, ',')) {
            size_t first = d.find_first_not_of(' ');
            if (first == std::string::npos) continue;
            size_t last = d.find_last_not_of(' ');
            curWeekDiffs.push_back(d.substr(first, last - first + 1));
        }
    }
    
    int normalIndex = -1;
    int lastDiffIndex = -1;
    for (int i = 0; i < (int)curWeekDiffs.size(); ++i) {
        if (curWeekDiffs[i] == lastDifficultyName) {
            lastDiffIndex = i;
        }
        if (curWeekDiffs[i] == "Normal") {
            normalIndex = i;
        }
    }

    if (lastDiffIndex != -1) {
        curDifficulty = lastDiffIndex;
    } else if (normalIndex != -1) {
        curDifficulty = normalIndex;
    } else {
        curDifficulty = 0;
    }
    updateHeaderInfo();
}

void StoryMenuState::update(float dt) {
    // Consume background-thread results
    loadingAngle += dt * 3.14159f * 2.0f;

    {
        std::vector<LoadedResult> local;
        LightLock_Lock(&loadLock);
        if (!resultQueue.empty()) {
            int takeCount = std::min((int)resultQueue.size(), 1);
            local.assign(resultQueue.begin(), resultQueue.begin() + takeCount);
            resultQueue.erase(resultQueue.begin(), resultQueue.begin() + takeCount);
        }
        LightLock_Unlock(&loadLock);

        for (auto& res : local) {
            C2D_SpriteSheet s = Paths_uploadTextureAsync(res.payload);

            if (res.type == AsyncLoadRequest::WEEK_BANNER) {
                // Free any old sheet at this slot
                auto it = weekSheets.find(res.weekIndex);
                if (it != weekSheets.end() && it->second) Paths_freeSpriteSheet(it->second);
                weekSheets[res.weekIndex] = s;
                if (res.weekIndex >= 0 && res.weekIndex < (int)selectableWeeks.size()) {
                    bannerExistsCache[selectableWeeks[res.weekIndex]] = (s != nullptr);
                }
                if (s) {
                    C2D_Image img = C2D_SpriteSheetGetImage(s, 0);
                    if (img.tex) C3D_TexSetFilter(img.tex, GPU_LINEAR, GPU_LINEAR);
                }
            } else if (res.type == AsyncLoadRequest::BACKGROUND) {
                if (activeBgSheet) Paths_freeSpriteSheet(activeBgSheet);
                activeBgSheet = s;
                if (s) {
                    C2D_Image img = C2D_SpriteSheetGetImage(s, 0);
                    if (img.tex) C3D_TexSetFilter(img.tex, GPU_LINEAR, GPU_LINEAR);
                }
            } else if (res.type == AsyncLoadRequest::DIFFICULTY) {
                if (activeDiffSheet) Paths_freeSpriteSheet(activeDiffSheet);
                activeDiffSheet = s;
                activeDiffPathExists = (s != nullptr) || (getBaseDiffFrame(activeDiffName) != nullptr);
                if (s) {
                    C2D_Image img = C2D_SpriteSheetGetImage(s, 0);
                    if (img.tex) C3D_TexSetFilter(img.tex, GPU_LINEAR, GPU_LINEAR);
                }
            }
        }
    }

    // Trigger new loads when selection or difficulty changes
    bool selectionChanged = (lastSelectedCheck != curSelected);
    bool diffChanged = (lastDiffCheck != curDifficulty);
    if (selectionChanged) {
        lastSelectedCheck = curSelected;
        activeDiffName = ""; // Force reload difficulty graphic if week/mod changed
        updateSongList();
        updateHeaderInfo();
        asyncDebounceTimer = 0.10f;
        asyncWindowPending = true;
        asyncDiffPending   = true;
    }
    if (diffChanged) {
        lastDiffCheck = curDifficulty;
        updateHeaderInfo();
        asyncDebounceTimer = 0.10f;
        asyncDiffPending   = true;
    }
    if (asyncWindowPending || asyncDiffPending) {
        asyncDebounceTimer -= dt;
        if (asyncDebounceTimer <= 0.0f) {
            if (asyncWindowPending) {
                asyncWindowPending = false;
                triggerWindowLoad();
            }
            if (asyncDiffPending) {
                asyncDiffPending = false;
                triggerDiffLoad();
            }
        }
    }

    // Confirm animation update
    if (selectedWeek) {
        confirmTimer += dt;
        flickerTimer += dt;
        if (flickerTimer >= 0.06f) {
            flickerTimer -= 0.06f;
            flickerVisible = !flickerVisible;
        }
        if (confirmTimer >= 1.0f) {
            PlayState::blueBalls = 0;
            MusicBeatState::useFadeTransition = true;
            if (!pendingIntroVideo.empty()) {
                WeekData& data = WeekData::weeksLoaded[selectableWeeks[curSelected]];
                switchState(new VideoState(pendingIntroVideo, new PlayState(data, 0, pendingDiffSuffix)));
            } else {
                WeekData& data = WeekData::weeksLoaded[selectableWeeks[curSelected]];
                switchState(new PlayState(data, 0, pendingDiffSuffix));
            }
        }
        return;
    }

    u32 kDown = hidKeysDown();
    touchPosition touch;
    hidTouchRead(&touch);

    if (keyJustPressed(KEY_L)) {
        showSongList = !showSongList;
        AudioEngine::playSound(showSongList ? "romfs:/preload/sounds/scrollMenu.adp" : "romfs:/preload/sounds/cancelMenu.adp", 0.7f);
        if (showSongList) {
            songScrollY = 0.0f;
            songTargetScrollY = 0.0f;
        }
    }

    if (showSongList) {
        if (keyJustPressed(KEY_DUP) || keyJustPressed(KEY_CPAD_UP)) {
            songTargetScrollY -= 25.0f;
            if (songTargetScrollY < 0.0f) songTargetScrollY = 0.0f;
        }
        if (keyJustPressed(KEY_DDOWN) || keyJustPressed(KEY_CPAD_DOWN)) {
            songTargetScrollY += 25.0f;
            if (songTargetScrollY > songMaxScrollY) songTargetScrollY = songMaxScrollY;
        }

        u32 kHeldTouch = hidKeysHeld();
        u32 kUpTouch = hidKeysUp();
        if (kDown & KEY_TOUCH) {
            if (touch.py >= 45) {
                songTouchActive = true;
                songTouchStartY = touch.py;
                songTouchStartScroll = songTargetScrollY;
            } else {
                showSongList = false;
                AudioEngine::playSound("romfs:/preload/sounds/cancelMenu.adp", 0.7f);
            }
        } else if ((kHeldTouch & KEY_TOUCH) && songTouchActive) {
            float diff = songTouchStartY - touch.py;
            songTargetScrollY = songTouchStartScroll + diff;
            if (songTargetScrollY < 0.0f) songTargetScrollY = 0.0f;
            if (songTargetScrollY > songMaxScrollY) songTargetScrollY = songMaxScrollY;
        } else if ((kUpTouch & KEY_TOUCH) && songTouchActive) {
            songTouchActive = false;
        }

        songScrollY += (songTargetScrollY - songScrollY) * (1.0f - exp2f(-12.0f * dt));
    }

    if (!selectableWeeks.empty() && !showSongList) {
        if ((keyJustPressed(KEY_DUP) || keyJustPressed(KEY_CPAD_UP))) {
            curSelected--;
            if (curSelected < 0) curSelected = (int)selectableWeeks.size() - 1;
            AudioEngine::playSound("romfs:/preload/sounds/scrollMenu.adp", 0.7f);
            updateDifficulties();
        }
        if ((keyJustPressed(KEY_DDOWN) || keyJustPressed(KEY_CPAD_DOWN))) {
            curSelected++;
            if (curSelected >= (int)selectableWeeks.size()) curSelected = 0;
            AudioEngine::playSound("romfs:/preload/sounds/scrollMenu.adp", 0.7f);
            updateDifficulties();
        }

        if (!curWeekDiffs.empty()) {
            if ((keyJustPressed(KEY_DLEFT) || keyJustPressed(KEY_CPAD_LEFT))) {
                curDifficulty--;
                if (curDifficulty < 0) curDifficulty = (int)curWeekDiffs.size() - 1;
                lastDifficultyName = curWeekDiffs[curDifficulty];
                AudioEngine::playSound("romfs:/preload/sounds/scrollMenu.adp", 0.7f);
            }
            if ((keyJustPressed(KEY_DRIGHT) || keyJustPressed(KEY_CPAD_RIGHT))) {
                curDifficulty++;
                if (curDifficulty >= (int)curWeekDiffs.size()) curDifficulty = 0;
                lastDifficultyName = curWeekDiffs[curDifficulty];
                AudioEngine::playSound("romfs:/preload/sounds/scrollMenu.adp", 0.7f);
            }
        }

        if (keyJustPressed(KEY_A | KEY_START)) {
            std::string weekName = selectableWeeks[curSelected];
            if (weekIsLocked(weekName)) {
                AudioEngine::playSound("romfs:/preload/sounds/cancelMenu.adp", 0.7f);
                return;
            }

            WeekData& data = WeekData::weeksLoaded[weekName];

            if (!data.songs.empty()) {
                std::string diff = curWeekDiffs[curDifficulty];
                std::string diffLower = diff;
                std::transform(diffLower.begin(), diffLower.end(), diffLower.begin(), ::tolower);
                pendingDiffSuffix = "";
                if (diffLower == "easy") pendingDiffSuffix = "easy";
                else if (diffLower == "hard") pendingDiffSuffix = "hard";
                else if (diffLower != "normal") {
                    pendingDiffSuffix = diffLower;
                }
                pendingIntroVideo = data.songs[0].introVideo;

                if (data.isMod) {
                    ModHandler::get().currentModFolder = data.modFolder;
                }
                MusicPlayer::stop();

                // confirm animation
                AudioEngine::playSound("romfs:/preload/sounds/confirmMenu.adp", 0.7f);
                selectedWeek   = true;
                confirmTimer   = 0.0f;
                flickerTimer   = 0.0f;
                flickerVisible = true;
                return;
            }
        }
    }

    if (keyJustPressed(KEY_B)) {
        switchState(new MainMenuState());
        return;
    }


    u32 kHeld = hidKeysHeld();
    u32 kUp = hidKeysUp();
    if (kDown & KEY_TOUCH) {
        touchActive = true;
        touchStartY = touch.py;
        lastTouchY = touch.py;
        touchStartLerp = lerpSelected;
        isDragging = false;
        scrollVelocity = 0.0f;
    } else if (kHeld & KEY_TOUCH && touchActive) {
        float deltaY = touch.py - lastTouchY;
        scrollVelocity = deltaY;
        lastTouchY = touch.py;
        
        float diffY = touch.py - touchStartY;
        if (std::abs(diffY) > 10.0f) {
            isDragging = true;
        }
        
        if (isDragging) {
            float listScroll = diffY / 80.0f; 
            lerpSelected = touchStartLerp - listScroll;
            
            int maxItems = (int)selectableWeeks.size() - 1;
            if (lerpSelected < -0.5f) lerpSelected = -0.5f;
            if (lerpSelected > maxItems + 0.5f) lerpSelected = maxItems + 0.5f;
            
            int oldSelected = curSelected;
            curSelected = (int)(lerpSelected + 0.5f);
            if (curSelected < 0) curSelected = 0;
            if (curSelected > maxItems) curSelected = maxItems;
            
            if (oldSelected != curSelected) {
                updateDifficulties();
            }
        }
    } else if (kUp & KEY_TOUCH && touchActive) {
        touchActive = false;
        if (isDragging) {
            if (std::abs(scrollVelocity) > 5.0f) {
                float projectedLerp = lerpSelected - (scrollVelocity / 15.0f);
                curSelected = (int)(projectedLerp + 0.5f);
                int maxItems = (int)selectableWeeks.size() - 1;
                if (curSelected < 0) curSelected = 0;
                if (curSelected > maxItems) curSelected = maxItems;
                updateDifficulties();
            }
            isDragging = false;
        }
    }

    if (!isDragging) {
        lerpSelected += (curSelected - lerpSelected) * (1.0f - exp2f(-12.0f * dt));
    }

    float targetTransition = showSongList ? 1.0f : 0.0f;
    transitionProgress += (targetTransition - transitionProgress) * (1.0f - exp2f(-12.0f * dt));
    if (std::abs(transitionProgress - targetTransition) < 0.001f) transitionProgress = targetTransition;

    accuracyDisplay.update(dt);
}

void StoryMenuState::draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) {
    ClearTextBuf();
    C2D_SceneBegin(top);
    C2D_TargetClear(top, C2D_Color32(0xF9, 0xCF, 0x51, 0xFF));
 
    if (!selectableWeeks.empty()) {
        std::string weekName = selectableWeeks[curSelected];
        WeekData& data = WeekData::weeksLoaded[weekName];
        std::string bgName = data.weekBackground;
        if (!bgName.empty()) {
            C2D_Image bgImg = getWeekBackgroundImage(bgName);
            if (bgImg.tex) {
                float w = bgImg.subtex->width;
                float h = bgImg.subtex->height;
                drawImage(bgImg, 200.0f - (w / 2.0f) + get3DOffset(-10.0f), 120.0f - (h / 2.0f), 0.5f);
            } else {
                const Frame* bf = getBaseBannerFrame(bgName);
                if (bf && bf->tex) {
                    float w = frameLogicalW(*bf);
                    float h = frameLogicalH(*bf);
                    drawFrameAt(*bf, 200.0f - (w / 2.0f) + get3DOffset(-10.0f), 120.0f - (h / 2.0f), 0.5f);
                }
            }
        }
    }

    C2D_DrawRectSolid(0, 0, 0.8f, 400, 45, C2D_Color32(0, 0, 0, 255));
    C2D_DrawRectSolid(0, 195, 0.8f, 400, 45, C2D_Color32(0, 0, 0, 255));
 
    if (!selectableWeeks.empty()) {
        AddText(cachedStoryName, 200 + get3DOffset(10.0f), 12, 0.45f, true, 0.0f, C2D_Color32(0xB2, 0xB2, 0xB2, 255), 0.0f);
        AddText(cachedScoreStr, 200 + get3DOffset(10.0f), 31, 0.45f, true, 0.0f, CWhite, 0.0f);
    }

    // Draw accuracy display
    float scale = 0.65f;
    float cbX = 400.0f - (82.4f * scale) - 10.0f;
    float cbY = 48.0f;
    C2D_SetTintMode(C2D_TintMult);
    accuracyDisplay.draw(cbX, cbY, 0.85f, 1.0f, scale);
    C2D_SetTintMode(C2D_TintSolid);
 
    if (!selectableWeeks.empty()) {
        u32 kHeld = hidKeysHeld();
        Frame* aLeftFrame = (kHeld & (KEY_DLEFT | KEY_CPAD_LEFT)) ? arrowPushLeftFrame : arrowLeftFrame;
        Frame* aRightFrame = (kHeld & (KEY_DRIGHT | KEY_CPAD_RIGHT)) ? arrowPushRightFrame : arrowRightFrame;

        std::string curDiffStr = (!curWeekDiffs.empty() && curDifficulty >= 0 && curDifficulty < (int)curWeekDiffs.size()) ? curWeekDiffs[curDifficulty] : "Normal";
        std::string lowerDiff = curDiffStr;
        for (char& c : lowerDiff) c = (char)tolower((unsigned char)c);

        C2D_Image dImg = getDiffImage(lowerDiff);
        float diffY = 217.0f;
        float dW = 75.0f;
        float dH = 20.0f;

        const Frame* baseDf = getBaseDiffFrame(lowerDiff);

        if (dImg.tex) {
            dW = dImg.subtex->width;
            dH = dImg.subtex->height;
            drawImage(dImg, 200 - (dW / 2.0f) + get3DOffset(10.0f), diffY - (dH / 2.0f), 0.85f);
        } else if (baseDf && baseDf->tex) {
            dW = frameLogicalW(*baseDf);
            dH = frameLogicalH(*baseDf);
            drawFrameAt(*baseDf, 200 - (dW / 2.0f) + get3DOffset(10.0f), diffY - (dH / 2.0f), 0.85f);
        } else if (activeDiffPathExists) {
            // File exists on disk but sprite is loading -> draw rotating white loading square
            drawRotatedRect(200 + get3DOffset(10.0f), diffY, 20.0f, 20.0f, loadingAngle, CWhite, 0.85f);
        } else {
            // File does NOT exist -> draw VCR text for difficulty name (uppercase)
            AddText(cachedUpperDiffStr, 200 + get3DOffset(10.0f), diffY, 0.6f, true, 0.0f, CWhite, 0.0f);
        }

        // Left & Right arrows are ALWAYS drawn
        if (aLeftFrame && aLeftFrame->tex) {
            float aH = frameLogicalH(*aLeftFrame);
            drawFrameAt(*aLeftFrame, 200 - (dW / 2.0f) - 35 + get3DOffset(10.0f), diffY - (aH / 2.0f), 0.85f);
        }
        if (aRightFrame && aRightFrame->tex) {
            float aW = frameLogicalW(*aRightFrame);
            float aH = frameLogicalH(*aRightFrame);
            drawFrameAt(*aRightFrame, 200 + (dW / 2.0f) + 35 - aW + get3DOffset(10.0f), diffY - (aH / 2.0f), 0.85f);
        }
    }
 
    if (!g_isRightEye && bottom) {
        C2D_SceneBegin(bottom);
        C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
     
        if (!selectableWeeks.empty()) {
            u32 tracksColor = C2D_Color32(0xE5, 0x57, 0x77, 255);

            // Sliding Weeks List
            float weekSlideOffset = transitionProgress * 360.0f;
            float listX = 160.0f + weekSlideOffset;
            float listCenterY = 120.0f;

            if (transitionProgress < 0.999f) {
                for (int i = 0; i < (int)selectableWeeks.size(); i++) {
                    float dist = (i - lerpSelected);
                    float itemY = listCenterY + dist * 50.0f;
                    if (itemY < -60 || itemY > 300) continue;

                    bool isSelected = (i == curSelected);
                    bool isLocked = (i >= 0 && i < (int)cachedWeekLocked.size()) ? cachedWeekLocked[i] : weekIsLocked(selectableWeeks[i]);

                    // Flicker
                    if (selectedWeek && isSelected && !flickerVisible) continue;

                    C2D_Image img = getWeekImage(selectableWeeks[i]);
                    const Frame* baseLf = nullptr;
                    if (!img.tex) {
                        std::string bName = selectableWeeks[i];
                        if (WeekData::weeksLoaded.find(selectableWeeks[i]) != WeekData::weeksLoaded.end()) {
                            const auto& wd = WeekData::weeksLoaded[selectableWeeks[i]];
                            if (!wd.weekName.empty()) bName = wd.weekName;
                        }
                        baseLf = getBaseLevelFrame(bName);
                        if (!baseLf) baseLf = getBaseLevelFrame(selectableWeeks[i]);
                    }

                    if (img.tex) {
                        constexpr float targetH = 32.0f;
                        float baseScale = (img.subtex->height > 0) ? (targetH / (float)img.subtex->height) : 1.0f;
                        float scale = baseScale * (isSelected ? 1.3f : 1.0f);
                        float imgW = img.subtex->width * scale;
                        float imgH = img.subtex->height * scale;

                        C2D_ImageTint tint;
                        C2D_ImageTint* tintPtr = &tint;
                        if (isLocked) {
                            C2D_PlainImageTint(&tint, C2D_Color32(50, 50, 50, 255), 1.0f);
                        } else if (!isSelected) {
                            C2D_AlphaImageTint(&tint, 0.6f);
                        } else {
                            if (img.tex && (img.tex->fmt == GPU_A8 || img.tex->fmt == GPU_A4)) {
                                C2D_PlainImageTint(&tint, C2D_Color32(255, 255, 255, 255), 1.0f);
                            } else {
                                C2D_AlphaImageTint(&tint, 1.0f);
                            }
                        }

                        drawImageScaledTinted(img, listX - (imgW / 2.0f), itemY - (imgH / 2.0f), 0.5f, scale, scale, tintPtr);

                        if (isLocked && lockFrame && lockFrame->tex) {
                            float lW = frameLogicalW(*lockFrame) * scale;
                            float lH = frameLogicalH(*lockFrame) * scale;
                            drawFrameAt(*lockFrame, listX - (lW / 2.0f), itemY - (lH / 2.0f), 0.51f, nullptr, scale, scale);
                        }
                    } else if (baseLf && baseLf->tex) {
                        constexpr float targetH = 32.0f;
                        float fH = frameLogicalH(*baseLf);
                        float baseScale = (fH > 0.0f) ? (targetH / fH) : 1.0f;
                        float scale = baseScale * (isSelected ? 1.3f : 1.0f);
                        float imgW = frameLogicalW(*baseLf) * scale;
                        float imgH = fH * scale;

                        C2D_ImageTint tint;
                        C2D_ImageTint* tintPtr = &tint;
                        if (isLocked) {
                            C2D_PlainImageTint(&tint, C2D_Color32(50, 50, 50, 255), 1.0f);
                        } else if (!isSelected) {
                            C2D_AlphaImageTint(&tint, 0.6f);
                        } else {
                            C2D_AlphaImageTint(&tint, 1.0f);
                        }

                        drawFrameAt(*baseLf, listX - (imgW / 2.0f), itemY - (imgH / 2.0f), 0.5f, tintPtr, scale, scale);

                        if (isLocked && lockFrame && lockFrame->tex) {
                            float lW = frameLogicalW(*lockFrame) * scale;
                            float lH = frameLogicalH(*lockFrame) * scale;
                            drawFrameAt(*lockFrame, listX - (lW / 2.0f), itemY - (lH / 2.0f), 0.51f, nullptr, scale, scale);
                        }
                    } else if (weekBannerFileExists(selectableWeeks[i])) {
                        // File exists on disk but sprite is loading -> draw rotating white loading square
                        drawRotatedRect(listX, itemY, 20.0f, 20.0f, loadingAngle, CWhite, 0.5f);
                    } else {
                        // File does NOT exist -> draw VCR text for week name (uppercase)
                        u32 textCol = isSelected ? CWhite : C2D_Color32(110, 110, 110, 154);
                        const std::string& weekDisplayName = (i >= 0 && i < (int)cachedWeekDisplayNames.size()) ? cachedWeekDisplayNames[i] : selectableWeeks[i];
                        AddText(weekDisplayName, listX, itemY, isSelected ? 0.65f : 0.45f, true, isSelected ? 2.0f : 0.0f, textCol, 0.0f);
                    }
                }
            }

            // Sliding Song List
            float songListX = 160.0f - (1.0f - transitionProgress) * 360.0f;

            if (transitionProgress > 0.001f) {
                setBottomScissor(0.0f, 32.0f, 320.0f, 208.0f);

                for (const auto& line : cachedSongLines) {
                    float textDrawY = line.y - songScrollY;
                    if (textDrawY >= 10.0f && textDrawY <= 260.0f) {
                        AddText(line.text, songListX, textDrawY, 0.45f, true, 0.0f, tracksColor, 290.0f);
                    }
                }

                // Scroll indicator
                if (songMaxScrollY > 0.0f) {
                    float scrollTrackY = 40.0f;
                    float scrollTrackH = 185.0f;
                    float thumbH = std::max(20.0f, scrollTrackH * (185.0f / (185.0f + songMaxScrollY)));
                    float thumbY = scrollTrackY + (songScrollY / songMaxScrollY) * (scrollTrackH - thumbH);
                    float thumbX = songListX + 150.0f;
                    if (thumbX >= 0.0f && thumbX <= 318.0f) {
                        C2D_DrawRectSolid(thumbX, scrollTrackY, 0.70f, 3.0f, scrollTrackH, C2D_Color32(40, 40, 50, 180));
                        C2D_DrawRectSolid(thumbX, thumbY, 0.71f, 3.0f, thumbH, tracksColor);
                    }
                }

                disableBottomScissor();
            }

            // Top Header Bar to guarantee TRACKS & [L] are never covered by any background/week elements
            float barH = 32.0f;
            C2D_DrawRectSolid(0.0f, 0.0f, 0.86f, 320.0f, barH, C2D_Color32(0, 0, 0, 255));

            float barCenterY = barH / 2.0f;

            float tracksImgScale = 0.60f;
            float tracksH = 32.0f * tracksImgScale;
            float tracksImgY = barCenterY - (tracksH / 2.0f);

            float lBtnScale = 0.50f;
            float lBtnH = ButtonPrompt::getButtonHeight("l outline", lBtnScale);
            float lBtnY = barCenterY - (lBtnH / 2.0f);
            float tracksHeaderX = 10.0f;

            ButtonPrompt::drawButton("l outline", tracksHeaderX, lBtnY, lBtnScale, 1.0f, 0.88f);

            float lBtnW = ButtonPrompt::getButtonWidth("l outline", lBtnScale);
            float tracksImgX = tracksHeaderX + lBtnW + 6.0f;

            if (tracksImg.tex) {
                drawImageScaled(tracksImg, tracksImgX, tracksImgY, 0.88f, tracksImgScale, tracksImgScale);
            } else {
                AddText("TRACKS", tracksImgX, barCenterY, 0.60f, false, 0.0f, tracksColor, 0.0f);
            }
        }
    }
}


void StoryMenuState::updateSongList() {
    cachedSongLines.clear();
    songMaxScrollY = 0.0f;
    if (selectableWeeks.empty() || curSelected < 0 || curSelected >= (int)selectableWeeks.size()) return;

    const std::string& weekName = selectableWeeks[curSelected];
    const WeekData& data = WeekData::weeksLoaded[weekName];

    float scale = 0.45f;
    float wrapWidth = 260.0f;
    float lineHeight = 20.0f;
    float currentY = 50.0f;

    for (const auto& song : data.songs) {
        std::stringstream ss(song.name);
        std::string word;
        std::string line = "";

        while (ss >> word) {
            std::string testLine = line.empty() ? word : line + " " + word;

            float estimatedW = (float)testLine.length() * (16.0f * scale);

            if (estimatedW > wrapWidth && !line.empty()) {
                cachedSongLines.push_back({line, currentY});
                line = word;
                currentY += lineHeight;
            } else {
                line = testLine;
            }
        }
        if (!line.empty()) {
            cachedSongLines.push_back({line, currentY});
        }
        currentY += lineHeight + 8.0f;
    }

    if (currentY > 220.0f) {
        songMaxScrollY = currentY - 215.0f;
    } else {
        songMaxScrollY = 0.0f;
    }
}

void StoryMenuState::updateHeaderInfo() {
    if (selectableWeeks.empty() || curSelected < 0 || curSelected >= (int)selectableWeeks.size()) return;
    const std::string& weekName = selectableWeeks[curSelected];
    const WeekData& data = WeekData::weeksLoaded[weekName];

    cachedStoryName = data.storyName.empty() ? (data.weekName.empty() ? data.fileName : data.weekName) : data.storyName;
    for (char& c : cachedStoryName) c = (char)toupper((unsigned char)c);

    std::string diffStr = (!curWeekDiffs.empty() && curDifficulty >= 0 && curDifficulty < (int)curWeekDiffs.size()) ? curWeekDiffs[curDifficulty] : "Normal";
    std::string suffix = "";
    if (diffStr == "Easy") suffix = "easy";
    else if (diffStr == "Hard") suffix = "hard";
    else if (diffStr != "Normal") {
        suffix = diffStr;
        for (char& c : suffix) c = (char)tolower((unsigned char)c);
    }

    int weekScore = 0;
    bool locked = (curSelected >= 0 && curSelected < (int)cachedWeekLocked.size()) ? cachedWeekLocked[curSelected] : weekIsLocked(weekName);
    if (!locked) {
        weekScore = Highscores::getWeekScore(weekName, suffix);
        if (weekScore == 0) weekScore = Highscores::getScore(weekName, suffix);
    }
    char scoreStr[64];
    sprintf(scoreStr, "WEEK SCORE: %d", weekScore);
    cachedScoreStr = scoreStr;

    cachedUpperDiffStr = diffStr;
    for (char& c : cachedUpperDiffStr) c = (char)toupper((unsigned char)c);
}

void StoryMenuState::exitState() {
    // Stop background thread
    threadRunning = false;
    LightEvent_Signal(&loadEvent);
    if (loadThread) {
        threadJoin(loadThread, 2000000000ULL); // 2s safe timeout
        threadFree(loadThread);
        loadThread = nullptr;
    }

    LightLock_Lock(&loadLock);
    for (auto& r : resultQueue) Paths_freeAsyncPayload(r.payload);
    resultQueue.clear();
    requestQueue.clear();
    pendingWeekIndices.clear();
    LightLock_Unlock(&loadLock);

    // Free sliding-window week sheets
    for (auto& p : weekSheets) if (p.second) Paths_freeSpriteSheet(p.second);
    bannerExistsCache.clear();
    weekSheets.clear();
    if (activeBgSheet)   { Paths_freeSpriteSheet(activeBgSheet);   activeBgSheet   = nullptr; }
    if (activeDiffSheet) { Paths_freeSpriteSheet(activeDiffSheet); activeDiffSheet = nullptr; }

    if (uiSheet) { C2D_SpriteSheetFree(uiSheet); uiSheet = nullptr; }
    if (tracksSheet) { C2D_SpriteSheetFree(tracksSheet); tracksSheet = nullptr; }
    if (baseLevelsSheet)  { C2D_SpriteSheetFree(baseLevelsSheet);  baseLevelsSheet  = nullptr; }
    if (baseBannersSheet) { C2D_SpriteSheetFree(baseBannersSheet); baseBannersSheet = nullptr; }
    if (baseDiffSheet)    { C2D_SpriteSheetFree(baseDiffSheet);    baseDiffSheet    = nullptr; }
    baseLevelsFrames.clear();
    baseBannersFrames.clear();
    baseDiffFrames.clear();

    if (vcrFontBuf) { C2D_TextBufDelete(vcrFontBuf); vcrFontBuf = nullptr; }
}

const Frame* StoryMenuState::getBaseLevelFrame(const std::string& name) {
    if (name.empty()) return nullptr;
    std::string lower = name;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    for (const auto& f : baseLevelsFrames) {
        if (f.name == lower) return &f;
    }
    return nullptr;
}

const Frame* StoryMenuState::getBaseBannerFrame(const std::string& name) {
    if (name.empty()) return nullptr;
    std::string lower = name;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    for (const auto& f : baseBannersFrames) {
        if (f.name == lower) return &f;
    }
    return nullptr;
}

const Frame* StoryMenuState::getBaseDiffFrame(const std::string& name) {
    if (name.empty()) return nullptr;
    std::string lower = name;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    for (const auto& f : baseDiffFrames) {
        if (f.name == lower) return &f;
    }
    return nullptr;
}

C2D_Image StoryMenuState::getWeekBackgroundImage(const std::string& name) {
    if (name == activeBgName && activeBgSheet)
        return C2D_SpriteSheetGetImage(activeBgSheet, 0);
    return {nullptr, nullptr};
}

C2D_Image StoryMenuState::getWeekImage(const std::string& name) {
    for (int i = 0; i < (int)selectableWeeks.size(); i++) {
        if (selectableWeeks[i] == name) {
            auto it = weekSheets.find(i);
            if (it != weekSheets.end() && it->second)
                return C2D_SpriteSheetGetImage(it->second, 0);
            break;
        }
    }
    return {nullptr, nullptr};
}

C2D_Image StoryMenuState::getDiffImage(const std::string& name) {
    if (name == activeDiffName && activeDiffSheet)
        return C2D_SpriteSheetGetImage(activeDiffSheet, 0);
    return {nullptr, nullptr};
}

// Background thread

void StoryMenuState::threadMain(void* arg) {
    StoryMenuState* state = (StoryMenuState*)arg;
    while (state->threadRunning) {
        LightLock_Lock(&state->loadLock);
        if (state->requestQueue.empty()) {
            LightLock_Unlock(&state->loadLock);
            LightEvent_Wait(&state->loadEvent);
            continue;
        }
        AsyncLoadRequest req = state->requestQueue.front();
        state->requestQueue.pop_front();
        LightLock_Unlock(&state->loadLock);

        std::string resolved = req.resolvedPath;
        if (resolved.empty() && !req.keyName.empty()) {
            std::string cacheKey = std::to_string((int)req.type) + ":" + req.modFolder + ":" + req.keyName + ":" + req.altKeyName;
            auto cit = state->resolvedPathCache.find(cacheKey);
            if (cit != state->resolvedPathCache.end()) {
                resolved = cit->second;
            } else {
                const char* dirPrefix = (req.type == AsyncLoadRequest::BACKGROUND) ? "menubackgrounds/"
                                      : (req.type == AsyncLoadRequest::DIFFICULTY) ? "menudifficulties/"
                                      : "storymenu/";
                auto tryResolveKey = [&](const std::string& k) -> std::string {
                    if (k.empty()) return "";
                    if (!req.modFolder.empty()) {
                        std::string base = ModHandler::getWorkingBase();
                        if (base.empty()) {
                            #ifdef _3DS
                            base = "sdmc:/SnakeEngine/";
                            #else
                            base = "SnakeEngine/";
                            #endif
                        }
                        if (!base.empty() && base.back() != '/') base += "/";
                        const char* exts[3] = { ".t3x", ".rawtex", ".png" };
                        for (const char* ext : exts) {
                            std::string mp = base + req.modFolder + "/images/" + dirPrefix + k + ext;
                            if (Paths::fileExists(mp)) return mp;
                        }
                    }
                    std::string p = Paths::image(std::string(dirPrefix) + k);
                    if (Paths::fileExists(p)) return p;
                    return "";
                };

                resolved = tryResolveKey(req.keyName);
                if (resolved.empty() && !req.altKeyName.empty()) {
                    resolved = tryResolveKey(req.altKeyName);
                }
                if (resolved.empty() && req.allowBaseFallback && !req.fallbackKeyName.empty()) {
                    resolved = tryResolveKey(req.fallbackKeyName);
                }
                state->resolvedPathCache[cacheKey] = resolved;
            }
        }

        LoadedResult result;
        result.type         = req.type;
        result.weekIndex    = req.weekIndex;
        result.resolvedPath = resolved;
        if (!resolved.empty()) {
            Paths_decodeTextureAsync(resolved.c_str(), result.payload);
        }

        LightLock_Lock(&state->loadLock);
        if (state->threadRunning) {
            state->resultQueue.push_back(result);
        } else {
            Paths_freeAsyncPayload(result.payload);
        }
        if (req.type == AsyncLoadRequest::WEEK_BANNER)
            state->pendingWeekIndices.erase(req.weekIndex);
        LightLock_Unlock(&state->loadLock);

        // Small yield between items so we don't starve the main thread
        svcSleepThread(500000LL); // 0.5 ms
    }
}

// TriggerWindowLoad: sliding window ±3 week banners + background

void StoryMenuState::triggerWindowLoad() {
    int n = (int)selectableWeeks.size();
    if (n == 0) return;

    // 1. Compute desired window
    int lo = std::max(0, curSelected - 3);
    int hi = std::min(n - 1, curSelected + 3);

    // 2. Free sheets outside the window
    std::vector<int> toErase;
    for (auto& p : weekSheets) {
        if (p.first < lo || p.first > hi) {
            if (p.second) Paths_freeSpriteSheet(p.second);
            toErase.push_back(p.first);
        }
    }
    for (int idx : toErase) weekSheets.erase(idx);

    // 3. Cancel queued week-banner requests outside window
    LightLock_Lock(&loadLock);
    requestQueue.erase(
        std::remove_if(requestQueue.begin(), requestQueue.end(),
            [&](const AsyncLoadRequest& r) {
                return r.type == AsyncLoadRequest::WEEK_BANNER &&
                       (r.weekIndex < lo || r.weekIndex > hi);
            }),
        requestQueue.end());
    // Rebuild pendingWeekIndices from what remains
    pendingWeekIndices.clear();
    for (auto& r : requestQueue)
        if (r.type == AsyncLoadRequest::WEEK_BANNER)
            pendingWeekIndices.insert(r.weekIndex);
    LightLock_Unlock(&loadLock);

    bool queued = false;

    // 4. Queue background if week changed
    {
        std::string bgName;
        std::string modFolder = "";
        if (curSelected >= 0 && curSelected < n) {
            WeekData& wd = WeekData::weeksLoaded[selectableWeeks[curSelected]];
            modFolder = wd.isMod ? wd.modFolder : "";
            bgName = wd.weekBackground;
        }

        if (bgName != activeBgName) {
            activeBgName = bgName;
            if (activeBgSheet) { Paths_freeSpriteSheet(activeBgSheet); activeBgSheet = nullptr; }
            if (!bgName.empty()) {
                AsyncLoadRequest req;
                req.type              = AsyncLoadRequest::BACKGROUND;
                req.modFolder         = modFolder;
                req.keyName           = bgName;
                req.fallbackKeyName   = "placeholder";
                req.allowBaseFallback = (getBaseBannerFrame(bgName) == nullptr);
                // Cancel previous bg request and push new one at front (high priority)
                LightLock_Lock(&loadLock);
                requestQueue.erase(
                    std::remove_if(requestQueue.begin(), requestQueue.end(),
                        [](const AsyncLoadRequest& r){ return r.type == AsyncLoadRequest::BACKGROUND; }),
                    requestQueue.end());
                requestQueue.push_front(req);
                LightLock_Unlock(&loadLock);
                queued = true;
            }
        }
    }

    // 5. Queue week banners in priority order: sel, sel-1, sel+1, sel-2, sel+2, sel-3, sel+3
    std::vector<int> order;
    order.push_back(curSelected);
    for (int delta = 1; delta <= 3; delta++) {
        if (curSelected - delta >= lo) order.push_back(curSelected - delta);
        if (curSelected + delta <= hi) order.push_back(curSelected + delta);
    }

    LightLock_Lock(&loadLock);
    for (int idx : order) {
        if (weekSheets.count(idx) || pendingWeekIndices.count(idx)) continue;
        const std::string& weekName = selectableWeeks[idx];
        WeekData& wd = WeekData::weeksLoaded[weekName];
        std::string bannerName = wd.weekName.empty() ? weekName : wd.weekName;
        AsyncLoadRequest req;
        req.type              = AsyncLoadRequest::WEEK_BANNER;
        req.weekIndex         = idx;
        req.modFolder         = wd.isMod ? wd.modFolder : "";
        req.keyName           = bannerName;
        req.altKeyName        = wd.weekName.empty() ? "" : weekName;
        req.fallbackKeyName   = "placeholder";
        req.allowBaseFallback = (!getBaseLevelFrame(bannerName) && !getBaseLevelFrame(weekName));
        requestQueue.push_back(req);
        pendingWeekIndices.insert(idx);
        queued = true;
    }
    LightLock_Unlock(&loadLock);

    if (queued) LightEvent_Signal(&loadEvent);
}

// TriggerDiffLoad: load difficulty sprite for current week

void StoryMenuState::triggerDiffLoad() {
    if (curWeekDiffs.empty()) return;

    if (!selectableWeeks.empty()) {
        std::string weekName = selectableWeeks[curSelected];
        std::string diffStr = (!curWeekDiffs.empty() && curDifficulty >= 0 && curDifficulty < (int)curWeekDiffs.size()) ? curWeekDiffs[curDifficulty] : "Normal";
        std::string suffix = "";
        if (diffStr == "Easy") suffix = "easy";
        else if (diffStr == "Hard") suffix = "hard";
        else if (diffStr != "Normal") {
            suffix = diffStr;
            for (char& c : suffix) c = (char)tolower((unsigned char)c);
        }
        float acc = weekIsLocked(weekName) ? 0.0f : Highscores::getWeekAccuracy(weekName, suffix);
        accuracyDisplay.setAccuracy(acc, isFirstDiffLoad);
        isFirstDiffLoad = false;
        std::string weekRating = weekIsLocked(weekName) ? "?" : Highscores::getWeekRating(weekName, suffix);
        accuracyDisplay.setRating(weekRating);
    }

    std::string diffStr = curWeekDiffs[curDifficulty];
    std::string lower = diffStr;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == activeDiffName) return;

    activeDiffName = lower;
    if (activeDiffSheet) { Paths_freeSpriteSheet(activeDiffSheet); activeDiffSheet = nullptr; }

    int n = (int)selectableWeeks.size();
    std::string modFolder = "";
    if (n > 0 && curSelected >= 0 && curSelected < n) {
        WeekData& wd = WeekData::weeksLoaded[selectableWeeks[curSelected]];
        modFolder = wd.isMod ? wd.modFolder : "";
    }
    activeDiffPathExists = true;

    AsyncLoadRequest req;
    req.type              = AsyncLoadRequest::DIFFICULTY;
    req.modFolder         = modFolder;
    req.keyName           = lower;
    req.altKeyName        = diffStr;
    req.fallbackKeyName   = "placeholder";
    req.allowBaseFallback = (getBaseDiffFrame(lower) == nullptr);
    // Cancel previous diff request, push at front
    LightLock_Lock(&loadLock);
    requestQueue.erase(
        std::remove_if(requestQueue.begin(), requestQueue.end(),
            [](const AsyncLoadRequest& r){ return r.type == AsyncLoadRequest::DIFFICULTY; }),
        requestQueue.end());
    requestQueue.push_front(req);
    LightLock_Unlock(&loadLock);
    LightEvent_Signal(&loadEvent);
}

bool StoryMenuState::weekBannerFileExists(const std::string& weekName) {
    auto it = bannerExistsCache.find(weekName);
    if (it != bannerExistsCache.end()) return it->second;
    return true;
}
