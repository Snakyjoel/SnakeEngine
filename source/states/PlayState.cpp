#include "PlayState.hpp"
#include "OptionsMenuState.hpp"
#include <sstream>
#include "../backend/MusicBeatState.hpp"
#include "../backend/AudioEngine.hpp"
#include "../backend/Conductor.hpp"
#include "SongParser.hpp"
#include "HexParser.hpp"
#include "MainMenuState.hpp"
#include "FreeplayState.hpp"
#include "ShaderManager.hpp"
#include "StoryMenuState.hpp"
#include "VideoState.hpp"
#include "../objects/InGameVideoPlayer.hpp"
#include "../backend/LuaManager.hpp"
#include "../backend/SpritesheetCache.hpp"
#include "../backend/TextureLoader.hpp"
#include "../backend/Ease.hpp"
#include "Achievements.hpp"
#include "ResultState.hpp"
#include <time.h>
#include "../backend/ModHandler.hpp"
#include "../backend/AsyncAssetManager.hpp"
#include <algorithm>
#include <3ds/allocator/vram.h>
#include <algorithm>
#include <cmath>
#include "../objects/Alphabet.hpp"
#include <iostream>
#include <stdio.h>
#include <fstream>
#include <sstream>
#include "../substates/PauseSubState.hpp"

extern void makeFontPixelPerfect(C2D_Font font);

static inline bool addrIsVRAM(const void* addr) {
    u32 v = (u32)addr;
    return v >= 0x1F000000 && v < 0x1F600000;
}

static void parseNoteXml(const std::string& xmlPath, C3D_Tex* tex, C2D_Image baseImg, std::vector<NoteSprite>& subs, std::vector<std::vector<NoteSprite>>* animFrames = nullptr) {
    subs.clear();
    subs.resize(24);
    for (auto& s : subs) {
        s.tex = tex;
    }
    if (animFrames) {
        animFrames->clear();
        animFrames->resize(24);
    }

    std::ifstream f(xmlPath);
    if (!f.is_open()) return;

    static Tex3DS_SubTexture defaultSubtex;
    if (baseImg.subtex == nullptr) {
        defaultSubtex.width = baseImg.tex ? baseImg.tex->width : 0;
        defaultSubtex.height = baseImg.tex ? baseImg.tex->height : 0;
        defaultSubtex.left = 0.0f;
        defaultSubtex.top = 0.0f;
        defaultSubtex.right = 1.0f;
        defaultSubtex.bottom = 1.0f;
        baseImg.subtex = &defaultSubtex;
    }

    float nw = baseImg.subtex->right  - baseImg.subtex->left;
    float nh = baseImg.subtex->bottom - baseImg.subtex->top;
    std::string line;
    while (std::getline(f, line)) {
        if (line.find("<SubTexture") == std::string::npos) continue;
        auto getValString = [&](const std::string& key) {
            size_t p = line.find(" " + key);
            if (p == std::string::npos) return std::string("");
            p = line.find("=", p + key.size() + 1);
            if (p == std::string::npos) return std::string("");
            p = line.find("\"", p + 1);
            if (p == std::string::npos) return std::string("");
            size_t e = line.find("\"", p + 1);
            if (e == std::string::npos) return std::string("");
            return line.substr(p + 1, e - p - 1);
        };
        auto getValFloat = [&](const std::string& key) {
            std::string val = getValString(key);
            return val.empty() ? 0.0f : (float)atof(val.c_str());
        };

        std::string name = getValString("name");
        float x = getValFloat("x");
        float y = getValFloat("y");
        float w = getValFloat("width");
        float h = getValFloat("height");
        bool rotated = getValString("rotated") == "true";
        float frameX = getValFloat("frameX");
        float frameY = getValFloat("frameY");
        float frameWidth = getValFloat("frameWidth");
        float frameHeight = getValFloat("frameHeight");

        int lane = -1;
        int slot = -1;

        if (name.find("arrowLEFT") != std::string::npos) { lane = 0; slot = 1; }
        else if (name.find("arrowDOWN") != std::string::npos) { lane = 1; slot = 1; }
        else if (name.find("arrowUP") != std::string::npos) { lane = 2; slot = 1; }
        else if (name.find("arrowRIGHT") != std::string::npos) { lane = 3; slot = 1; }

        else if (name.find("purple") != std::string::npos && name.find("hold") == std::string::npos && name.find("press") == std::string::npos && name.find("confirm") == std::string::npos) { lane = 0; slot = 2; }
        else if (name.find("blue") != std::string::npos && name.find("hold") == std::string::npos && name.find("press") == std::string::npos && name.find("confirm") == std::string::npos) { lane = 1; slot = 2; }
        else if (name.find("green") != std::string::npos && name.find("hold") == std::string::npos && name.find("press") == std::string::npos && name.find("confirm") == std::string::npos) { lane = 2; slot = 2; }
        else if (name.find("red") != std::string::npos && name.find("hold") == std::string::npos && name.find("press") == std::string::npos && name.find("confirm") == std::string::npos) { lane = 3; slot = 2; }

        else if (name.find("left press") != std::string::npos) { lane = 0; slot = 3; }
        else if (name.find("down press") != std::string::npos) { lane = 1; slot = 3; }
        else if (name.find("green press") != std::string::npos || name.find("up press") != std::string::npos) { lane = 2; slot = 3; }
        else if (name.find("right press") != std::string::npos) { lane = 3; slot = 3; }

        else if (name.find("left confirm") != std::string::npos) { lane = 0; slot = 0; }
        else if (name.find("down confirm") != std::string::npos) { lane = 1; slot = 0; }
        else if (name.find("up confirm") != std::string::npos) { lane = 2; slot = 0; }
        else if (name.find("right confirm") != std::string::npos) { lane = 3; slot = 0; }

        else if (name.find("purple hold piece") != std::string::npos) { lane = 0; slot = 4; }
        else if (name.find("blue hold piece") != std::string::npos) { lane = 1; slot = 4; }
        else if (name.find("green hold piece") != std::string::npos) { lane = 2; slot = 4; }
        else if (name.find("red hold piece") != std::string::npos) { lane = 3; slot = 4; }

        else if (name.find("purple end hold") != std::string::npos || name.find("pruple hold end") != std::string::npos) { lane = 0; slot = 5; }
        else if (name.find("blue hold end") != std::string::npos) { lane = 1; slot = 5; }
        else if (name.find("green hold end") != std::string::npos) { lane = 2; slot = 5; }
        else if (name.find("red hold end") != std::string::npos) { lane = 3; slot = 5; }

        if (lane != -1 && slot != -1) {
            int destIdx = lane * 6 + slot;
            NoteSprite ns;
            ns.tex = tex;
            ns.rotated = rotated;
            ns.w = w;
            ns.h = h;
            ns.frameX = frameX;
            ns.frameY = frameY;
            ns.frameWidth = frameWidth ? frameWidth : w;
            ns.frameHeight = frameHeight ? frameHeight : h;

            float pw = rotated ? h : w;
            float ph = rotated ? w : h;
            ns.sub.width = (u16)pw;
            ns.sub.height = (u16)ph;
            ns.sub.left = baseImg.subtex->left + (x * nw / baseImg.subtex->width);
            ns.sub.top = baseImg.subtex->top + (y * nh / baseImg.subtex->height);
            ns.sub.right = baseImg.subtex->left + ((x + pw) * nw / baseImg.subtex->width);
            ns.sub.bottom = baseImg.subtex->top + ((y + ph) * nh / baseImg.subtex->height);

            // Store the first frame in subs for backward compatibility fallback
            if (subs[destIdx].w == 0.0f) {
                subs[destIdx] = ns;
            }

            if (animFrames) {
                (*animFrames)[destIdx].push_back(ns);
            }
        }
    }
}

static void parseRatingXml(const std::string& xmlPath,
                           const C2D_Image& baseImage,
                           std::map<std::string, RatingFrame>& ratingSubtexs,
                           std::map<std::string, RatingFrame>& numSubtexs)
{
    if (!baseImage.subtex || !baseImage.tex) return;

    std::ifstream file(xmlPath);
    if (!file.is_open()) return;

    std::string line;
    float rw = baseImage.subtex->right - baseImage.subtex->left;
    float rh = baseImage.subtex->bottom - baseImage.subtex->top;
    float refW = (float)baseImage.subtex->width;
    float refH = (float)baseImage.subtex->height;
    if (refW <= 0.0f) refW = (float)baseImage.tex->width;
    if (refH <= 0.0f) refH = (float)baseImage.tex->height;

    while (std::getline(file, line)) {
        if (line.find("<SubTexture") != std::string::npos) {
            auto getVal = [&](const std::string& key) -> std::string {
                size_t pos = line.find(key + "=\"");
                if (pos == std::string::npos) return "0";
                pos += key.length() + 2;
                size_t end = line.find("\"", pos);
                if (end == std::string::npos) return "0";
                return line.substr(pos, end - pos);
            };

            std::string nameInfo = getVal("name");

            bool isDigit = false;
            std::string digitId = "";
            for (int d = 0; d <= 9; d++) {
                std::string dname = "num" + std::to_string(d);
                if (nameInfo.find(dname) != std::string::npos) {
                    isDigit = true;
                    digitId = dname;
                    break;
                }
            }

            float x = atof(getVal("x").c_str());
            float y = atof(getVal("y").c_str());
            float w = atof(getVal("width").c_str());
            float h = atof(getVal("height").c_str());
            std::string rotStr = getVal("rotated");
            bool rotated = (rotStr == "true" || rotStr == "1");
            float frameX = atof(getVal("frameX").c_str());
            float frameY = atof(getVal("frameY").c_str());
            float frameWidth = atof(getVal("frameWidth").c_str());
            float frameHeight = atof(getVal("frameHeight").c_str());

            if (frameWidth <= 0.0f) frameWidth = rotated ? h : w;
            if (frameHeight <= 0.0f) frameHeight = rotated ? w : h;

            RatingFrame rf;
            rf.rotated = rotated;
            rf.frameX = frameX;
            rf.frameY = frameY;
            rf.frameWidth = frameWidth;
            rf.frameHeight = frameHeight;
            rf.autoScale = 1.0f;

            rf.sub.width = (u16)w;
            rf.sub.height = (u16)h;
            rf.sub.left   = baseImage.subtex->left + (x * rw / refW);
            rf.sub.top    = baseImage.subtex->top  + (y * rh / refH);
            rf.sub.right  = baseImage.subtex->left + ((x + w) * rw / refW);
            rf.sub.bottom = baseImage.subtex->top  + ((y + h) * rh / refH);

            if (isDigit) {
                if (numSubtexs.find(digitId) == numSubtexs.end()) {
                    numSubtexs[digitId] = rf;
                }
            } else {
                std::string id = "shit";
                if (nameInfo.find("sick") != std::string::npos) id = "sick";
                else if (nameInfo.find("good") != std::string::npos) id = "good";
                else if (nameInfo.find("bad")  != std::string::npos) id = "bad";
                ratingSubtexs[id] = rf;
            }
        }
    }

    constexpr float REFERENCE_SICK_WIDTH = 160.0f;
    float skinW = 0.0f;
    auto itSick = ratingSubtexs.find("sick");
    if (itSick != ratingSubtexs.end()) {
        skinW = itSick->second.frameWidth;
    } else if (!ratingSubtexs.empty()) {
        skinW = ratingSubtexs.begin()->second.frameWidth;
    }

    if (skinW > 0.0f) {
        float autoScale = 1.0f;
        if (skinW > 200.0f) {
            autoScale = REFERENCE_SICK_WIDTH / skinW;
        } else if (skinW < 100.0f) {
            autoScale = REFERENCE_SICK_WIDTH / skinW;
        }
        for (auto& kv : ratingSubtexs) {
            kv.second.autoScale = autoScale;
        }
    }

    constexpr float REFERENCE_NUM_WIDTH = 44.0f;
    float numW = 0.0f;
    auto itNum0 = numSubtexs.find("num0");
    if (itNum0 != numSubtexs.end()) {
        numW = itNum0->second.frameWidth;
    } else if (!numSubtexs.empty()) {
        numW = numSubtexs.begin()->second.frameWidth;
    }

    if (numW > 0.0f) {
        float numAutoScale = 1.0f;
        if (numW > 60.0f) {
            numAutoScale = REFERENCE_NUM_WIDTH / numW;
        } else if (numW < 25.0f) {
            numAutoScale = REFERENCE_NUM_WIDTH / numW;
        }
        for (auto& kv : numSubtexs) {
            kv.second.autoScale = numAutoScale;
        }
    }
}

struct RawTexHeader {
    char magic[4];    // "RWTX"
    uint16_t width;   // Pow2 Width
    uint16_t height;  // Pow2 Height
    uint16_t origW;   // Original Width
    uint16_t origH;   // Original Height
};

void PlayState::updateLuaText(LuaText& t) {
    if (!t.dirty) return;
    if (t.buf) C2D_TextBufDelete(t.buf);
    t.buf = C2D_TextBufNew(t.text.length() + 32);
    C2D_TextFontParse(&t.c2dObj, vcrFont, t.buf, t.text.c_str());
    C2D_TextOptimize(&t.c2dObj);
    t.dirty = false;
}

PlayState* PlayState::instance = nullptr;
int PlayState::blueBalls = 0;
int PlayState::campaignScore = 0;
int PlayState::campaignSicks = 0;
int PlayState::campaignGoods = 0;
int PlayState::campaignBads = 0;
int PlayState::campaignShits = 0;
int PlayState::campaignMisses = 0;
int PlayState::campaignTotalNotes = 0;
int PlayState::campaignMaxCombo = 0;

inline float lerp(float a, float b, float t) {
    return a + t * (b - a);
}

static constexpr float DEG_TO_RAD = 0.017453292519943295f;

PlayState::PlayState(const std::string& songName, const std::string& difficulty, const std::string& modDir)
    : curSong(songName), currentDifficulty(difficulty), modDirectory(modDir) {
    isStoryMode = false;
}

PlayState::PlayState(const WeekData& week, int songIdx, const std::string& difficulty)
    : weekData(week), curSongIdx(songIdx) {
    isStoryMode = true;
    if (songIdx >= 0 && songIdx < (int)week.songs.size()) {
        curSong = week.songs[songIdx].name;
    }
    currentDifficulty = difficulty;
    modDirectory = week.modFolder;

    if (songIdx == 0) {
        campaignScore = 0;
        campaignSicks = 0;
        campaignGoods = 0;
        campaignBads = 0;
        campaignShits = 0;
        campaignMisses = 0;
        campaignTotalNotes = 0;
        campaignMaxCombo = 0;
    }
}



void PlayState::init() {
    MusicPlayer::stop();
    SpritesheetCache::get().clear();
    AudioEngine::clearSoundCache();
    spacing = 38.0f;
    if (ClientPrefs::middleScroll) {
        playerX = (ScreenWidthTop / 2.0f) - (spacing * 1.5f) - (spacing / 2.0f);
    } else {
        playerX = ScreenWidthTop - (spacing * 4.0f) - 16.0f;
    }
    for (int i = 0; i < 4; ++i) {
        customPlayerStrumX[i] = -9999.0f;
        customPlayerStrumY[i] = -9999.0f;
        customPlayerStrumAngle[i] = 0.0f;
        customPlayerStrumAlpha[i] = -1.0f;
        customPlayerStrumDirection[i] = 90.0f;
        customPlayerStrumScaleX[i] = 1.0f;
        customPlayerStrumScaleY[i] = 1.0f;
        customPlayerStrumColor[i] = 0xFFFFFFFF;
        customPlayerStrumVisible[i] = true;
        customPlayerStrumFlipX[i] = false;
        customPlayerStrumFlipY[i] = false;
        customPlayerStrumAntialiasing[i] = true;

        customOpponentStrumX[i] = -9999.0f;
        customOpponentStrumY[i] = -9999.0f;
        customOpponentStrumAngle[i] = 0.0f;
        customOpponentStrumAlpha[i] = -1.0f;
        customOpponentStrumDirection[i] = 90.0f;
        customOpponentStrumScaleX[i] = 1.0f;
        customOpponentStrumScaleY[i] = 1.0f;
        customOpponentStrumColor[i] = 0xFFFFFFFF;
        customOpponentStrumVisible[i] = true;
        customOpponentStrumFlipX[i] = false;
        customOpponentStrumFlipY[i] = false;
        customOpponentStrumAntialiasing[i] = true;
    }

    healthBarX = -9999.0f;
    healthBarY = -9999.0f;
    healthBarScaleX = 1.0f;
    healthBarScaleY = 1.0f;
    healthBarAlpha = 1.0f;
    healthBarColor = 0xFFFFFFFF;
    healthBarAngle = 0.0f;
    healthBarVisible = true;
    healthBarFlipX = false;
    healthBarFlipY = false;
    healthBarAntialiasing = true;

    healthBarBGX = -9999.0f;
    healthBarBGY = -9999.0f;
    healthBarBGScaleX = 1.0f;
    healthBarBGScaleY = 1.0f;
    healthBarBGAlpha = 1.0f;
    healthBarBGColor = 0xFFFFFFFF;
    healthBarBGAngle = 0.0f;
    healthBarBGVisible = true;
    healthBarBGFlipX = false;
    healthBarBGFlipY = false;
    healthBarBGAngle = 0.0f;

    timeBarX_val = -9999.0f;
    timeBarY_val = -9999.0f;
    timeBarScaleX = 1.0f;
    timeBarScaleY = 1.0f;
    timeBarAlpha = 1.0f;
    timeBarAngle = 0.0f;
    timeBarFlipX = false;
    timeBarFlipY = false;
    timeBarAntialiasing = true;

    timeBarBGX = -9999.0f;
    timeBarBGY = -9999.0f;
    timeBarBGScaleX = 1.0f;
    timeBarBGScaleY = 1.0f;
    timeBarBGAlpha = 1.0f;
    timeBarBGColor = 0xFFFFFFFF;
    timeBarBGAngle = 0.0f;
    timeBarBGVisible = true;
    timeBarBGFlipX = false;
    timeBarBGFlipY = false;
    timeBarBGAntialiasing = true;

    iconP1ScaleX = 1.0f;
    iconP1ScaleY = 1.0f;
    iconP1Color = 0xFFFFFFFF;
    iconP1Angle = 0.0f;
    iconP1FlipX = false;
    iconP1FlipY = false;
    iconP1Antialiasing = true;

    iconP2ScaleX = 1.0f;
    iconP2ScaleY = 1.0f;
    iconP2Color = 0xFFFFFFFF;
    iconP2Angle = 0.0f;
    iconP2FlipX = false;
    iconP2FlipY = false;
    iconP2Antialiasing = true;

    scoreTxtX = -9999.0f;
    scoreTxtY = -9999.0f;
    scoreTxtScaleX = 1.0f;
    scoreTxtScaleY = 1.0f;
    scoreTxtAlpha = 1.0f;
    scoreTxtAngle = 0.0f;
    scoreTxtFlipX = false;
    scoreTxtFlipY = false;
    scoreTxtAntialiasing = true;

    timeTxtX = -9999.0f;
    timeTxtY = -9999.0f;
    timeTxtScaleX = 1.0f;
    timeTxtScaleY = 1.0f;
    timeTxtAlpha = 1.0f;
    timeTxtAngle = 0.0f;
    timeTxtFlipX = false;
    timeTxtFlipY = false;
    timeTxtAntialiasing = true;

    countdownX = -9999.0f;
    countdownY = -9999.0f;
    countdownScaleX = 0.75f;
    countdownScaleY = 0.75f;
    countdownAngle = 0.0f;
    countdownVisible = true;
    countdownFlipX = false;
    countdownFlipY = false;
    countdownAntialiasing = true;
    countdownColor = 0xFFFFFFFF;

    camX_offset = 0.0f;
    camY_offset = 0.0f;
    camScaleX = 1.0f;
    camScaleY = 1.0f;
    camAngle = 0.0f;
    camAlpha = 1.0f;
    camVisible = true;
    camFlipX = false;
    camFlipY = false;

    hudX_offset = 0.0f;
    hudY_offset = 0.0f;
    hudScaleX = 1.0f;
    hudScaleY = 1.0f;
    hudAngle = 0.0f;
    hudAlpha = 1.0f;
    hudVisible = true;
    hudFlipX = false;
    hudFlipY = false;

    otherX_offset = 0.0f;
    otherY_offset = 0.0f;
    otherZoom = 1.0f;
    otherScaleX = 1.0f;
    otherScaleY = 1.0f;
    otherAngle = 0.0f;
    otherAlpha = 1.0f;
    otherVisible = true;
    otherFlipX = false;
    otherFlipY = false;

    scoreTxtVisible = true;
    scoreTxtColor = 0xFFFFFFFF;
    timeTxtVisible = true;
    timeTxtColor = 0xFFFFFFFF;

    iconP1X = -9999.0f;
    iconP1Y = -9999.0f;
    iconP1Scale = 1.0f;
    iconP1Alpha = 1.0f;
    iconP1Visible = true;

    iconP2X = -9999.0f;
    iconP2Y = -9999.0f;
    iconP2Scale = 1.0f;
    iconP2Alpha = 1.0f;
    iconP2Visible = true;

    healthBarColor = 0xFFFFFFFF;
    healthBarBGColor = 0xFFFFFFFF;
    timeBarColor = 0xFFFFFFFF;
    timeBarBGColor = 0xFFFFFFFF;
    timeBarVisible = true;
    healthBarVisible = true;
    healthBarBGVisible = true;
    endedSong = false;
    botplayTextBuf = nullptr;
    timeTextBuf = nullptr;
    cachedTimeLeft = -1;
    cachedTimeBarType = -1;
    printf("\x1b[1;1HPlayState::init start\n");

    time_t now = time(nullptr);
    tm* ltm = localtime(&now);
    if (ltm->tm_wday == 5) Achievements::unlockAchievement("justlikethegame");

    AsyncAssetManager::get().suspend();

    extern C2D_Font globalVCRFont;
    vcrFont = globalVCRFont;

    printf("\x1b[2;1H[System] Loading %s...\n", curSong.c_str());

    PlayState::instance = this;

    // Ensure currentModFolder is properly set and protected from Freeplay thread race conditions
    if (!modDirectory.empty()) {
        ModHandler::get().currentModFolder = modDirectory;
    } else if (ModHandler::get().currentModFolder.empty()) {
        // Fallback auto-detection: find which mod contains this song's chart
        std::string sFolder = curSong;
        std::transform(sFolder.begin(), sFolder.end(), sFolder.begin(), ::tolower);
        std::replace(sFolder.begin(), sFolder.end(), ' ', '-');
        std::string detectedMod = ModHandler::get().getModFolderOfFile("data/" + sFolder + "/" + sFolder + ".json");
        if (!detectedMod.empty()) {
            ModHandler::get().currentModFolder = detectedMod;
            modDirectory = detectedMod;
        }
    }

    std::string sPath = Paths::songJson(curSong, currentDifficulty);
    songData = SongParser::loadJson(sPath);

    bool isPixelSkinGlobal =
        SongParser::arrowSkin.size() >= 6 &&
        SongParser::arrowSkin.compare(SongParser::arrowSkin.size() - 6, 6, "-pixel") == 0;

    songNotes = songData.notes;
    for (auto& n : songNotes) {
        if (isPixelSkinGlobal) {
            n.antialiasing = false;
        } else if (!n.texture.empty() && n.texture.size() >= 6 && n.texture.compare(n.texture.size() - 6, 6, "-pixel") == 0) {
            n.antialiasing = false;
        }
    }

    if (isPixelSkinGlobal) {
        for (int i = 0; i < 4; i++) {
            customPlayerStrumAntialiasing[i] = false;
            customOpponentStrumAntialiasing[i] = false;
        }
    }

    showGrid = ClientPrefs::drawGrid;
    vcrFontBuf = C2D_TextBufNew(2048);

    botplayTextBuf = nullptr;
    timeTextBuf = nullptr;
    lyricsTextBuf = nullptr;
    currentLyrics = "";

    arrowSkinScaleFactor = 1.0f;
    bool hasCustomSkin = false;
    std::string skinName = "";
    std::string t3xPath = "";
    std::string xmlPath = "";

    if (!SongParser::arrowSkin.empty()) {
        skinName = SongParser::arrowSkin;
        std::string skinKey = "noteSkins/" + skinName;
        t3xPath = Paths::image(skinKey);
        xmlPath = Paths::xml(skinKey);
        if (Paths::fileExists(t3xPath) && Paths::fileExists(xmlPath)) {
            hasCustomSkin = true;
        }
    }

    if (hasCustomSkin) {
        bool isPng = (t3xPath.find(".png") != std::string::npos);
        C2D_SpriteSheet skinSheet = isPng ? nullptr : C2D_SpriteSheetLoad(t3xPath.c_str());
        C2D_Image skinImg;
        skinImg.tex = nullptr;
        skinImg.subtex = nullptr;

        if (skinSheet) {
            skinImg = C2D_SpriteSheetGetImage(skinSheet, 0);
        } else {
            std::string pngPath = t3xPath;
            if (!isPng) {
                size_t dot = pngPath.find_last_of('.');
                if (dot != std::string::npos) pngPath = pngPath.substr(0, dot) + ".png";
            }
            C3D_Tex* tex = nullptr;
            Tex3DS_SubTexture* sub = nullptr;
            if (TextureLoader::loadPng(pngPath, &tex, &sub)) {
                skinImg.tex = tex;
                skinImg.subtex = sub;
            }
        }

        if (skinImg.tex && skinImg.subtex) {
                bool isPixelSkin =
                    skinName.size() >= 6 &&
                    skinName.compare(skinName.size() - 6, 6, "-pixel") == 0;

                C3D_TexSetFilter(
                    skinImg.tex,
                    (ClientPrefs::globalAntialiasing && !isPixelSkin) ? GPU_LINEAR : GPU_NEAREST,
                    (ClientPrefs::globalAntialiasing && !isPixelSkin) ? GPU_LINEAR : GPU_NEAREST
                );

                parseNoteXml(xmlPath, skinImg.tex, skinImg, noteSubtexs, &noteSubtexFrames);

                // Compute scale so the custom skin visually matches the default note size (73.0f reference)
                float customArrowW = (noteSubtexs.size() > 1) ? noteSubtexs[0 * 6 + 1].w : 0.0f;
                if (customArrowW > 0.0f) {
                    arrowSkinScaleFactor = 73.0f / customArrowW;
                }

                noteSheet = skinSheet;
                printf("\x1b[6;1H[ArrowSkin] Loaded custom: %s (scale x%.2f)\x1b[K\n",
                       skinName.c_str(), arrowSkinScaleFactor);
        } else {
            printf("\x1b[6;1HWARN: ArrowSkin could not load: %s\x1b[K\n", skinName.c_str());
            hasCustomSkin = false; // Fallback to default
        }
    }

    if (!hasCustomSkin) {
        auto* csNote = SpritesheetCache::get().load("shared/images/noteSkins/NOTE_assets");
        noteSheet = csNote ? csNote->sheet : nullptr;

        if (noteSheet) {
            C2D_Image mainNoteImg = C2D_SpriteSheetGetImage(noteSheet, 0);
            if (mainNoteImg.tex) C3D_TexSetFilter(mainNoteImg.tex, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);
            if (mainNoteImg.subtex == nullptr) {
                 printf("\x1b[10;1HERROR: NOTE_assets subtex is NULL\n");
                 return;
            }
            parseNoteXml(Paths::resolve("romfs:/shared/images/noteSkins/NOTE_assets.xml"), mainNoteImg.tex, mainNoteImg, noteSubtexs, &noteSubtexFrames);
            float defaultArrowW = (noteSubtexs.size() > 1) ? noteSubtexs[0 * 6 + 1].w : 0.0f;
            if (defaultArrowW > 0.0f) {
                arrowSkinScaleFactor = 73.0f / defaultArrowW;
            }
        } else {
            printf("\x1b[6;1HERROR: Could not load NOTE_assets\n");
        }
    }

    AudioEngine::initMissSounds();

    bool loadedCustomRating = false;
    if (!SongParser::ratingSkin.empty()) {
        std::string skinName = SongParser::ratingSkin;
        std::string t3xPath = Paths::image("ratingSkins/" + skinName);
        std::string xmlPath = Paths::xml("ratingSkins/" + skinName);

        if (Paths::fileExists(t3xPath) && Paths::fileExists(xmlPath)) {
            auto* csSkin = SpritesheetCache::get().load("images/ratingSkins/" + skinName);
            if (csSkin) {
                if (csSkin->sheet) {
                    ratingSheet = csSkin->sheet;
                    ratingBaseImage = C2D_SpriteSheetGetImage(ratingSheet, 0);
                } else if (csSkin->rawTex) {
                    ratingBaseImage.tex = csSkin->rawTex;
                    ratingBaseImage.subtex = csSkin->rawSub;
                }
            }
            if (ratingBaseImage.tex) {
                     bool isPixelRating =
                         skinName.size() >= 6 &&
                         skinName.compare(skinName.size() - 6, 6, "-pixel") == 0;
                     C3D_TexSetFilter(
                         ratingBaseImage.tex,
                         (ClientPrefs::globalAntialiasing && !isPixelRating) ? GPU_LINEAR : GPU_NEAREST,
                         (ClientPrefs::globalAntialiasing && !isPixelRating) ? GPU_LINEAR : GPU_NEAREST
                     );

                static Tex3DS_SubTexture defaultRatingSubtex;
                if (ratingBaseImage.subtex == nullptr) {
                    defaultRatingSubtex.width = ratingBaseImage.tex ? ratingBaseImage.tex->width : 0;
                    defaultRatingSubtex.height = ratingBaseImage.tex ? ratingBaseImage.tex->height : 0;
                    defaultRatingSubtex.left = 0.0f;
                    defaultRatingSubtex.top = 0.0f;
                    defaultRatingSubtex.right = 1.0f;
                    defaultRatingSubtex.bottom = 1.0f;
                    ratingBaseImage.subtex = &defaultRatingSubtex;
                }

                if (ratingBaseImage.subtex != nullptr) {
                    parseRatingXml(xmlPath, ratingBaseImage, ratingSubtexs, numSubtexs);
                    loadedCustomRating = true;
                    printf("[RatingSkin] Loaded custom rating skin: %s\n", skinName.c_str());
                }
            }
        }
    }

    if (!loadedCustomRating) {
        auto* csRating = SpritesheetCache::get().load("shared/images/ratingSkins/rating");
        if (csRating) {
            if (csRating->sheet) {
                ratingSheet = csRating->sheet;
                ratingBaseImage = C2D_SpriteSheetGetImage(ratingSheet, 0);
            } else if (csRating->rawTex) {
                ratingBaseImage.tex = csRating->rawTex;
                ratingBaseImage.subtex = csRating->rawSub;
            }
        }
        if (ratingBaseImage.tex) {
            C3D_TexSetFilter(ratingBaseImage.tex, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);

            static Tex3DS_SubTexture defaultRatingSubtex;
            if (ratingBaseImage.subtex == nullptr) {
                defaultRatingSubtex.width = ratingBaseImage.tex ? ratingBaseImage.tex->width : 0;
                defaultRatingSubtex.height = ratingBaseImage.tex ? ratingBaseImage.tex->height : 0;
                defaultRatingSubtex.left = 0.0f;
                defaultRatingSubtex.top = 0.0f;
                defaultRatingSubtex.right = 1.0f;
                defaultRatingSubtex.bottom = 1.0f;
                ratingBaseImage.subtex = &defaultRatingSubtex;
            }

            if (ratingBaseImage.subtex != nullptr) {
                parseRatingXml("romfs:/shared/images/ratingSkins/rating.xml", ratingBaseImage, ratingSubtexs, numSubtexs);
            }
        } else {
            printf("\x1b[6;1HERROR: Could not load ratingSheet\n");
        }
    }

    AudioEngine::initCountdownSounds();
    auto* csCountdown = SpritesheetCache::get().load("shared/images/countdown");
    countdownSheet = csCountdown ? csCountdown->sheet : nullptr;
    if (countdownSheet) {
        C2D_Image cBaseImage = C2D_SpriteSheetGetImage(countdownSheet, 0);
        if (cBaseImage.tex) C3D_TexSetFilter(cBaseImage.tex, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST, ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);
        if (cBaseImage.subtex != nullptr) {
            std::ifstream file("romfs:/shared/images/countdown.xml");
            std::string line;
            float rw = cBaseImage.subtex->right - cBaseImage.subtex->left;
            float rh = cBaseImage.subtex->bottom - cBaseImage.subtex->top;

            while (std::getline(file, line)) {
                if (line.find("<SubTexture") != std::string::npos) {
                    auto getVal = [&](const std::string& key) {
                        size_t pos = line.find(key + "=\"");
                        if (pos == std::string::npos) return std::string("0");
                        pos += key.length() + 2;
                        size_t end = line.find("\"", pos);
                        return line.substr(pos, end - pos);
                    };

                    std::string nameInfo = getVal("name");
                    std::string id = "go";
                    if (nameInfo.find("ready") != std::string::npos) id = "ready";
                    else if (nameInfo.find("set") != std::string::npos) id = "set";

                    Tex3DS_SubTexture sub;
                    float x = atof(getVal("x").c_str());
                    float y = atof(getVal("y").c_str());
                    float w = atof(getVal("width").c_str());
                    float h = atof(getVal("height").c_str());

                    sub.width = (u16)w;
                    sub.height = (u16)h;
                    sub.left = cBaseImage.subtex->left + (x * rw / (float)cBaseImage.subtex->width);
                    sub.top = cBaseImage.subtex->top + (y * rh / (float)cBaseImage.subtex->height);
                    sub.right = cBaseImage.subtex->left + ((x + w) * rw / (float)cBaseImage.subtex->width);
                    sub.bottom = cBaseImage.subtex->top + ((y + h) * rh / (float)cBaseImage.subtex->height);

                    countdownSubtexs[id] = sub;
                }
            }
        }
    }

    printf("\x1b[4;1HNotes: %d\x1b[K\n", (int)songNotes.size());

    if (songNotes.empty()) {
        printf("\x1b[9;1HWARN: Chart empty or not found!\n");
    }

    printf("\x1b[5;1HSorting notes...\n");
    std::sort(songNotes.begin(), songNotes.end(), [](const Note& a, const Note& b) {
        return a.strumTime < b.strumTime;
    });
    printf("\x1b[5;1HSorting notes... OK\n");

    std::string instPath = Paths::audio("songs/" + curSong, "inst.ogg");
    std::string vocPath = Paths::audio("songs/" + curSong, "Voices.ogg");
    if (!Paths::fileExists(vocPath)) vocPath = Paths::audio("songs/" + curSong, "voices.ogg");

    if (!AudioEngine::init(instPath.c_str(), vocPath.c_str())) {
        printf("\x1b[9;1HERROR: Could not load audio!\n");
    }

    gf = new Character();
    std::string gfPath = Paths::characterJson(SongParser::gfVersion);
    gf->loadFromPsychJson(gfPath);
    if (gf->curAnim.empty()) {
        gf->loadFromPsychJson(Paths::characterJson("gf")); // fallback
    }
    if (gf->curCharacterName.empty() || gf->curCharacterName == "bf-pixel") {
        gf->curCharacterName = SongParser::gfVersion.empty() ? "gf" : SongParser::gfVersion;
    }
    AsyncAssetManager::get().cacheCharacter(gf->curCharacterName, gf);

    bf = new Character();
    std::string bfPath = Paths::characterJson(SongParser::player1);
    bf->loadFromPsychJson(bfPath);
    if (bf->curAnim.empty()) {
        bf->loadFromPsychJson(Paths::characterJson("bf-pixel")); // fallback
    }
    bf->isPlayer = true;
    if (bf->curCharacterName.empty()) {
        bf->curCharacterName = SongParser::player1.empty() ? "bf" : SongParser::player1;
    }
    AsyncAssetManager::get().cacheCharacter(bf->curCharacterName, bf);

    dad = new Character();
    std::string dadPath = Paths::characterJson(SongParser::player2);
    dad->loadFromPsychJson(dadPath);
    if (dad->curAnim.empty()) {
        dad->loadFromPsychJson(Paths::characterJson("bf-pixel")); // fallback
    }
    if (dad->curCharacterName.empty()) {
        dad->curCharacterName = SongParser::player2.empty() ? "dad" : SongParser::player2;
    }
    AsyncAssetManager::get().cacheCharacter(dad->curCharacterName, dad);

    std::string stageJsonResolved = Paths::stageJson(SongParser::stage);
    currentStage = new Stage(stageJsonResolved);
    if (currentStage) {
        isPixelStage = currentStage->isPixelStage;
    }

    // Set initial character positions from stage data
    if (bf) { bf->x += currentStage->bfX; bf->y += currentStage->bfY; }
    if (dad) { dad->x += currentStage->dadX; dad->y += currentStage->dadY; }
    if (gf) { gf->x += currentStage->gfX; gf->y += currentStage->gfY; }

    targetZoom = currentStage->defaultZoom;
    camZoom = targetZoom;

    if (!songData.sections.empty()) {
        curSection = 0;
        focusCamera(songData.sections[0].mustHitSection);
        camX = camFollowX;
        camY = camFollowY;
    } else if (currentStage && dad) {
        focusCamera(false);
        camX = camFollowX;
        camY = camFollowY;
    }

    nextNoteIndex = 0;

    receptorY = ClientPrefs::downscroll ? ScreenHeight - 60.0f : 20.0f;
    spacing = 38.0f;
    noteScale = 0.5f * arrowSkinScaleFactor;

    startTimerActive = true;
    countdownTick = 0;
    countdownActive = false;
    countdownAlpha = 0.0f;
    countdownScale = 1.0f;
    countdownYOffset = 0.0f;
    countdownTimer = 0.0f;
    currentCountdownFrame = "";

    Conductor::songPosition = -(Conductor::crochet * 5);

    musicStarted = false;
    lastBeat = 0;
    health = 1.0f;
    vocalMuteTimer = 0.0f;
    songLength = AudioEngine::getTotalTime();

    score = 0;
    misses = 0;
    combo = 0;
    maxCombo = 0;
    totalNoteScore = 0;
    accuracy = 0.0f;
    cachedTotalNotesHit = -1;
    for (int r = 0; r < MAX_RATING_POPUPS; r++) ratingPopups[r].active = false;
    for (int d = 0; d < MAX_COMBO_DIGITS; d++) comboDigits[d].active = false;
    ratingSpawnCounter = 0;
    digitSpawnCounter = 0;
    iconBump = 1.0f;
    hudZoom = 1.0f;
    scoreZoom = 1.0f;

    autoIconPosition = true;
    iconP1X = -9999.0f;
    iconP1Y = -9999.0f;
    iconP2X = -9999.0f;
    iconP2Y = -9999.0f;
    iconP1Alpha = 1.0f;
    iconP2Alpha = 1.0f;
    iconP1Scale = 1.0f;
    iconP2Scale = 1.0f;
    iconP1Visible = true;
    iconP2Visible = true;

    curSongDifficulties.clear();
    std::string diffStr = "";
    if (isStoryMode) {
        diffStr = weekData.difficulties;
    } else {
        for (const auto& pair : WeekData::weeksLoaded) {
            for (const auto& s : pair.second.songs) {
                if (s.name == curSong) {
                    diffStr = pair.second.difficulties;
                    break;
                }
            }
            if (!diffStr.empty()) break;
        }
    }
    if (!diffStr.empty()) {
        std::stringstream ss(diffStr);
        std::string d;
        while (std::getline(ss, d, ',')) {
            size_t first = d.find_first_not_of(' ');
            if (first == std::string::npos) continue;
            size_t last = d.find_last_not_of(' ');
            curSongDifficulties.push_back(d.substr(first, last - first + 1));
        }
    }
    if (curSongDifficulties.empty()) {
        curSongDifficulties = {"Easy", "Normal", "Hard"};
    }

    lastBeat = -1;

    if (Conductor::stepCrochet == 0) Conductor::stepCrochet = 1.0f; // Prevent div by zero

    MusicBeatState::init();
    printf("\x1b[12;1HInit Base... OK\n");
    ratingName = "?";
    gridOffset = 0.0f;

    loadHealthIcon(iconBf,  bf  ? bf->healthIcon  : "face");
    loadHealthIcon(iconDad, dad ? dad->healthIcon : "face");

    score = 0; misses = 0; hits = 0; combo = 0; maxCombo = 0;
    lastBeat = 0;
    // Reset dance toggle so countdown always starts from danceRight consistently
    if (gf)  gf->danced  = false;
    if (dad) dad->danced = false;
    if (bf)  bf->danced  = false;


    for(int i=0; i<4; i++) {
        keyPressed[i] = false; keyHeld[i] = false; keyHitRecently[i] = false;
        receptorTimer[i] = 0; receptorTimer[4+i] = 0;
    }
    for(int i=0; i<8; i++) {
        receptorActiveSlot[i] = 1;
        receptorAnimTime[i] = 0.0f;
    }

    LuaManager::get().init();

    // --- Instantiate Note Underlay Sprites ---
    {
        auto createUnderlaySprite = [&](const std::string& tag, float defaultAlpha, float x, float w, u32 defaultColor) {
            StageSprite s;
            s.name = tag;
            s.isGraphic = true;
            s.graphicColor = defaultColor;
            s.alpha = defaultAlpha;
            s.visible = (defaultAlpha > 0.01f);
            s.camera = "camHUD";
            s.front = false; // Behind receptors
            s.x = x;
            s.y = 0.0f;
            s.graphicWidth = w;
            s.graphicHeight = ScreenHeight; // 240.0f
            s.scaleX = 1.0f;
            s.scaleY = 1.0f;
            s.scrollX = 1.0f;
            s.scrollY = 1.0f;

            luaSpriteIndices[tag] = luaSprites.size();
            luaSprites.push_back(s);
        };

        float padding = 4.0f;
        // 1. bfNoteUnderlay (only if player underlay should show)
        if (ClientPrefs::noteUnderlayAlpha > 0.01f) {
            createUnderlaySprite("bfNoteUnderlay", ClientPrefs::noteUnderlayAlpha, getLaneX(0, true) - padding, (getLaneX(3, true) + spacing) - getLaneX(0, true) + 2.0f * padding, playerUnderlayColor);
        }

        // 2. dadNoteUnderlay / dadNoteUnderlayL / dadNoteUnderlayR (only if opponent underlay should show)
        bool showOpp = ClientPrefs::opponentStrums && ClientPrefs::opponentUnderlay;
        if (showOpp && ClientPrefs::noteUnderlayAlpha > 0.01f) {
            if (!ClientPrefs::middleScroll) {
                createUnderlaySprite("dadNoteUnderlay", ClientPrefs::noteUnderlayAlpha, getLaneX(0, false) - padding, (getLaneX(3, false) + spacing) - getLaneX(0, false) + 2.0f * padding, opponentUnderlayColor);
            } else {
                createUnderlaySprite("dadNoteUnderlayL", ClientPrefs::noteUnderlayAlpha, getLaneX(0, false) - padding, (getLaneX(1, false) + spacing) - getLaneX(0, false) + 2.0f * padding, opponentUnderlayColor);
                createUnderlaySprite("dadNoteUnderlayR", ClientPrefs::noteUnderlayAlpha, getLaneX(2, false) - padding, (getLaneX(3, false) + spacing) - getLaneX(2, false) + 2.0f * padding, opponentUnderlayColor);
            }
        }
    }

    std::string stageName = SongParser::stage;
    std::string luaPath = Paths::stageLua(stageName);

    if (!Paths::fileExists(luaPath) && !Paths::fileExists(Paths::stageJson(stageName))) {
        // Fallback to default "Stage" if custom stage missing
        stageName = "Stage";
        luaPath = Paths::stageLua(stageName);
        if (!Paths::fileExists(luaPath) && !Paths::fileExists(Paths::stageJson(stageName))) {
            stageName = "StageTest";
            luaPath = "romfs:/preload/stages/StageTest.lua";
        }
    }

    // Load global Lua scripts first
    auto globalScripts = Paths::globalLuaScripts();
    for (const auto& scriptPath : globalScripts) {
        LuaManager::get().runScript(scriptPath);
    }

    if (Paths::fileExists(luaPath)) {
        LuaManager::get().runScript(luaPath);
    }

    // Load song-specific Lua scripts from romfs:/preload/data/<song>/
    auto songScripts = Paths::songLuaScripts(curSong);
    for (const auto& scriptPath : songScripts) {
        LuaManager::get().runScript(scriptPath);
    }

    // Load custom events from the song chart
    std::vector<std::string> eventTypes;
    for (const auto& ev : songData.events) {
        if (std::find(eventTypes.begin(), eventTypes.end(), ev.name) == eventTypes.end()) {
            eventTypes.push_back(ev.name);
        }
    }
    auto eventScripts = Paths::eventLuaScripts(eventTypes);
    for (const auto& scriptPath : eventScripts) {
        LuaManager::get().runScript(scriptPath);
    }

    // Load custom notes from the song chart
    std::vector<std::string> noteTypes;
    for (const auto& n : songData.notes) {
        if (!n.noteType.empty() && std::find(noteTypes.begin(), noteTypes.end(), n.noteType) == noteTypes.end()) {
            noteTypes.push_back(n.noteType);
        }
    }
    std::vector<std::string> noteScripts;
    for (const auto& nt : noteTypes) {
        std::string scriptPath = Paths::customNoteLuaScript(nt);
        if (!scriptPath.empty()) {
            noteScripts.push_back(scriptPath);
            LuaManager::get().runScript(scriptPath);
        }
    }

    LuaManager::get().callFunction("onCreate");
    LuaManager::get().callFunction("onCreatePost");

    // Pre-scan all song and event scripts to pre-allocate required camera shader buffers at song init
    std::vector<std::string> allScriptPaths = globalScripts;
    if (Paths::fileExists(luaPath)) allScriptPaths.push_back(luaPath);
    allScriptPaths.insert(allScriptPaths.end(), songScripts.begin(), songScripts.end());
    allScriptPaths.insert(allScriptPaths.end(), eventScripts.begin(), eventScripts.end());
    allScriptPaths.insert(allScriptPaths.end(), noteScripts.begin(), noteScripts.end());
    ShaderManager::get().preloadShadersForSong(allScriptPaths);


    // Cache any custom textures applied by Lua scripts in onCreatePost
    for (const auto& n : songNotes) {
        if (n.texture.empty()) continue;
        if (customNoteSheets.find(n.texture) != customNoteSheets.end()) continue;
        if (customNoteImages.find(n.texture) != customNoteImages.end()) continue;

        std::string tPath = Paths::image(n.texture);
        std::string rawPath = ModHandler::get().getModPath("images/" + n.texture + ".rawtex");
        if (rawPath.empty() && Paths::fileExists("romfs:/preload/images/" + n.texture + ".rawtex")) {
            rawPath = "romfs:/preload/images/" + n.texture + ".rawtex";
        }
        if (rawPath.empty() && Paths::fileExists("romfs:/shared/images/" + n.texture + ".rawtex")) {
            rawPath = "romfs:/shared/images/" + n.texture + ".rawtex";
        }

        if (Paths::fileExists(rawPath)) {
            FILE* f = fopen(rawPath.c_str(), "rb");
            if (f) {
                struct RawTexHeader { char magic[4]; uint16_t w; uint16_t h; uint16_t ow; uint16_t oh; } header;
                if (fread(&header, sizeof(RawTexHeader), 1, f) == 1 && strncmp(header.magic, "RWTX", 4) == 0) {
                    size_t sz = (size_t)header.w * header.h * 4;
                    void* tempBuf = linearAlloc(sz);
                    if (tempBuf) {
                        fread(tempBuf, sz, 1, f);
                        C3D_Tex* tex = new C3D_Tex();
                        if (C3D_TexInit(tex, header.w, header.h, GPU_RGBA8)) {
                            if (tex->data) linearFree(tex->data);
                            tex->data = tempBuf;
                            C3D_TexFlush(tex);

                            bool isPixelNote =
                                n.texture.size() >= 6 &&
                                n.texture.compare(n.texture.size() - 6, 6, "-pixel") == 0;
                            C3D_TexSetFilter(
                                tex,
                                (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST,
                                (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST
                            );

                            Tex3DS_SubTexture* sub = new Tex3DS_SubTexture();
                            sub->width = header.ow;
                            sub->height = header.oh;
                            sub->left = 0.0f;
                            sub->top = 1.0f;
                            sub->right = (float)header.ow / header.w;
                            sub->bottom = 1.0f - ((float)header.oh / header.h);

                            C2D_Image img;
                            img.tex = tex;
                            img.subtex = sub;
                            customNoteImages[n.texture] = img;
                        } else {
                            delete tex;
                            linearFree(tempBuf);
                        }
                    }
                }
                fclose(f);
            }
        } else if (Paths::fileExists(tPath)) {
            bool isPng = (tPath.find(".png") != std::string::npos);
            if (isPng) {
                C3D_Tex* tex = nullptr;
                Tex3DS_SubTexture* sub = nullptr;
                if (TextureLoader::loadPng(tPath, &tex, &sub)) {
                    bool isPixelNote =
                        n.texture.size() >= 6 &&
                        n.texture.compare(n.texture.size() - 6, 6, "-pixel") == 0;
                    C3D_TexSetFilter(
                        tex,
                        (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST,
                        (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST
                    );
                    C2D_Image img;
                    img.tex = tex;
                    img.subtex = sub;
                    customNoteImages[n.texture] = img;
                }
            } else {
                auto* csCustom = SpritesheetCache::get().load("images/" + n.texture);
                C2D_SpriteSheet sheet = csCustom ? csCustom->sheet : nullptr;
                if (sheet) {
                    customNoteSheets[n.texture] = sheet;
                    C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                    if (img.tex) {
                        bool isPixelNote =
                            n.texture.size() >= 6 &&
                            n.texture.compare(n.texture.size() - 6, 6, "-pixel") == 0;
                        C3D_TexSetFilter(
                            img.tex,
                            (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST,
                            (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST
                        );
                    }
                } else if (csCustom && csCustom->rawTex) {
                    bool isPixelNote =
                        n.texture.size() >= 6 &&
                        n.texture.compare(n.texture.size() - 6, 6, "-pixel") == 0;
                    C3D_TexSetFilter(
                        csCustom->rawTex,
                        (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST,
                        (ClientPrefs::globalAntialiasing && !isPixelNote) ? GPU_LINEAR : GPU_NEAREST
                    );
                    C2D_Image img;
                    img.tex = csCustom->rawTex;
                    img.subtex = csCustom->rawSub;
                    customNoteImages[n.texture] = img;
                } else {
                    printf("\x1b[14;1HWARN: Custom note texture not found: %s\x1b[K\n", n.texture.c_str());
                }
            }
        } else {
            printf("\x1b[14;1HWARN: Custom note texture not found: %s\x1b[K\n", n.texture.c_str());
        }

        bool hasTexture = (customNoteImages.find(n.texture) != customNoteImages.end()) ||
                          (customNoteSheets.find(n.texture) != customNoteSheets.end());
        if (hasTexture) {
            std::string xmlPath = Paths::xml(n.texture);
            if (Paths::fileExists(xmlPath)) {
                C3D_Tex* tex = nullptr;
                C2D_Image imgBase = {nullptr, nullptr};
                auto itImg = customNoteImages.find(n.texture);
                if (itImg != customNoteImages.end()) {
                    tex = itImg->second.tex;
                    imgBase = itImg->second;
                } else {
                    auto itSheet = customNoteSheets.find(n.texture);
                    if (itSheet != customNoteSheets.end()) {
                        imgBase = C2D_SpriteSheetGetImage(itSheet->second, 0);
                        tex = imgBase.tex;
                    }
                }
                if (tex) {
                    parseNoteXml(xmlPath, tex, imgBase, customNoteSubtexs[n.texture], &customNoteSubtexFrames[n.texture]);
                }
            } else {
                customNoteIsSingleSprite.insert(n.texture);
            }
        }
    }

    // Resume background loading thread now that all init IO is complete
    AsyncAssetManager::get().resume();
}

void PlayState::updateCamera(float dt) {
    gridOffset += dt * 64.0f;

    if (!songData.sections.empty()) {
        int numSections = (int)songData.sections.size();
        if (curSection >= 0 && curSection < numSections &&
            Conductor::songPosition >= songData.sections[curSection].startTime &&
            Conductor::songPosition < songData.sections[curSection].endTime) {
            // Fast-path: songPosition is still in curSection
        } else {
            int startSec = (curSection >= 0 && curSection < numSections) ? curSection : 0;
            for (int i = startSec; i < numSections; i++) {
                if (Conductor::songPosition >= songData.sections[i].startTime && Conductor::songPosition < songData.sections[i].endTime) {
                    if (curSection != i) {
                        curSection = i;
                        focusCamera(songData.sections[i].mustHitSection);
                        std::string newFocus = songData.sections[i].mustHitSection ? "boyfriend" : "dad";
                        if (newFocus != lastCameraFocus) {
                            lastCameraFocus = newFocus;
                            LuaManager::get().callFunction("onMoveCamera", {newFocus});
                        }
                    }
                    break;
                }
            }
        }
    }

    camZoom = lerp(camZoom, targetZoom, dt * 3.1f);
    hudZoom = lerp(hudZoom, 1.0f, dt * 3.1f);
    iconBump = lerp(iconBump, 1.0f, dt * 8.0f);
    scoreZoom = lerp(scoreZoom, 1.0f, dt * 10.0f);

    if (autoIconPosition) {
        float healthBarW = 200.0f;
        float healthBarX = 100.0f;
        float healthBarY = ClientPrefs::downscroll ? 20.0f : ScreenHeight - 20.0f;
        float healthPerc = health * 0.5f;

        float unzoomed_divX  = healthBarX + healthBarW * (1.0f - healthPerc);
        float iconHalf = 21.0f;
        float iconCenterY = healthBarY + 2.5f;

        // P2 (enemy, positive scale): C2D_DrawImageAtRotated is centered → store center = divX - iconHalf
        // P1 (player, negative scale): anchor is LEFT EDGE of flipped image → store divX so center lands at divX + iconHalf
        iconP2X = (unzoomed_divX - iconHalf) * 3.0f;
        iconP2Y = iconCenterY * 3.0f;
        iconP1X = unzoomed_divX * 3.0f;   // store visual center of P1 (= divX)
        iconP1Y = iconCenterY * 3.0f;
    }

    // Update rating popups physics
    for (int r = 0; r < MAX_RATING_POPUPS; r++) {
        RatingPopup& rp = ratingPopups[r];
        if (!rp.active) continue;
        rp.velY += rp.accelY * dt;
        rp.y    += rp.velY * dt;
        if (rp.velY > 0) {
            rp.alpha -= dt * 3.5f;
            if (rp.alpha <= 0.0f) rp.active = false;
        }
    }

    // Update combo digit physics
    for (int d = 0; d < MAX_COMBO_DIGITS; d++) {
        ComboDigit& cd = comboDigits[d];
        if (!cd.active) continue;
        cd.velY += cd.accelY * dt;
        cd.y    += cd.velY * dt;
        cd.x    += cd.velX * dt;
        if (cd.velY > 0) {
            cd.alpha -= dt * 3.5f;
            if (cd.alpha <= 0.0f) cd.active = false;
        }
    }

    float camSpeedMult = 1.0f;
    if (currentStage) camSpeedMult = currentStage->cameraSpeed;

    float camLerp = dt * 2.4f * camSpeedMult;
    if (camLerp > 1.0f) camLerp = 1.0f;
    camX = lerp(camX, camFollowX, camLerp);
    camY = lerp(camY, camFollowY, camLerp);
}

void PlayState::updateNotesLogic(float dt) {
    p3DS = SongParser::songSpeed * 0.15f;
    if (ClientPrefs::middleScroll) {
        playerX = 200.0f - (spacing * 2.0f);
    } else {
        playerX = ScreenWidthTop - (spacing * 4.0f) - 16.0f;
    }

    if (!endedSong && AudioEngine::isFinished()) {
        endedSong = true;
        endSong();
        return;
    }


    while (nextNoteIndex < songNotes.size()) {
        Note& n = songNotes[nextNoteIndex];
        float noteEnd = n.strumTime + n.sustainLength;
        if (Conductor::songPosition > noteEnd + std::max(1000.0f, (ScreenHeight/p3DS))) {
            nextNoteIndex++;
        } else break;
    }

    for (int i = 0; i < 4; i++) {
        if (receptorTimer[4+i] > 0) receptorTimer[4+i] -= dt;
        if (receptorTimer[i] > 0) receptorTimer[i] -= dt;

        // Opponent receptor (lane i)
        int oppTargetSlot = 1; // Static
        if (receptorTimer[i] > 0.0f) {
            oppTargetSlot = 0; // Confirm
        }
        if (oppTargetSlot != receptorActiveSlot[i]) {
            receptorActiveSlot[i] = oppTargetSlot;
            receptorAnimTime[i] = 0.0f;
        } else {
            receptorAnimTime[i] += dt;
        }

        // Player receptor (lane 4 + i)
        int playerTargetSlot = 1; // Static
        bool isBotHolding = ClientPrefs::botPlay && (receptorTimer[4 + i] > 0.0f);
        if (keyHeld[i] || isBotHolding) {
            playerTargetSlot = (keyHitRecently[i] || isBotHolding) ? 0 : 3; // Confirm or Pressed
        }
        if (playerTargetSlot != receptorActiveSlot[4 + i]) {
            receptorActiveSlot[4 + i] = playerTargetSlot;
            receptorAnimTime[4 + i] = 0.0f;
        } else {
            receptorAnimTime[4 + i] += dt;
        }
    }

    size_t logicLimit = nextNoteIndex + 80;
    if (logicLimit > songNotes.size()) logicLimit = songNotes.size();

    for (size_t i = nextNoteIndex; i < logicLimit; i++) {
        Note& n = songNotes[i];

        // Skip fully processed notes
        if (n.hit && !n.sustainActive) continue;

        float diff = n.strumTime - Conductor::songPosition;

        // Optimization: don't process logic for notes too far in the future
        float spawnTime = std::min(5000.0f, std::max(2000.0f, (ScreenHeight / p3DS) + 100.0f));
        if (diff > spawnTime) break;

        // --- OPPONENT HIT LOGIC ---
        if (!n.hit && !n.isPlayer && diff <= 0) {
            n.hit = true;
            n.wasGoodHit = true;
            if (n.sustainLength > 0.0f) n.sustainActive = true;

            receptorTimer[n.noteData] = 0.12f;

            if (!n.noAnimation) {
                Character* singer = n.isPlayer ? bf : dad;
                if (n.gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                    singer = gf;

                bool isAlt = (n.noteType == "Alt Animation") || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].altAnim);
                moveChar(n.noteData, singer, isAlt);
            }
            AudioEngine::setVocalsVolume(1.0f);

            LuaManager::get().callFunction("opponentNoteHit", {std::to_string(i), std::to_string(n.noteData), n.noteType, n.sustainLength > 0.0f ? "true" : "false"});
        }

        // --- BOT PLAY AUTO-HIT LOGIC ---
        if (!n.hit && n.isPlayer && diff <= 0 && ClientPrefs::botPlay && !n.hitCausesMiss && !n.ignoreNote) {
            n.hit = true;
            n.wasGoodHit = true;
            if (n.sustainLength > 0.0f) n.sustainActive = true;

            receptorTimer[4 + n.noteData] = 0.10f;

            if (!n.noAnimation) {
                Character* singer = bf;
                if (n.gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                    singer = gf;

                bool isAlt = (n.noteType == "Alt Animation") || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].altAnim);
                moveChar(n.noteData, singer, isAlt);
            }
            AudioEngine::setVocalsVolume(1.0f);

            keyHitRecently[n.noteData] = true;

            health += n.hitHealth; if (health > 2.0f) health = 2.0f;

            size_t id = &n - &songNotes[0];
            LuaManager::get().callFunction("goodNoteHit", {std::to_string(id), std::to_string(n.noteData), n.noteType, n.sustainLength > 0.0f ? "true" : "false"});
        }

        // --- PLAYER MISS LOGIC (Head missed) ---
        if (!n.hit && n.isPlayer && diff < -166.0f) {
            if (!n.ignoreNote) {
                misses++; combo = 0; health -= n.missHealth; if (health < 0.0f) health = 0.0f;
                AudioEngine::setVocalsVolume(0.0f);
                AudioEngine::playMissSound();
                vocalMuteTimer = 0.5f;
                totalNotesHit++; accuracy = (totalNoteScore / totalNotesHit) * 100.0f;

                LuaManager::get().callFunction("noteMiss", {std::to_string(i), std::to_string(n.noteData), n.noteType, n.sustainLength > 0.0f ? "true" : "false"});

                if (!n.noAnimation) {
                    Character* misser = n.isPlayer ? bf : dad;
                    if (n.gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                        misser = gf;

                    if (misser) {
                        static const std::string dirs[] = {"LEFT", "DOWN", "UP", "RIGHT"};
                        misser->playAnim("sing" + dirs[n.noteData] + "miss", true);
                        misser->holdTimer = 0.0f;
                    }
                }
            }
            n.hit = true; n.ignoreNote = true;
        }

        // --- SUSTAIN LOGIC (Both Player and Opponent) ---
        if (n.wasGoodHit && n.sustainLength > 0.0f && n.sustainActive) {
            float endDiff = (n.strumTime + n.sustainLength) - Conductor::songPosition;
            if (endDiff > 0) {
                // Still holding
                if (n.isPlayer) {
                    if (!n.noAnimation) {
                        Character* singer = bf;
                        if (n.gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                            singer = gf;

                        if (singer) singer->holdTimer = 0;
                        if (singer && singer->curAnim.find("sing") == std::string::npos && singer->curAnim.find("miss") == std::string::npos) {
                            bool isAlt = (n.noteType == "Alt Animation") || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].altAnim);
                            moveChar(n.noteData, singer, isAlt); health += 0.005f; if (health > 2.0f) health = 2.0f;
                        }
                    }
                    if (ClientPrefs::botPlay) {
                        receptorTimer[4 + n.noteData] = 0.12f;
                    }
                } else {
                    if (!n.noAnimation) {
                        Character* singer = dad;
                        if (n.gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                            singer = gf;

                        if (singer) singer->holdTimer = 0;
                        if (singer && singer->curAnim.find("sing") == std::string::npos && singer->curAnim.find("miss") == std::string::npos) {
                            bool isAlt = (n.noteType == "Alt Animation") || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].altAnim);
                            moveChar(n.noteData, singer, isAlt);
                        }
                    }
                    receptorTimer[n.noteData] = 0.12f;
                }
            } else {
                // Sustain finished
                n.sustainActive = false;
            }

            // Sync: Reset holdTimer while hitting a sustain to avoid idle mid-sing
            if (n.isPlayer && bf) bf->holdTimer = 0;
            else if (n.sustainActive && dad) dad->holdTimer = 0;
        }
    }
}

#include <jansson.h>
#include <malloc.h>

void PlayState::update(float dt) {
    if (gameOver) {
        { static char _dtBuf[32]; snprintf(_dtBuf, sizeof(_dtBuf), "%.6f", dt); LuaManager::get().callFunction("onUpdate", {_dtBuf}); LuaManager::get().callFunction("onUpdatePost", {_dtBuf}); }

        gameOverTimer += dt;

        if (deadBF) {
            deadBF->update(dt);
        }

        // Camera follow (instant follow start, then smooth lerp)
        if (gameOverTimer >= 0.5f) {
            deathCamFollowStarted = true;
        }

        if (deathCamFollowStarted) {
            float camLerp = 1.0f - expf(-dt * 0.6f);
            camX = camX + (deathCamFollowX - camX) * camLerp;
            camY = camY + (deathCamFollowY - camY) * camLerp;
            // Original FNF does not lerp camera zoom in Game Over, it stays at the stage's default
        }

        // Update conductor song position based on MusicPlayer time to run steps/beats/Lua updates
        if (MusicPlayer::isPlaying()) {
            Conductor::songPosition = MusicPlayer::getPosition();
            Conductor::update(Conductor::songPosition);
        }

        // Loop music after first death animation finishes
        if (deadBF && (deadBF->animFinished || deadBF->curAnim != "firstDeath")) {
            if (!deathLoopPlaying && !deathConfirmActive && !deathStateSwitched) {
                deathLoopPlaying = true;
                std::string oggPath = Paths::audio("shared/sounds", "gameOver.ogg");
                bool ok = false;
                if (Paths::fileExists(oggPath)) {
                    ok = MusicPlayer::play(oggPath.c_str(), 1.0f);
                }
                if (!ok) {
                    MusicPlayer::playMenuMusic();
                }
                if (deadBF->hasAnimation("deathLoop")) {
                    deadBF->playAnim("deathLoop");
                }
            }
        }

        // Handle inputs
        u32 kDown = hidKeysDown();
        if (kDown & (KEY_A | KEY_START)) {
            if (!deathConfirmActive && !deathStateSwitched) {
                deathConfirmActive = true;
                deathConfirmTimer = 0.0f;
                MusicPlayer::stop();

                std::string confirmSfx = Paths::audio("shared/sounds", "gameOverEnd.ogg");
                if (Paths::fileExists(confirmSfx)) {
                    AudioEngine::playSound(confirmSfx, 1.0f);
                } else {
                    AudioEngine::playSound("romfs:/preload/sounds/confirmMenu.ogg", 1.0f);
                }

                if (deadBF && deadBF->hasAnimation("deathConfirm")) {
                    deadBF->playAnim("deathConfirm", true);
                }

                LuaManager::get().callFunction("onGameOverConfirm", {"true"});
            }
        } else if (kDown & (KEY_B | KEY_SELECT)) {
            if (!deathConfirmActive && !deathStateSwitched) {
                deathStateSwitched = true;
                MusicPlayer::stop();

                PlayState::blueBalls = 0;
                if (isStoryMode) {
                    MusicBeatState::switchState(new StoryMenuState());
                } else {
                    MusicBeatState::switchState(new MainMenuState(true));
                }
                MusicPlayer::playMenuMusic();
                return;
            }
        }

        // Re-attempt restart timer and fade
        if (deathConfirmActive) {
            deathConfirmTimer += dt;
            if (deathConfirmTimer >= 2.5f && !deathStateSwitched) {
                deathStateSwitched = true;
                if (isStoryMode) {
                    MusicBeatState::switchState(new PlayState(weekData, curSongIdx, currentDifficulty));
                } else {
                    MusicBeatState::switchState(new PlayState(curSong, currentDifficulty, modDirectory));
                }
                return;
            }
        }
        return;
    }

    ShaderManager::get().update(dt);
    if (inGameVideo) {
        inGameVideo->update(dt);
        if (inGameVideo->finished) {
            stopVideo();
            LuaManager::get().callFunction("onVideoEnded");
        }
    }


    // Process deferred character cleanup — safe here because C3D_FrameBegin already
    // synced the GPU for the previous frame before update() is called.
    if (deferredClearUnused) {
        deferredClearUnused = false;
        std::vector<std::string> activeNames;
        std::vector<Character*> activePointers;
        if (bf)  { activePointers.push_back(bf);  if (!bf->curCharacterName.empty())  activeNames.push_back(bf->curCharacterName); }
        if (dad) { activePointers.push_back(dad); if (!dad->curCharacterName.empty()) activeNames.push_back(dad->curCharacterName); }
        if (gf)  { activePointers.push_back(gf);  if (!gf->curCharacterName.empty())  activeNames.push_back(gf->curCharacterName); }

        // Keep any pending swap targets alive too
        for (const auto& swap : pendingSwaps) {
            if (!swap.charName.empty()) activeNames.push_back(swap.charName);
        }

        int keptFutureCount = 0;
        std::vector<std::string> keptFutureNames;
        int preloadSec = ClientPrefs::charPreloadTime >= 15 ? ClientPrefs::charPreloadTime : 15;
        float keepTimeLimit = Conductor::songPosition + (float)(preloadSec * 1000);
        for (size_t i = nextEventIndex; i < songData.events.size(); i++) {
            const auto& ev = songData.events[i];
            if (ev.strumTime > keepTimeLimit || keptFutureCount >= 3) break;
            if (ev.name == "Change Character") {
                if (std::find(keptFutureNames.begin(), keptFutureNames.end(), ev.value2) == keptFutureNames.end()) {
                    keptFutureNames.push_back(ev.value2);
                    keptFutureCount++;
                }
                activeNames.push_back(ev.value2);
            }
        }
        AsyncAssetManager::get().clearUnused(activeNames, activePointers);
    }

    AsyncAssetManager::get().update();

    if (!pendingSwaps.empty()) {
        for (auto it = pendingSwaps.begin(); it != pendingSwaps.end(); ) {
            Character* newChar = AsyncAssetManager::get().getCharacter(it->charName);
            if (newChar) {
                applyCharacterSwap(it->charType, it->charName, newChar);
                if (!it->pendingAnim.empty()) {
                    newChar->playAnim(it->pendingAnim, it->pendingAnimForce);
                    if (it->pendingAnim.rfind("sing", 0) == 0) {
                        newChar->holdTimer = 0.0f;
                    } else if (it->pendingAnim != "idle" && it->pendingAnim != "danceLeft" &&
                               it->pendingAnim != "danceRight" && it->pendingAnim != "dance") {
                        newChar->specialAnim = true;
                    }
                }
                it = pendingSwaps.erase(it);
            } else {
                ++it;
            }
        }
    }

    // Lookahead for Change Character events (limit to preload window and max 3 upcoming characters to protect Linear RAM)
    int preloadSecAhead = ClientPrefs::charPreloadTime >= 15 ? ClientPrefs::charPreloadTime : 15;
    float lookaheadTime = Conductor::songPosition + (float)(preloadSecAhead * 1000);
    int requestedCount = 0;
    std::vector<std::string> requestedNames;
    for (size_t i = nextEventIndex; i < songData.events.size(); i++) {
        const auto& ev = songData.events[i];
        if (ev.strumTime > lookaheadTime || requestedCount >= 3) break;
        if (ev.name == "Change Character") {
            if (std::find(requestedNames.begin(), requestedNames.end(), ev.value2) == requestedNames.end()) {
                requestedNames.push_back(ev.value2);
                requestedCount++;
            }
            AsyncAssetManager::get().requestCharacter(ev.value2);
            Character* cachedChar = AsyncAssetManager::get().getCharacter(ev.value2);
            if (cachedChar) {
                AsyncAssetManager::get().requestHealthIcon(cachedChar->healthIcon);
                if (AsyncAssetManager::get().isHealthIconReady(cachedChar->healthIcon) && healthIconCache.find(cachedChar->healthIcon) == healthIconCache.end()) {
                    HealthIconData dummyIcon;
                    loadHealthIcon(dummyIcon, cachedChar->healthIcon);
                }
            }
        }
    }


    while (nextEventIndex < songData.events.size() && songData.events[nextEventIndex].strumTime <= Conductor::songPosition) {
        triggerEvent(songData.events[nextEventIndex]);
        nextEventIndex++;
    }

    if (dt > 0.05f) dt = 0.05f; // Cap at ~20 FPS to prevent huge lag spikes from skipping the countdown

    u32 kDown = hidKeysDown();
    if (kDown & KEY_START) {
        paused = !paused;
        if (paused) {
            if (pauseSubState) {
                delete pauseSubState;
                pauseSubState = nullptr;
            }
            pauseSubState = new PauseSubState();
            AudioEngine::pause();
            if (inGameVideo) inGameVideo->isPaused = true;
            return;
        } else {
            if (pauseSubState) {
                delete pauseSubState;
                pauseSubState = nullptr;
            }
            AudioEngine::resume();
            Conductor::resetSync();
            if (inGameVideo) inGameVideo->isPaused = false;
        }
    }

    if (paused) {
        if (pauseSubState) {
            pauseSubState->update(dt);
        }
        return;
    } else if (pauseSubState) {
        delete pauseSubState;
        pauseSubState = nullptr;
    }

    { static char _dtBuf[32]; snprintf(_dtBuf, sizeof(_dtBuf), "%.6f", dt); LuaManager::get().callFunction("onUpdate", {_dtBuf}); LuaManager::get().callFunction("onUpdatePost", {_dtBuf}); }



    if (health <= 0.0f && !gameOver) {
        gameOver = true;
        gameOverTimer = 0.0f;
        blueBalls++;
        deathSoundPlayed = false;
        deathLoopPlaying = false;
        deathConfirmActive = false;
        deathStateSwitched = false;
        deathConfirmTimer = 0.0f;
        deathCamFollowStarted = false;

        LuaManager::get().callFunction("onGameOverStart");
        LuaManager::get().callFunction("onGameOver", {});

        AudioEngine::pause();

        // Calculate camera targets after creating deadBF to match FNF getGraphicMidpoint()
        // Store positions of Boyfriend for spawning deadBF
        float deadBfX = bf ? bf->x : 0.0f;
        float deadBfY = bf ? bf->y : 0.0f;
        std::string livingBfName = bf ? bf->curCharacterName : "bf";

        // Null out living characters so PlayState doesn't reference them, and let AsyncAssetManager delete them safely
        bf = nullptr;
        dad = nullptr;
        gf = nullptr;
        if (currentStage) { delete currentStage; currentStage = nullptr; }

        for (auto& pair : healthIconCache) {
            HealthIconData& ic = pair.second;
            if (ic.sheet) {
                C2D_SpriteSheetFree(ic.sheet);
                ic.sheet = nullptr;
            } else if (ic.loaded && ic.vramData) {
                ic.tex.data = nullptr;
                C3D_TexDelete(&ic.tex);
                if (addrIsVRAM(ic.vramData)) vramFree(ic.vramData);
                else linearFree(ic.vramData);
                ic.vramData = nullptr;
            }
        }
        healthIconCache.clear();
        iconBf = HealthIconData();
        iconDad = HealthIconData();

        AsyncAssetManager::get().suspend();
        AsyncAssetManager::get().clearAll();
        AsyncAssetManager::get().resume();

        // Now load the Game Over Boyfriend
        deadBF = new Character();
        std::string primaryDead = (isPixelStage || livingBfName.find("-pixel") != std::string::npos) ? "bf-pixel-dead" : "bf-dead";
        deadBF->loadFromPsychJson(Paths::characterJson(primaryDead));
        if (!deadBF->hasValidTexture() && primaryDead != "bf-dead") {
            deadBF->loadFromPsychJson(Paths::characterJson("bf-dead"));
        }
        if (!deadBF->hasValidTexture()) {
            deadBF->loadFromPsychJson(Paths::characterJson(livingBfName));
            if (!deadBF->hasValidTexture()) {
                deadBF->loadFromPsychJson(Paths::characterJson("bf-pixel"));
            }
        }
        deadBF->isPlayer = true;
        // Apply dead Boyfriend offsets from JSON relative to original Boyfriend position
        deadBF->x = deadBfX + deadBF->x;
        deadBF->y = deadBfY + deadBF->y;

        // Exact FNF getGraphicMidpoint approximation
        deathCamFollowX = deadBF->x + 200.0f + deadBF->camOffsetX;
        deathCamFollowY = deadBF->y + 200.0f + deadBF->camOffsetY;

        // Reset conductor position and change BPM to 100
        Conductor::songPosition = 0;
        Conductor::changeBPM(100.0f);

        std::string lossPath = Paths::audio("shared/sounds", "fnf_loss_sfx.ogg");
        if (Paths::fileExists(lossPath)) {
            AudioEngine::playSound(lossPath, 1.0f);
        }

        if (deadBF->hasAnimation("firstDeath")) {
            deadBF->playAnim("firstDeath", true);
        } else {
            if (deadBF->hasAnimation("singUP")) {
                deadBF->playAnim("singUP", true);
            }
        }
        return;
    }

    if (vocalMuteTimer > 0) {
        vocalMuteTimer -= dt;
        if (vocalMuteTimer <= 0) {
            vocalMuteTimer = 0;
            AudioEngine::setVocalsVolume(1.0f);
        }
    }
    handleInput(dt);

    if (startTimerActive) {
        Conductor::songPosition += dt * 1000.0f;

        float crochet = Conductor::crochet;

        // Use a while loop to ensure we don't miss ticks if framerate drops
        while (countdownTick < 5 && Conductor::songPosition >= -(crochet * (4 - countdownTick))) {
            tickCountdown();
        }

        Conductor::update(Conductor::songPosition);

        if (Conductor::songPosition >= 0) {
            startTimerActive = false;
            AudioEngine::start();
            Conductor::songPosition = 0.0;
            Conductor::update(0.0);
            Conductor::resetSync();
            LuaManager::get().callFunction("onSongStart");
        }
    } else {
        Conductor::advanceTime(dt, AudioEngine::getHardwarePosition());
    }

    if (countdownActive) {
        countdownTimer += dt;
        float progress = countdownTimer / (Conductor::crochet / 1000.0f);
        if (progress > 1.0f) {
            progress = 1.0f;
            countdownActive = false;
            if (countdownTick >= 4 && countdownSheet) {
                countdownSheet = nullptr;
                countdownSubtexs.clear();
                AudioEngine::freeCountdownSounds();
            }
        }

        float eased = Ease::get("cubeinout", progress);
        countdownAlpha = 1.0f - eased;
        countdownYOffset = eased * 40.0f; // Tween Y down by 40 pixels total
    }

    if (countdownSheet && !countdownActive && Conductor::songPosition > 1000.0f) {
        countdownSheet = nullptr;
        countdownSubtexs.clear();
        AudioEngine::freeCountdownSounds();
    }

    while (nextEventIndex < songData.events.size() && Conductor::songPosition >= songData.events[nextEventIndex].strumTime) {
        triggerEvent(songData.events[nextEventIndex]);
        nextEventIndex++;
    }

    int curStep = (int)std::floor(Conductor::getStep());
    if (curStep > lastStep) {
        lastStep = curStep;
        stepHit(curStep);
    }

    int curBeat = Conductor::getBeat();
    if (curBeat > lastBeat) {
        lastBeat = curBeat;
        beatHit(curBeat);
    }

    updateCamera(dt);
    updateNotesLogic(dt);

    fpsUpdateTimer += dt;
    if (fpsUpdateTimer >= 0.2f) {
        curFPS = 1.0f / dt;
        fpsUpdateTimer = 0;
    }

    if (camShakeTimer > 0) {
        camShakeTimer -= dt;
        csX = (float)((rand() % 100) - 50) * 8.0f * camShakeIntensity;
        csY = (float)((rand() % 100) - 50) * 4.8f * camShakeIntensity;
    } else { csX = 0; csY = 0; }

    if (hudShakeTimer > 0) {
        hudShakeTimer -= dt;
        hsX = (float)((rand() % 100) - 50) * 8.0f * hudShakeIntensity;
        hsY = (float)((rand() % 100) - 50) * 4.8f * hudShakeIntensity;
    } else { hsX = 0; hsY = 0; }

    if (otherShakeTimer > 0) {
        otherShakeTimer -= dt;
        osX = (float)((rand() % 100) - 50) * 8.0f * otherShakeIntensity;
        osY = (float)((rand() % 100) - 50) * 4.8f * otherShakeIntensity;
    } else { osX = 0; osY = 0; }




    float bumpLerp = std::min(1.0f, dt * 8.0f);
    float scoreLerp = std::min(1.0f, dt * 10.0f);

    // Zoom decay
    if (camZooming) {
        float decayFactor = expf(-dt * 3.125f * camZoomingDecay);
        camZoom = targetZoom + decayFactor * (camZoom - targetZoom);
        hudZoom = 1.0f + decayFactor * (hudZoom - 1.0f);
    } else {
        float zoomLerp = std::min(1.0f, dt * 3.125f);
        camZoom = lerp(camZoom, targetZoom, zoomLerp);
        hudZoom = lerp(hudZoom, 1.0f, zoomLerp);
    }
    iconBump = lerp(iconBump, 1.0f, bumpLerp);
    scoreZoom = lerp(scoreZoom, 1.0f, scoreLerp);

    if (currentStage) currentStage->update(dt);
    if (bf) bf->update(dt);
    if (dad) dad->update(dt);
    if (gf) gf->update(dt);

    for (auto& ls : luaSprites) {
        if (ls.animated) ls.update(dt);
    }

    // Update debug logs
    for (int i = debugLogs.size() - 1; i >= 0; i--) {
        debugLogs[i].timer -= dt;
        if (debugLogs[i].timer <= 0) {
            debugLogs.erase(debugLogs.begin() + i);
        }
    }

    std::vector<std::string> completedTweens;
    for (auto it = activeTweens.begin(); it != activeTweens.end();) {
        it->timer += dt;
        float progress = std::min(1.0f, it->timer / it->duration);
        float eased = Ease::get(it->ease, progress);
        float currentVal = it->startValue + (it->endValue - it->startValue) * eased;

        StageSprite* tweenSprite = nullptr;
        auto spriteIt = luaSpriteIndices.find(it->targetTag);
        if (spriteIt != luaSpriteIndices.end()) {
            tweenSprite = &luaSprites[spriteIt->second];
        } else if (currentStage) {
            for (auto& st : currentStage->sprites) {
                if (st.name == it->targetTag) { tweenSprite = &st; break; }
            }
        }
        if (tweenSprite) {
            auto& s = *tweenSprite;
            if (it->prop == "x") s.x = currentVal;
            else if (it->prop == "y") s.y = currentVal;
            else if (it->prop == "alpha") s.alpha = currentVal;
            else if (it->prop == "scale") { s.scale = currentVal; s.scaleX = currentVal; s.scaleY = currentVal; }
            else if (it->prop == "scale.x") s.scaleX = currentVal;
            else if (it->prop == "scale.y") s.scaleY = currentVal;
            else if (it->prop == "angle") s.angle = currentVal;
        }
        else if (luaTextIndices.find(it->targetTag) != luaTextIndices.end()) {
            auto& txt = luaTexts[luaTextIndices[it->targetTag]];
            if (it->prop == "x") txt.x = currentVal;
            else if (it->prop == "y") txt.y = currentVal;
            else if (it->prop == "alpha") txt.alpha = currentVal;
        }
        else if (it->targetTag == "boyfriend" && bf) {
            if (it->prop == "x") bf->x = currentVal;
            else if (it->prop == "y") bf->y = currentVal;
            else if (it->prop == "alpha") bf->alpha = currentVal;
            else if (it->prop == "scale" || it->prop == "scale.x" || it->prop == "scale.y") bf->charScale = currentVal;
            else if (it->prop == "angle") bf->angle = currentVal;
        }
        else if (it->targetTag == "dad" && dad) {
            if (it->prop == "x") dad->x = currentVal;
            else if (it->prop == "y") dad->y = currentVal;
            else if (it->prop == "alpha") dad->alpha = currentVal;
            else if (it->prop == "scale" || it->prop == "scale.x" || it->prop == "scale.y") dad->charScale = currentVal;
            else if (it->prop == "angle") dad->angle = currentVal;
        }
        else if (it->targetTag == "gf" && gf) {
            if (it->prop == "x") gf->x = currentVal;
            else if (it->prop == "y") gf->y = currentVal;
            else if (it->prop == "alpha") gf->alpha = currentVal;
            else if (it->prop == "scale" || it->prop == "scale.x" || it->prop == "scale.y") gf->charScale = currentVal;
            else if (it->prop == "angle") gf->angle = currentVal;
        }
        // Targets: camHUD / camGame / camOther
        else if (it->targetTag == "camHUD" || it->targetTag == "hud") {
            if (it->prop == "zoom") hudZoom = currentVal;
            else if (it->prop == "angle") hudAngle = currentVal;
            else if (it->prop == "alpha") hudAlpha = currentVal;
            else if (it->prop == "x") hudX_offset = currentVal;
            else if (it->prop == "y") hudY_offset = currentVal;
            else if (it->prop == "scaleX") hudScaleX = currentVal;
            else if (it->prop == "scaleY") hudScaleY = currentVal;
            else if (it->prop == "visible") hudVisible = (currentVal > 0.5f);
        }
        else if (it->targetTag == "camGame" || it->targetTag == "game") {
            if (it->prop == "zoom") camZoom = currentVal;
            else if (it->prop == "angle") camAngle = currentVal;
            else if (it->prop == "alpha") camAlpha = currentVal;
            else if (it->prop == "x") camX_offset = currentVal;
            else if (it->prop == "y") camY_offset = currentVal;
            else if (it->prop == "scaleX") camScaleX = currentVal;
            else if (it->prop == "scaleY") camScaleY = currentVal;
            else if (it->prop == "visible") camVisible = (currentVal > 0.5f);
        }
        else if (it->targetTag == "camOther") {
            if (it->prop == "zoom") otherZoom = currentVal;
            else if (it->prop == "angle") otherAngle = currentVal;
            else if (it->prop == "alpha") otherAlpha = currentVal;
            else if (it->prop == "x") otherX_offset = currentVal;
            else if (it->prop == "y") otherY_offset = currentVal;
            else if (it->prop == "scaleX") otherScaleX = currentVal;
            else if (it->prop == "scaleY") otherScaleY = currentVal;
            else if (it->prop == "visible") otherVisible = (currentVal > 0.5f);
        }
        // Targets: healthbar
        else if (it->targetTag == "healthbar") {
            if (it->prop == "x") healthBarX = currentVal;
            else if (it->prop == "y") healthBarY = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") healthBarScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") healthBarScaleY = currentVal;
            else if (it->prop == "alpha") healthBarAlpha = currentVal;
            else if (it->prop == "angle") healthBarAngle = currentVal;
            else if (it->prop == "visible") healthBarVisible = (currentVal > 0.5f);
        }
        // Targets: healthbarBg
        else if (it->targetTag == "healthbarBg") {
            if (it->prop == "x") healthBarBGX = currentVal;
            else if (it->prop == "y") healthBarBGY = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") healthBarBGScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") healthBarBGScaleY = currentVal;
            else if (it->prop == "alpha") healthBarBGAlpha = currentVal;
            else if (it->prop == "angle") healthBarBGAngle = currentVal;
            else if (it->prop == "visible") healthBarBGVisible = (currentVal > 0.5f);
        }
        // Targets: timebar
        else if (it->targetTag == "timebar") {
            if (it->prop == "x") timeBarX_val = currentVal;
            else if (it->prop == "y") timeBarY_val = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") timeBarScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") timeBarScaleY = currentVal;
            else if (it->prop == "alpha") timeBarAlpha = currentVal;
            else if (it->prop == "angle") timeBarAngle = currentVal;
            else if (it->prop == "visible") timeBarVisible = (currentVal > 0.5f);
        }
        // Targets: timebarBg
        else if (it->targetTag == "timebarBg") {
            if (it->prop == "x") timeBarBGX = currentVal;
            else if (it->prop == "y") timeBarBGY = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") timeBarBGScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") timeBarBGScaleY = currentVal;
            else if (it->prop == "alpha") timeBarBGAlpha = currentVal;
            else if (it->prop == "angle") timeBarBGAngle = currentVal;
            else if (it->prop == "visible") timeBarBGVisible = (currentVal > 0.5f);
        }
        // Targets: iconP1
        else if (it->targetTag == "iconP1") {
            if (it->prop == "x") iconP1X = currentVal;
            else if (it->prop == "y") iconP1Y = currentVal;
            else if (it->prop == "scale" || it->prop == "scaleX" || it->prop == "scale.x") { iconP1Scale = currentVal; iconP1ScaleX = currentVal; }
            else if (it->prop == "scaleY" || it->prop == "scale.y") iconP1ScaleY = currentVal;
            else if (it->prop == "alpha") iconP1Alpha = currentVal;
            else if (it->prop == "angle") iconP1Angle = currentVal;
            else if (it->prop == "visible") iconP1Visible = (currentVal > 0.5f);
        }
        // Targets: iconP2
        else if (it->targetTag == "iconP2") {
            if (it->prop == "x") iconP2X = currentVal;
            else if (it->prop == "y") iconP2Y = currentVal;
            else if (it->prop == "scale" || it->prop == "scaleX" || it->prop == "scale.x") { iconP2Scale = currentVal; iconP2ScaleX = currentVal; }
            else if (it->prop == "scaleY" || it->prop == "scale.y") iconP2ScaleY = currentVal;
            else if (it->prop == "alpha") iconP2Alpha = currentVal;
            else if (it->prop == "angle") iconP2Angle = currentVal;
            else if (it->prop == "visible") iconP2Visible = (currentVal > 0.5f);
        }
        // Targets: scoretxt
        else if (it->targetTag == "scoretxt" || it->targetTag == "scoreTxt") {
            if (it->prop == "x") scoreTxtX = currentVal;
            else if (it->prop == "y") scoreTxtY = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") scoreTxtScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") scoreTxtScaleY = currentVal;
            else if (it->prop == "alpha") scoreTxtAlpha = currentVal;
            else if (it->prop == "angle") scoreTxtAngle = currentVal;
            else if (it->prop == "visible") scoreTxtVisible = (currentVal > 0.5f);
        }
        // Targets: timetxt
        else if (it->targetTag == "timetxt" || it->targetTag == "timeTxt") {
            if (it->prop == "x") timeTxtX = currentVal;
            else if (it->prop == "y") timeTxtY = currentVal;
            else if (it->prop == "scale.x" || it->prop == "scaleX") timeTxtScaleX = currentVal;
            else if (it->prop == "scale.y" || it->prop == "scaleY") timeTxtScaleY = currentVal;
            else if (it->prop == "alpha") timeTxtAlpha = currentVal;
            else if (it->prop == "angle") timeTxtAngle = currentVal;
            else if (it->prop == "visible") timeTxtVisible = (currentVal > 0.5f);
        }
        // Targets: countdown
        else if (it->targetTag == "countdown") {
            if (it->prop == "x") countdownX = currentVal;
            else if (it->prop == "y") countdownY = currentVal;
            else if (it->prop == "scale" || it->prop == "scaleX" || it->prop == "scale.x") { countdownScale = currentVal; countdownScaleX = currentVal; }
            else if (it->prop == "scaleY" || it->prop == "scale.y") countdownScaleY = currentVal;
            else if (it->prop == "alpha") countdownAlpha = currentVal;
            else if (it->prop == "angle") countdownAngle = currentVal;
            else if (it->prop == "visible") countdownVisible = (currentVal > 0.5f);
        }
        // Targets: noteStrum
        else if (it->targetTag.find("noteStrum_") == 0) {
            int noteID = std::stoi(it->targetTag.substr(10));
            if (noteID >= 0 && noteID < 8) {
                int lane = noteID % 4;
                bool isPlayer = (noteID >= 4);
                if (it->prop == "noteX" || it->prop == "x") {
                    if (isPlayer) customPlayerStrumX[lane] = currentVal;
                    else customOpponentStrumX[lane] = currentVal;
                } else if (it->prop == "noteY" || it->prop == "y") {
                    if (isPlayer) customPlayerStrumY[lane] = currentVal;
                    else customOpponentStrumY[lane] = currentVal;
                } else if (it->prop == "noteAngle" || it->prop == "angle") {
                    if (isPlayer) customPlayerStrumAngle[lane] = currentVal;
                    else customOpponentStrumAngle[lane] = currentVal;
                } else if (it->prop == "noteAlpha" || it->prop == "alpha") {
                    if (isPlayer) customPlayerStrumAlpha[lane] = currentVal;
                    else customOpponentStrumAlpha[lane] = currentVal;
                } else if (it->prop == "noteDirection" || it->prop == "direction") {
                    if (isPlayer) customPlayerStrumDirection[lane] = currentVal;
                    else customOpponentStrumDirection[lane] = currentVal;
                } else if (it->prop == "scaleX" || it->prop == "scale.x") {
                    if (isPlayer) customPlayerStrumScaleX[lane] = currentVal;
                    else customOpponentStrumScaleX[lane] = currentVal;
                } else if (it->prop == "scaleY" || it->prop == "scale.y") {
                    if (isPlayer) customPlayerStrumScaleY[lane] = currentVal;
                    else customOpponentStrumScaleY[lane] = currentVal;
                } else if (it->prop == "color") {
                    if (isPlayer) customPlayerStrumColor[lane] = (u32)currentVal;
                    else customOpponentStrumColor[lane] = (u32)currentVal;
                } else if (it->prop == "visible") {
                    if (isPlayer) customPlayerStrumVisible[lane] = (currentVal > 0.5f);
                    else customOpponentStrumVisible[lane] = (currentVal > 0.5f);
                } else if (it->prop == "flipX") {
                    if (isPlayer) customPlayerStrumFlipX[lane] = (currentVal > 0.5f);
                    else customOpponentStrumFlipX[lane] = (currentVal > 0.5f);
                } else if (it->prop == "flipY") {
                    if (isPlayer) customPlayerStrumFlipY[lane] = (currentVal > 0.5f);
                    else customOpponentStrumFlipY[lane] = (currentVal > 0.5f);
                } else if (it->prop == "antialiasing") {
                    if (isPlayer) customPlayerStrumAntialiasing[lane] = (currentVal > 0.5f);
                    else customOpponentStrumAntialiasing[lane] = (currentVal > 0.5f);
                }
            }
        }

        if (progress >= 1.0f) {
            it->finished = true;
            completedTweens.push_back(it->tag);
            it = activeTweens.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto& tag : completedTweens) {
        LuaManager::get().callFunction("onTweenCompleted", {tag});
    }

    // UPDATE LUA TIMERS
    std::vector<std::string> completedTimers;
    for (auto it = activeTimers.begin(); it != activeTimers.end();) {
        it->timer += dt;
        if (it->timer >= it->duration) {
            completedTimers.push_back(it->tag);

            if (it->loops > 0) {
                it->loopsLeft--;
            }
            if (it->loops == 0 || it->loopsLeft > 0) {
                it->timer = 0.0f;
                ++it;
            } else {
                it = activeTimers.erase(it);
            }
        } else {
            ++it;
        }
    }

    for (const auto& tag : completedTimers) {
        LuaManager::get().callFunction("onTimerCompleted", {tag});
    }
}

void PlayState::handleInput(float dt) {
    u32 kDown = hidKeysDown();
    u32 kHeld = hidKeysHeld();
    u32 mapDown[4];
    for (int i = 0; i < 4; i++)
        mapDown[i] = ClientPrefs::noteKeys[i][0] | ClientPrefs::noteKeys[i][1];

    bool touchPressed[4] = {false, false, false, false};
    bool touchHeld[4] = {false, false, false, false};
    static int lastTouchLane = -1;
    if (ClientPrefs::hitboxEnabled) {
        if (kHeld & KEY_TOUCH) {
            touchPosition touch;
            hidTouchRead(&touch);
            int touchLane = touch.px / 80;
            if (touchLane >= 0 && touchLane < 4) {
                touchHeld[touchLane] = true;
                if ((kDown & KEY_TOUCH) || touchLane != lastTouchLane) {
                    touchPressed[touchLane] = true;
                }
                lastTouchLane = touchLane;
            }
        } else {
            lastTouchLane = -1;
        }
    }

    for(int i=0; i<4; i++) {
        if (ClientPrefs::botPlay) {
            keyPressed[i] = false;
            keyHeld[i] = false;
        } else {
            keyPressed[i] = ((kDown & mapDown[i]) != 0) || touchPressed[i];
            keyHeld[i] = ((kHeld & mapDown[i]) != 0) || touchHeld[i];
        }
        if (!keyHeld[i]) {
            keyHitRecently[i] = false;
        }

        // Handle Head Hits
        if (keyPressed[i]) {
            receptorTimer[4+i] = 0.10f;
            float bestDiff = 166.0f;
            Note* bestNote = nullptr;

            float pos = (AudioEngine::isLoaded && !AudioEngine::paused) ? (float)AudioEngine::getHardwarePosition() : (float)Conductor::songPosition;
            for(auto& n : songNotes) {
                if (n.strumTime < pos - 350.0f) continue;
                if (n.strumTime > pos + 350.0f) break;

                if (n.hit || !n.isPlayer || n.noteData != i) continue;
                float diff = abs(n.strumTime - pos);
                if (diff < bestDiff) { bestDiff = diff; bestNote = &n; }
            }
            if (bestNote) {
                bestNote->hit = true;
                keyHitRecently[i] = true;

                size_t id = bestNote - &songNotes[0];
                LuaManager::get().callFunction("goodNoteHit", {std::to_string(id), std::to_string(bestNote->noteData), bestNote->noteType, bestNote->sustainLength > 0.0f ? "true" : "false"});

                if (bestNote->hitCausesMiss) {
                    bestNote->wasGoodHit = false;
                    bestNote->sustainActive = false;
                    misses++;
                    combo = 0;
                    health += bestNote->hitHealth;
                    if (health < 0.0f) health = 0.0f;
                    if (health > 2.0f) health = 2.0f;
                    AudioEngine::setVocalsVolume(0.0f);
                    AudioEngine::playMissSound();
                    vocalMuteTimer = 0.5f;
                    if (bf && !bestNote->noAnimation) {
                        static const std::string dirs[] = {"LEFT", "DOWN", "UP", "RIGHT"};
                        bf->playAnim("sing" + dirs[i] + "miss", true);
                        bf->holdTimer = 0.0f;
                    }
                } else {
                    bestNote->wasGoodHit = true;
                    if (bestNote->sustainLength > 0) bestNote->sustainActive = true;

                    if (!bestNote->noAnimation) {
                        Character* singer = bestNote->isPlayer ? bf : dad;
                        if (bestNote->gfNote || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].gfSection))
                            singer = gf;

                        bool isAlt = (bestNote->noteType == "Alt Animation") || (curSection >= 0 && curSection < (int)songData.sections.size() && songData.sections[curSection].altAnim);
                        moveChar(i, singer, isAlt);
                    }

                    totalNotesHit++;
                    if (bestDiff < 45.0f) {
                        score += 350; totalNoteScore += 1.0f; ratingName = "Sick!";
                        sicks++;
                        if (ClientPrefs::scoreZoom) scoreZoom = 1.15f;
                        currentRatingStr = "sick";
                    }
                    else if (bestDiff < 90.0f) {
                        score += 200; totalNoteScore += 0.75f; ratingName = "Good";
                        goods++;
                        if (ClientPrefs::scoreZoom) scoreZoom = 1.1f;
                        currentRatingStr = "good";
                    }
                    else if (bestDiff < 135.0f) {
                        score += 100; totalNoteScore += 0.5f; ratingName = "Bad";
                        bads++;
                        currentRatingStr = "bad";
                    }
                    else {
                        score += 50; totalNoteScore += 0.25f; ratingName = "Shit";
                        shits++;
                        currentRatingStr = "shit";
                    }

                    // Spawn rating popup
                    if (!bestNote->ratingDisabled && ClientPrefs::showRatings) {
                        int ratingIdx = 0;
                        if (ClientPrefs::comboStacking) {
                            for (int r = 0; r < MAX_RATING_POPUPS; r++) {
                                if (!ratingPopups[r].active) {
                                    ratingIdx = r;
                                    break;
                                }
                            }
                        } else {
                            for (int r = 0; r < MAX_RATING_POPUPS; r++) {
                                ratingPopups[r].active = false;
                            }
                            ratingIdx = 0;
                        }

                        int thisRatingOrder = ++ratingSpawnCounter;
                        RatingPopup& rp = ratingPopups[ratingIdx];
                        rp.key        = currentRatingStr;
                        rp.active     = true;
                        rp.scale      = 0.4f * ClientPrefs::comboScale;
                        rp.velY       = -70.0f * ClientPrefs::comboScale;
                        rp.accelY     = 350.0f * ClientPrefs::comboScale;
                        rp.alpha      = 1.0f;
                        rp.x          = (ScreenWidthTop - 50.0f) + ClientPrefs::comboOffsetX;
                        rp.y          = 35.0f + ClientPrefs::comboOffsetY;
                        rp.spawnOrder = thisRatingOrder;
                    }

                    accuracy = (totalNoteScore / totalNotesHit) * 100.0f;

                    health += bestNote->hitHealth; if (health > 2.0f) health = 2.0f;

                    AudioEngine::setVocalsVolume(1.0f);
                    combo++; hits++; if (combo > maxCombo) maxCombo = combo;

                    // Spawn combo number digits
                    if (!bestNote->ratingDisabled && ClientPrefs::showComboNum && !numSubtexs.empty()) {
                        int c = combo;
                        int digits[4];
                        int numDigits = 0;
                        if (c >= 1000) digits[numDigits++] = (c / 1000) % 10;
                        digits[numDigits++] = (c / 100) % 10;
                        digits[numDigits++] = (c / 10)  % 10;
                        digits[numDigits++] = c % 10;

                        float numScale = ClientPrefs::comboNumScale;
                        float baseX = (ScreenWidthTop - 50.0f) + ClientPrefs::comboNumOffsetX;
                        float baseY = 35.0f + ClientPrefs::comboNumOffsetY;

                        float digitW = 43.0f * 0.5f * numScale;
                        auto itNum0 = numSubtexs.find("num0");
                        if (itNum0 != numSubtexs.end()) {
                            float baseWidth = itNum0->second.frameWidth > 0.0f ? itNum0->second.frameWidth : (itNum0->second.rotated ? (float)itNum0->second.sub.height : (float)itNum0->second.sub.width);
                            digitW = baseWidth * 0.5f * numScale * itNum0->second.autoScale;
                        }

                        float startX = baseX - (digitW * numDigits) / 2.0f;

                        if (!ClientPrefs::comboStacking) {
                            for (int d = 0; d < MAX_COMBO_DIGITS; d++) {
                                comboDigits[d].active = false;
                            }
                        }

                        int thisGroupOrder = ++digitSpawnCounter;
                        for (int d = 0; d < numDigits; d++) {
                            int slot = -1;
                            if (ClientPrefs::comboStacking) {
                                for (int s = 0; s < MAX_COMBO_DIGITS; s++) {
                                    if (!comboDigits[s].active) {
                                        slot = s;
                                        break;
                                    }
                                }
                                if (slot == -1) slot = d % MAX_COMBO_DIGITS;
                            } else {
                                slot = d;
                            }

                            ComboDigit& cd = comboDigits[slot];
                            cd.key        = "num" + std::to_string(digits[d]);
                            cd.x          = startX + d * digitW;
                            cd.y          = baseY;
                            cd.velY       = (-60.0f + ((float)(rand() % 21) - 10.0f)) * numScale;
                            cd.accelY     = (250.0f + (float)(rand() % 101)) * numScale;
                            cd.velX       = ((float)(rand() % 11) - 5.0f) * numScale;
                            cd.alpha      = 1.0f;
                            cd.scale      = 0.5f * numScale;
                            cd.active     = true;
                            cd.spawnOrder = thisGroupOrder;
                        }
                    }
                }
            } else if (!ClientPrefs::ghostTapping) {
                misses++;
                combo = 0;
                health -= 0.0475f;
                if (health < 0.0f) health = 0.0f;
                AudioEngine::setVocalsVolume(0.0f);
                AudioEngine::playMissSound();
                vocalMuteTimer = 0.5f;
                totalNotesHit++;
                accuracy = (totalNoteScore / totalNotesHit) * 100.0f;
                LuaManager::get().callFunction("ghostTap", {std::to_string(i)});
                if (bf) {
                    static const std::string dirs[] = {"LEFT", "DOWN", "UP", "RIGHT"};
                    bf->playAnim("sing" + dirs[i] + "miss", true);
                    bf->holdTimer = 0.0f;
                }
            }
        }

        // Handle Sustains (Drops and Misses)
        float pos = Conductor::songPosition;
        for(auto& n : songNotes) {
            if (n.strumTime < pos - 3000.0f) continue;
            if (n.strumTime > pos + 500.0f) break;

            if (!n.isPlayer || n.noteData != i || n.sustainLength <= 0.0f) continue;
            if (n.ignoreNote && !n.wasGoodHit) continue;

            float tailEnd = n.strumTime + n.sustainLength;
            bool isInsideSustain = (pos >= n.strumTime && pos <= tailEnd);

            if (isInsideSustain && n.sustainActive) {
                if (!keyHeld[i] && !ClientPrefs::botPlay) {
                    float releaseBuffer = 150.0f;
                    if (pos < (tailEnd - releaseBuffer)) {
                        n.sustainActive = false;
                        n.ignoreNote = true;
                        n.wasGoodHit = false;
                        misses++; combo = 0; health -= n.missHealth; if (health < 0.0f) health = 0.0f;
                        AudioEngine::setVocalsVolume(0.0f);
                        AudioEngine::playMissSound();
                    }
                } else {
                    if (bf) bf->holdTimer = 0;
                }
            }
        }
    }

    // playerDance logic: return boyfriend to idle if not holding any key and holdTimer exceeded
    if (bf) {
        bool anyKeyHeld = false;
        for (int lane = 0; lane < 4; lane++) {
            if (keyHeld[lane]) {
                anyKeyHeld = true;
                break;
            }
        }
        if (!anyKeyHeld || endedSong || ClientPrefs::botPlay) {
            std::string anim = bf->curAnim;
            if (anim.find("sing") != std::string::npos && anim.find("miss") == std::string::npos) {
                float singThreshold = (Conductor::stepCrochet * 0.0011f) * bf->singDuration;
                if (bf->holdTimer > singThreshold) {
                    bf->dance();
                }
            }
        }
    }
}

//giveSex()

static void C2D_DrawRectRotated(float cx, float cy, float w, float h, float angle_deg, u32 color, float depth = 0.5f) {
    if (angle_deg == 0.0f) {
        C2D_DrawRectSolid(cx - w * 0.5f, cy - h * 0.5f, depth, w, h, color);
        return;
    }
    float rad = angle_deg * DEG_TO_RAD;
    float hw = w * 0.5f;
    float hh = h * 0.5f;
    float cosA = cosf(rad);
    float sinA = sinf(rad);

    auto rotX = [&](float x, float y) { return x * cosA - y * sinA; };
    auto rotY = [&](float x, float y) { return x * sinA + y * cosA; };

    float x0 = cx + rotX(-hw, -hh); float y0 = cy + rotY(-hw, -hh);
    float x1 = cx + rotX(hw, -hh);  float y1 = cy + rotY(hw, -hh);
    float x2 = cx + rotX(hw, hh);   float y2 = cy + rotY(hw, hh);
    float x3 = cx + rotX(-hw, hh);  float y3 = cy + rotY(-hw, hh);

    C2D_DrawTriangle(x0, y0, color, x1, y1, color, x2, y2, color, depth);
    C2D_DrawTriangle(x0, y0, color, x2, y2, color, x3, y3, color, depth);
}

static std::string getRatingFC(int misses, int sicks, int goods, int bads, int shits) {
    if (misses == 0) {
        if (bads > 0 || shits > 0) return "FC";
        if (goods > 0) return "GFC";
        return "SFC";
    }
    if (misses < 10) return "SDCB";
    return "Clear";
}

static std::string getRatingName(float acc) {
    if (acc >= 100.0f) return "Perfect!!";
    if (acc >= 99.0f)  return "Sick!";
    if (acc >= 95.0f)  return "Great";
    if (acc >= 90.0f)  return "Good";
    if (acc >= 80.0f)  return "Nice";
    if (acc >= 70.0f)  return "Meh";
    if (acc >= 60.0f)  return "Bruh";
    if (acc >= 50.0f)  return "Bad";
    if (acc >= 40.0f)  return "Shit";
    return "You Suck!";
}

void PlayState::drawHUD(float shakeX, float shakeY) {
    float br = bf ? bf->healthbarR : 0.4f, bg = bf ? bf->healthbarG : 1.0f, bb = bf ? bf->healthbarB : 0.2f;

    float gridSize = 40.0f;
    float bw = (float)ScreenWidthBot, bh = (float)ScreenHeight;
    float gx = fmodf(gridOffset + shakeX, gridSize);
    float gy = fmodf(gridOffset + shakeY, gridSize);
    u32 gridCol = C2D_Color32f(br, bg, bb, 0.15f);

    float hudY = 30.0f;
    float hdScale = 0.35f * scoreZoom;

    bool anyExtended = ShaderManager::get().isCameraExtended("camGame") ||
                       ShaderManager::get().isCameraExtended("camHUD") ||
                       ShaderManager::get().isCameraExtended("camOther");
    if (showGrid && !ClientPrefs::lowQuality && !anyExtended) {
        int ix = -1;
        for (float x = -gridSize; x < bw + gridSize; x += gridSize, ++ix) {
            int iy = -1;
            for (float y = -gridSize; y < bh + gridSize; y += gridSize, ++iy) {
                if ((ix + iy) % 2 == 0) {
                    C2D_DrawRectSolid(x + gx, y + gy, 0, gridSize, gridSize, gridCol);
                }
            }
        }
    }

    bool hasAnyScoreOption = ClientPrefs::scoreTxtScore || ClientPrefs::scoreTxtMisses || 
                             ClientPrefs::scoreTxtRating || ClientPrefs::scoreTxtFC;

    if (scoreTxtVisible && hasAnyScoreOption) {
        if (scoreTextNeedsUpdate || score != cachedScore || misses != cachedMisses || (int)totalNotesHit != cachedTotalNotesHit) {
            cachedScore = score;
            cachedMisses = misses;
            cachedTotalNotesHit = (int)totalNotesHit;
            scoreTextNeedsUpdate = false;

            std::string line1 = "";
            if (ClientPrefs::scoreTxtScore) {
                line1 += "Score: " + std::to_string(score);
            }
            if (ClientPrefs::scoreTxtMisses) {
                if (!line1.empty()) line1 += " | ";
                line1 += "Misses: " + std::to_string(misses);
            }

            std::string line2 = "";
            if (totalNotesHit <= 0) {
                if (ClientPrefs::scoreTxtRating || ClientPrefs::scoreTxtFC) {
                    line2 = "Rating: ?";
                }
            } else {
                std::string rName = getRatingName(accuracy);
                std::string rFC = getRatingFC(misses, sicks, goods, bads, shits);

                if (ClientPrefs::scoreTxtRating && ClientPrefs::scoreTxtFC) {
                    char buf[128];
                    snprintf(buf, sizeof(buf), "Rating: %s (%.2f%%) - %s", rName.c_str(), accuracy, rFC.c_str());
                    line2 = buf;
                } else if (ClientPrefs::scoreTxtRating) {
                    char buf[128];
                    snprintf(buf, sizeof(buf), "Rating: %s (%.2f%%)", rName.c_str(), accuracy);
                    line2 = buf;
                } else if (ClientPrefs::scoreTxtFC) {
                    line2 = rFC;
                }
            }

            // If line 1 is empty, promote line 2 to line 1
            if (line1.empty()) {
                line1 = line2;
                line2 = "";
            }

            C2D_TextFontParse(&scoreTextObjLine1, vcrFont, vcrFontBuf, line1.c_str());
            C2D_TextOptimize(&scoreTextObjLine1);
            if (!line2.empty()) {
                C2D_TextFontParse(&scoreTextObjLine2, vcrFont, vcrFontBuf, line2.c_str());
                C2D_TextOptimize(&scoreTextObjLine2);
            } else {
                scoreTextObjLine2.width = 0;
            }
        }

        float textScaleX = hdScale * scoreTxtScaleX * hudZoom;
        float textScaleY = hdScale * scoreTxtScaleY * hudZoom;

        float w1 = 0, h1 = 0, w2 = 0, h2 = 0;
        C2D_TextGetDimensions(&scoreTextObjLine1, textScaleX, textScaleY, &w1, &h1);
        bool hasLine2 = (scoreTextObjLine2.width > 0);
        if (hasLine2) {
            C2D_TextGetDimensions(&scoreTextObjLine2, textScaleX, textScaleY, &w2, &h2);
        }

        float spacing = hasLine2 ? (2.0f * hudZoom) : 0.0f;
        float totalH = h1 + (hasLine2 ? h2 : 0.0f) + spacing;

        float centerXT = ScreenWidthTop / 2.0f;
        float centerYT = ScreenHeight / 2.0f;

        float sY = (scoreTxtY != -9999.0f) ? scoreTxtY : (hudY - (totalH / 2.0f));
        float baseCenterY = sY + totalH / 2.0f;
        float drawCenterY = centerYT + (baseCenterY - centerYT) * hudZoom + shakeY;
        float startY = drawCenterY - (totalH / 2.0f);

        // Center Line 1
        float sX1 = (scoreTxtX != -9999.0f) ? scoreTxtX : ((bw / 2.0f) - (w1 / 2.0f));
        float baseCenterX1 = sX1 + w1 / 2.0f;
        float drawCenterX1 = centerXT + (baseCenterX1 - centerXT) * hudZoom + shakeX;
        float drawX1 = drawCenterX1 - (w1 / 2.0f);
        float drawY1 = startY;

        u8 sa = (u8)(255 * scoreTxtAlpha * hudAlpha);
        u32 sCol = (scoreTxtColor & 0x00FFFFFF) | ((u32)sa << 24);

        if (w1 > 0) {
            DrawTextBorderCardinal(&scoreTextObjLine1, drawX1, drawY1, 0.84f, textScaleX, textScaleY, 1.5f, C2D_Color32(0,0,0,sa));
            C2D_DrawText(&scoreTextObjLine1, C2D_WithColor, drawX1, drawY1, 0.85f, textScaleX, textScaleY, sCol);
        }

        // Center Line 2 (if present)
        if (hasLine2 && w2 > 0) {
            float sX2 = (scoreTxtX != -9999.0f) ? scoreTxtX : ((bw / 2.0f) - (w2 / 2.0f));
            float baseCenterX2 = sX2 + w2 / 2.0f;
            float drawCenterX2 = centerXT + (baseCenterX2 - centerXT) * hudZoom + shakeX;
            float drawX2 = drawCenterX2 - (w2 / 2.0f);
            float drawY2 = startY + h1 + spacing;

            DrawTextBorderCardinal(&scoreTextObjLine2, drawX2, drawY2, 0.84f, textScaleX, textScaleY, 1.5f, C2D_Color32(0,0,0,sa));
            C2D_DrawText(&scoreTextObjLine2, C2D_WithColor, drawX2, drawY2, 0.85f, textScaleX, textScaleY, sCol);
        }
    }



    // Draw Lyrics
    if (!currentLyrics.empty() && lyricsTextObj.width > 0) {
        float textW = 0, textH = 0;
        C2D_TextGetDimensions(&lyricsTextObj, currentLyricsSize, currentLyricsSize, &textW, &textH);

        float centerX = bw / 2.0f + shakeX;
        float ly = (bh - textH) / 2.0f + shakeY;

        // Semi-transparent black background with padding
        float padX = 10.0f * currentLyricsSize;
        float padY = 5.0f * currentLyricsSize;
        // Background is still drawn using the top-left logic to match the dimensions
        C2D_DrawRectSolid(centerX - (textW / 2.0f) - padX, ly - padY, 0.98f, textW + padX*2.0f, textH + padY*2.0f, C2D_Color32(0, 0, 0, 150));

        C2D_DrawText(&lyricsTextObj, C2D_WithColor | C2D_AlignCenter, centerX, ly, 0.99f, currentLyricsSize, currentLyricsSize, currentLyricsColor);
    }

    // Draw Countdown
    if (countdownVisible && countdownActive && countdownSheet) {
        auto itCD = countdownSubtexs.find(currentCountdownFrame);
        if (itCD != countdownSubtexs.end()) {
            Tex3DS_SubTexture& sub = itCD->second;
        C2D_Image cBaseImage = C2D_SpriteSheetGetImage(countdownSheet, 0);
        C2D_Image img = { cBaseImage.tex, &sub };

        float cdScaleX = countdownScale * 1.6f * countdownScaleX;
        float cdScaleY = countdownScale * 1.6f * countdownScaleY;
        float cdX = (countdownX != -9999.0f) ? countdownX : ((bw / 2.0f) - (sub.width * cdScaleX / 2.0f));
        float cdY = (countdownY != -9999.0f) ? countdownY : ((bh / 2.0f) - (sub.height * cdScaleY / 2.0f) + countdownYOffset);

        float centerXT = ScreenWidthTop / 2.0f;
        float centerYT = ScreenHeight / 2.0f;
        float drawX = centerXT + (cdX - centerXT) * hudZoom + shakeX;
        float drawY = centerYT + (cdY - centerYT) * hudZoom + shakeY;

        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        u32 col = countdownColor;
        u8 cr = (col >> 24) & 0xFF;
        u8 cg = (col >> 16) & 0xFF;
        u8 cb = (col >> 8) & 0xFF;
        u8 ca = (u8)((col & 0xFF) * countdownAlpha * hudAlpha);
        if ((col & 0xFFFFFF00) == 0xFFFFFF00) {
            C2D_AlphaImageTint(&tint, countdownAlpha * hudAlpha);
        } else {
            C2D_PlainImageTint(&tint, C2D_Color32(cr, cg, cb, ca), 0.5f);
        }
        tintPtr = &tint;

        GPU_TEXTURE_FILTER_PARAM f = countdownAntialiasing ? GPU_LINEAR : GPU_NEAREST;
        if (img.tex) C3D_TexSetFilter(img.tex, f, f);

        float finalScaleX = cdScaleX * hudZoom * (countdownFlipX ? -1.0f : 1.0f);
        float finalScaleY = cdScaleY * hudZoom * (countdownFlipY ? -1.0f : 1.0f);

        float cx = drawX + sub.width * finalScaleX * 0.5f;
        float cy = drawY + sub.height * finalScaleY * 0.5f;
        C2D_DrawImageAtRotated(img, cx, cy, 0.95f, countdownAngle * DEG_TO_RAD, tintPtr, finalScaleX, finalScaleY);
        }
    }
}

float PlayState::getLaneX(int lane, bool isPlayer) {
    if (lane >= 0 && lane < 4) {
        if (isPlayer) {
            if (customPlayerStrumX[lane] != -9999.0f) return customPlayerStrumX[lane];
        } else {
            if (customOpponentStrumX[lane] != -9999.0f) return customOpponentStrumX[lane];
        }
    }
    if (isPlayer) {
        return playerX + (lane * spacing);
    } else {
        if (ClientPrefs::middleScroll) {
            if (lane == 0) return 16.0f;
            if (lane == 1) return 16.0f + spacing;
            if (lane == 2) return ScreenWidthTop - 16.0f - 2 * spacing;
            return ScreenWidthTop - 16.0f - spacing;
        } else {
            return 16.0f + (lane * spacing);
        }
    }
}

float PlayState::getLaneY(int lane, bool isPlayer) {
    if (lane >= 0 && lane < 4) {
        if (isPlayer) {
            if (customPlayerStrumY[lane] != -9999.0f) return customPlayerStrumY[lane];
        } else {
            if (customOpponentStrumY[lane] != -9999.0f) return customOpponentStrumY[lane];
        }
    }
    return receptorY;
}

float PlayState::getLaneAngle(int lane, bool isPlayer) {
    if (lane >= 0 && lane < 4) {
        if (isPlayer) return customPlayerStrumAngle[lane];
        else return customOpponentStrumAngle[lane];
    }
    return 0.0f;
}

float PlayState::getLaneAlpha(int lane, bool isPlayer) {
    if (lane >= 0 && lane < 4) {
        if (isPlayer) {
            if (customPlayerStrumAlpha[lane] >= 0.0f) return customPlayerStrumAlpha[lane] * hudAlpha;
        } else {
            if (customOpponentStrumAlpha[lane] >= 0.0f) return customOpponentStrumAlpha[lane] * hudAlpha;
        }
    }
    float baseAlpha = isPlayer ? 1.0f : (ClientPrefs::middleScroll ? 0.35f : 1.0f);
    return baseAlpha * hudAlpha;
}

float PlayState::getLaneDirection(int lane, bool isPlayer) {
    if (lane >= 0 && lane < 4) {
        if (isPlayer) return customPlayerStrumDirection[lane];
        else return customOpponentStrumDirection[lane];
    }
    return 90.0f;
}

void PlayState::drawNotes(float shakeX, float shakeY) {
    float centerXT = ScreenWidthTop / 2.0f;
    float centerYT = ScreenHeight / 2.0f;
    if (timeTxtVisible || timeBarVisible) {
        float timeBarW = 150.0f * timeBarScaleX;
        float timeBarH = 5.0f * timeBarScaleY;
        float tbX = (timeBarX_val != -9999.0f) ? timeBarX_val : ((ScreenWidthTop - 150.0f) / 2.0f);
        float tbY = (timeBarY_val != -9999.0f) ? timeBarY_val : (ClientPrefs::downscroll ? ScreenHeight - 15.0f : 10.0f);
        float progress = (songLength > 0) ? (float)(Conductor::songPosition / songLength) : 0;
        if (progress > 1.0f) progress = 1.0f;
        if (progress < 0.0f) progress = 0.0f;

        float tbBGX = (timeBarBGX != -9999.0f) ? timeBarBGX : tbX;
        float tbBGY = (timeBarBGY != -9999.0f) ? timeBarBGY : tbY;
        float timeBarBGW = 150.0f * timeBarBGScaleX;
        float timeBarBGH = 5.0f * timeBarBGScaleY;

        float offset3D_timeBar = get3DOffset(timeBar3DDepth + camHUD3DDepth);
        float offset3D_timeBarBG = get3DOffset(timeBarBG3DDepth + camHUD3DDepth);

        tbX = centerXT + (tbX - centerXT) * hudZoom + shakeX + offset3D_timeBar;
        tbY = centerYT + (tbY - centerYT) * hudZoom + shakeY;
        timeBarW *= hudZoom;
        timeBarH *= hudZoom;

        tbBGX = centerXT + (tbBGX - centerXT) * hudZoom + shakeX + offset3D_timeBarBG;
        tbBGY = centerYT + (tbBGY - centerYT) * hudZoom + shakeY;
        timeBarBGW *= hudZoom;
        timeBarBGH *= hudZoom;

        if (ClientPrefs::timeBarType != 3) {
            if (timeBarVisible) {
                u8 bg_a = (u8)(255 * timeBarBGAlpha * hudAlpha);
                float bg_cx = tbBGX + timeBarBGW * 0.5f;
                float bg_cy = tbBGY + timeBarBGH * 0.5f;
                float bg_w = timeBarBGW + 4.0f * hudZoom * timeBarBGScaleX;
                float bg_h = timeBarBGH + 4.0f * hudZoom * timeBarBGScaleY;
                if (timeBarBGVisible) {
                    C2D_DrawRectRotated(bg_cx, bg_cy, bg_w, bg_h, timeBarBGAngle, C2D_Color32(0, 0, 0, bg_a), 0.91f);
                }

                u8 bar_a = (u8)(255 * timeBarAlpha * hudAlpha);
                u32 barCol = (timeBarColor & 0x00FFFFFF) | ((u32)bar_a << 24);
                float bar_cx = tbX + timeBarW * 0.5f;
                float bar_cy = tbY + timeBarH * 0.5f;
                float rad = timeBarAngle * DEG_TO_RAD;
                float dx = -timeBarW * 0.5f * (1.0f - progress);
                float rx = dx * cosf(rad);
                float ry = dx * sinf(rad);
                C2D_DrawRectRotated(bar_cx + rx, bar_cy + ry, timeBarW * progress, timeBarH, timeBarAngle, barCol, 0.92f);
            }

            if (timeTxtVisible) {
                int timeVal = 0;
                if (ClientPrefs::timeBarType == 1) { // Time Elapsed
                    timeVal = (Conductor::songPosition > 0) ? (int)(Conductor::songPosition / 1000) : 0;
                } else if (ClientPrefs::timeBarType == 0) { // Time Left
                    timeVal = (songLength > Conductor::songPosition) ? (int)((songLength - Conductor::songPosition) / 1000) : 0;
                }

                if (timeVal != cachedTimeLeft || ClientPrefs::timeBarType != cachedTimeBarType) {
                    cachedTimeLeft = timeVal;
                    cachedTimeBarType = ClientPrefs::timeBarType;
                    if (!timeTextBuf) {
                        timeTextBuf = C2D_TextBufNew(64);
                    }
                    C2D_TextBufClear(timeTextBuf);
                    char timeStr[64];
                    if (ClientPrefs::timeBarType == 2) { // Song Name
                        snprintf(timeStr, sizeof(timeStr), "%s", curSong.c_str());
                    } else {
                        snprintf(timeStr, sizeof(timeStr), "%d:%02d", timeVal / 60, timeVal % 60);
                    }
                    C2D_TextFontParse(&timeTextObj, vcrFont, timeTextBuf, timeStr);
                    C2D_TextOptimize(&timeTextObj);
                }

                float textScale = 0.35f * hudZoom;
                float textScaleX = textScale * timeTxtScaleX;
                float textScaleY = textScale * timeTxtScaleY;
                float tw, th;
                C2D_TextGetDimensions(&timeTextObj, textScaleX, textScaleY, &tw, &th);

                float offset3D_timeTxt = get3DOffset(timeTxt3DDepth + camHUD3DDepth);
                float dx, dy;
                if (timeTxtX != -9999.0f) {
                    dx = centerXT + (timeTxtX - centerXT) * hudZoom + shakeX + offset3D_timeTxt;
                } else {
                    dx = tbX + (timeBarW / 2.0f) - (tw / 2.0f) + offset3D_timeTxt;
                }
                if (timeTxtY != -9999.0f) {
                    dy = centerYT + (timeTxtY - centerYT) * hudZoom + shakeY;
                } else {
                    dy = tbY + (timeBarH / 2.0f) - (th / 2.0f);
                }
                u8 ta = (u8)(255 * timeTxtAlpha * hudAlpha);
                u32 tCol = (timeTxtColor & 0x00FFFFFF) | ((u32)ta << 24);

                DrawTextBorderCardinal(&timeTextObj, dx, dy, 0.93f, textScaleX, textScaleY, 1.5f, C2D_Color32(0,0,0,ta));
                C2D_DrawText(&timeTextObj, C2D_WithColor, dx, dy, 0.935f, textScaleX, textScaleY, tCol);
            }
        }
    }

    float healthBarW = 200.0f;
    float healthBarH = 5.0f;
    float healthBarX_default = (ScreenWidthTop - healthBarW) / 2.0f;
    float healthBarY_default = ClientPrefs::downscroll ? 20.0f : ScreenHeight - 20.0f;

    float hbX = (healthBarX != -9999.0f) ? healthBarX : healthBarX_default;
    float hbY = (healthBarY != -9999.0f) ? healthBarY : healthBarY_default;
    float hbW = healthBarW * healthBarScaleX;
    float hbH = healthBarH * healthBarScaleY;

    float hbBGX = (healthBarBGX != -9999.0f) ? healthBarBGX : hbX;
    float hbBGY = (healthBarBGY != -9999.0f) ? healthBarBGY : hbY;
    float hbBGW = healthBarW * healthBarBGScaleX;
    float hbBGH = healthBarH * healthBarBGScaleY;

    float offset3D_hb = get3DOffset(healthBar3DDepth + camHUD3DDepth);
    float offset3D_hbBG = get3DOffset(healthBarBG3DDepth + camHUD3DDepth);

    hbX = centerXT + (hbX - centerXT) * hudZoom + shakeX + offset3D_hb;
    hbY = centerYT + (hbY - centerYT) * hudZoom + shakeY;
    hbW *= hudZoom;
    hbH *= hudZoom;

    hbBGX = centerXT + (hbBGX - centerXT) * hudZoom + shakeX + offset3D_hbBG;
    hbBGY = centerYT + (hbBGY - centerYT) * hudZoom + shakeY;
    hbBGW *= hudZoom;
    hbBGH *= hudZoom;

    float healthPerc = health / 2.0f;

    if (ClientPrefs::healthBar) {
        float bg_cx = hbBGX + hbBGW * 0.5f;
        float bg_cy = hbBGY + hbBGH * 0.5f;
        float bg_w = hbBGW + 4.0f * hudZoom * healthBarBGScaleX;
        float bg_h = hbBGH + 4.0f * hudZoom * healthBarBGScaleY;

        if (healthBarBGVisible) {
            u8 bg_a = (u8)(255 * healthBarBGAlpha * hudAlpha);
            C2D_DrawRectRotated(bg_cx, bg_cy, bg_w, bg_h, healthBarBGAngle, C2D_Color32(0, 0, 0, bg_a), 0.91f);
        }

        float dadR = 1.0f, dadG = 0.0f, dadB = 0.0f; // Red
        float bfR = 1.0f, bfG = 1.0f, bfB = 0.0f; // Yellow

        dadR = dad ? dad->healthbarR : 1.0f; dadG = dad ? dad->healthbarG : 0.0f; dadB = dad ? dad->healthbarB : 0.0f;
        bfR  = bf  ? bf->healthbarR  : 0.4f; bfG  = bf  ? bf->healthbarG  : 1.0f; bfB  = bf  ? bf->healthbarB  : 0.2f;

        float dad_cx = hbX + hbW * 0.5f;
        float dad_cy = hbY + hbH * 0.5f;

        if (healthBarVisible) {
            u8 dad_a = (u8)(255 * healthBarAlpha * hudAlpha);
            u32 dadCol = C2D_Color32f(dadR, dadG, dadB, dad_a / 255.0f);
            C2D_DrawRectRotated(dad_cx, dad_cy, hbW, hbH, healthBarAngle, dadCol, 0.92f);

            float rad = healthBarAngle * DEG_TO_RAD;
            float dx = hbW * 0.5f * (1.0f - healthPerc);
            float rx = dx * cosf(rad);
            float ry = dx * sinf(rad);
            u8 bf_a = (u8)(255 * healthBarAlpha * hudAlpha);
            u32 bfCol = C2D_Color32f(bfR, bfG, bfB, bf_a / 255.0f);
            C2D_DrawRectRotated(dad_cx + rx, dad_cy + ry, hbW * healthPerc, hbH, healthBarAngle, bfCol, 0.93f);
        }

        float screenScale = 240.0f / 720.0f;
        float p1_x = iconP1X;
        float p1_y = iconP1Y;
        float p2_x = iconP2X;
        float p2_y = iconP2Y;

        float unzoomed_divX = (hbX - shakeX - centerXT) / hudZoom + centerXT + hbW * (1.0f - healthPerc) / hudZoom;
        float unzoomed_iconSz = 42.0f;
        float iconHalf = unzoomed_iconSz * 0.5f;
        float iconCenterY = (hbY - shakeY - centerYT) / hudZoom + centerYT + hbH * 0.5f / hudZoom;

        // Fallback positions — must match autoIconPosition logic above.
        if (p2_x == -9999.0f) p2_x = (unzoomed_divX - iconHalf) / screenScale; // enemy: centered at divX-iconHalf
        if (p2_y == -9999.0f) p2_y = iconCenterY / screenScale;
        if (p1_x == -9999.0f) p1_x = unzoomed_divX / screenScale;   // store visual center of P1 (= divX)
        if (p1_y == -9999.0f) p1_y = iconCenterY / screenScale;

        float offset3D_p1 = get3DOffset(iconP13DDepth + camHUD3DDepth);
        float offset3D_p2 = get3DOffset(iconP23DDepth + camHUD3DDepth);

        float p1_3ds_x = p1_x * screenScale;
        float p1_3ds_y = p1_y * screenScale;
        float drawX1 = centerXT + (p1_3ds_x - centerXT) * hudZoom + shakeX + offset3D_p1;
        float drawY1 = centerYT + (p1_3ds_y - centerYT) * hudZoom + shakeY;

        float p2_3ds_x = p2_x * screenScale;
        float p2_3ds_y = p2_y * screenScale;
        float drawX2 = centerXT + (p2_3ds_x - centerXT) * hudZoom + shakeX + offset3D_p2;
        float drawY2 = centerYT + (p2_3ds_y - centerYT) * hudZoom + shakeY;

        bool bfLosing  = health < 0.4f;
        bool dadLosing = health > 1.6f;
        bool bfWinning  = health > 1.6f;
        bool dadWinning = health < 0.4f;

        C2D_ImageTint tint1, tint2;
        C2D_ImageTint* tint1Ptr = nullptr;
        C2D_ImageTint* tint2Ptr = nullptr;

        u32 col1 = iconP1Color;
        u8 r1 = (col1 >> 24) & 0xFF;
        u8 g1 = (col1 >> 16) & 0xFF;
        u8 b1 = (col1 >> 8) & 0xFF;
        u8 a1 = (u8)((col1 & 0xFF) * iconP1Alpha * hudAlpha);
        if ((col1 & 0xFFFFFF00) == 0xFFFFFF00) {
            C2D_AlphaImageTint(&tint1, iconP1Alpha * hudAlpha);
        } else {
            C2D_PlainImageTint(&tint1, C2D_Color32(r1, g1, b1, a1), 0.5f);
        }
        tint1Ptr = &tint1;

        u32 col2 = iconP2Color;
        u8 r2 = (col2 >> 24) & 0xFF;
        u8 g2 = (col2 >> 16) & 0xFF;
        u8 b2 = (col2 >> 8) & 0xFF;
        u8 a2 = (u8)((col2 & 0xFF) * iconP2Alpha * hudAlpha);
        if ((col2 & 0xFFFFFF00) == 0xFFFFFF00) {
            C2D_AlphaImageTint(&tint2, iconP2Alpha * hudAlpha);
        } else {
            C2D_PlainImageTint(&tint2, C2D_Color32(r2, g2, b2, a2), 0.5f);
        }
        tint2Ptr = &tint2;

        if (iconDad.loaded && iconP2Visible) {
            Tex3DS_SubTexture* sub = dadLosing ? &iconDad.losingSub
                : ((dadWinning && iconDad.hasWinning) ? &iconDad.winningSub : &iconDad.normalSub);
            C2D_Image iconImg = { &iconDad.tex, sub };
            float normSize = (sub->width > 0) ? (float)sub->width : 64.0f;
            float baseSc = (42.0f * hudZoom * iconBump * iconP2Scale) / normSize;
            float scX = baseSc * iconP2ScaleX * (iconP2FlipX ? -1.0f : 1.0f);
            float scY = baseSc * iconP2ScaleY * (iconP2FlipY ? -1.0f : 1.0f);
            GPU_TEXTURE_FILTER_PARAM f = iconP2Antialiasing ? GPU_LINEAR : GPU_NEAREST;
            if (iconDad.loaded) C3D_TexSetFilter(&iconDad.tex, f, f);
            C2D_DrawImageAtRotated(iconImg, drawX2, drawY2, 0.94f, iconP2Angle * DEG_TO_RAD, tint2Ptr, scX, scY);
        }
        if (iconBf.loaded && iconP1Visible) {
            Tex3DS_SubTexture* sub = bfLosing ? &iconBf.losingSub
                : ((bfWinning && iconBf.hasWinning) ? &iconBf.winningSub : &iconBf.normalSub);
            C2D_Image iconImg = { &iconBf.tex, sub };
            float normSize = (sub->width > 0) ? (float)sub->width : 64.0f;
            float baseSc = (42.0f * hudZoom * iconBump * iconP1Scale) / normSize;
            float scX = -baseSc * iconP1ScaleX * (iconP1FlipX ? -1.0f : 1.0f);
            float scY = baseSc * iconP1ScaleY * (iconP1FlipY ? -1.0f : 1.0f);
            float drawnW = normSize * fabsf(scX);
            GPU_TEXTURE_FILTER_PARAM f = iconP1Antialiasing ? GPU_LINEAR : GPU_NEAREST;
            if (iconBf.loaded) C3D_TexSetFilter(&iconBf.tex, f, f);
            C2D_DrawImageAtRotated(iconImg, drawX1 - drawnW * 0.5f, drawY1, 0.94f, iconP1Angle * DEG_TO_RAD, tint1Ptr, scX, scY);
        }
    }

    // Draw opponent receptors if enabled
    if (ClientPrefs::opponentStrums) {
        for (int i = 0; i < 4; i++) {
            if (!customOpponentStrumVisible[i]) continue;
            float lx = getLaneX(i, false);
            float ly = getLaneY(i, false);
            float oppAlpha = getLaneAlpha(i, false);
            float oppAngle = getLaneAngle(i, false) * DEG_TO_RAD;
            float sx = noteScale * customOpponentStrumScaleX[i];
            float sy = noteScale * customOpponentStrumScaleY[i];

            float offset3D_oppStrum = get3DOffset(customOpponentStrum3DDepth[i] + strumLineNotes3DDepth + camHUD3DDepth);
            lx = centerXT + (lx - centerXT) * hudZoom + shakeX + offset3D_oppStrum;
            ly = centerYT + (ly - centerYT) * hudZoom + shakeY;
            sx *= hudZoom; sy *= hudZoom;

            NoteSprite ns;
            int groupIdx = i;
            int slot = receptorActiveSlot[groupIdx];
            size_t idx = groupIdx * 6 + slot;
            if (noteSubtexFrames.size() > idx && !noteSubtexFrames[idx].empty()) {
                int numFrames = noteSubtexFrames[idx].size();
                int frameIdx = (int)(receptorAnimTime[groupIdx] * 24.0f);
                if (frameIdx >= numFrames) frameIdx = numFrames - 1;
                ns = noteSubtexFrames[idx][frameIdx];
            } else {
                ns = noteSubtexs[idx];
            }

            if (!ns.tex) continue;
            float laneCenterX = lx + (spacing * hudZoom / 2.0f);
            float laneCenterY = ly + (spacing * hudZoom / 2.0f);
            float origW = ns.frameWidth ? ns.frameWidth : ns.w;
            float origH = ns.frameHeight ? ns.frameHeight : ns.h;
            float expectedCenterX = laneCenterX + (origW / 2.0f - ns.w / 2.0f + ns.frameX) * sx;
            float expectedCenterY = laneCenterY + (origH / 2.0f - ns.h / 2.0f + ns.frameY) * sy;
            float drawX, drawY;
            if (ns.rotated) {
                drawX = expectedCenterX - ns.h * sy * 0.5f;
                drawY = expectedCenterY - ns.w * sx * 0.5f;
            } else {
                drawX = expectedCenterX - ns.w * sx * 0.5f;
                drawY = expectedCenterY - ns.h * sy * 0.5f;
            }

            C2D_ImageTint tint;
            C2D_ImageTint* tintPtr = nullptr;
            u32 col = customOpponentStrumColor[i];
            u8 a_val = (col >> 24) & 0xFF;
            if (a_val == 0 && col != 0) a_val = 255;
            u8 a = (u8)(a_val * oppAlpha);
            u8 r = (col >> 16) & 0xFF;
            u8 g = (col >> 8) & 0xFF;
            u8 b = col & 0xFF;

            if (col != 0xFFFFFFFF || ClientPrefs::noteColorsEnabled) {
                if (ClientPrefs::noteColorsEnabled) {
                    unsigned char nr = ClientPrefs::noteColors[i % 4][0];
                    unsigned char ng = ClientPrefs::noteColors[i % 4][1];
                    unsigned char nb = ClientPrefs::noteColors[i % 4][2];
                    C2D_PlainImageTint(&tint, C2D_Color32(nr, ng, nb, a), 1.0f);
                    C2D_SetTintMode(C2D_TintMult);
                } else {
                    C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, a), 0.7f);
                    C2D_SetTintMode(C2D_TintSolid);
                }
                tintPtr = &tint;
            } else {
                if (a < 255) {
                    C2D_AlphaImageTint(&tint, a / 255.0f);
                    tintPtr = &tint;
                }
            }

            renderNoteSprite(ns, drawX, drawY, 0.75f, tintPtr, sx, sy, oppAngle, customOpponentStrumFlipX[i], customOpponentStrumFlipY[i], customOpponentStrumAntialiasing[i]);
            C2D_SetTintMode(C2D_TintMult);
        }
    }

    // Draw player receptors
    for (int i = 0; i < 4; i++) {
        if (!customPlayerStrumVisible[i]) continue;
        float lx = getLaneX(i, true);
        float ly = getLaneY(i, true);
        float playerAlpha = getLaneAlpha(i, true);
        float playerAngle = getLaneAngle(i, true) * DEG_TO_RAD;
        float sx = noteScale * customPlayerStrumScaleX[i];
        float sy = noteScale * customPlayerStrumScaleY[i];

        float offset3D_plrStrum = get3DOffset(customPlayerStrum3DDepth[i] + strumLineNotes3DDepth + camHUD3DDepth);
        lx = centerXT + (lx - centerXT) * hudZoom + shakeX + offset3D_plrStrum;
        ly = centerYT + (ly - centerYT) * hudZoom + shakeY;
        sx *= hudZoom; sy *= hudZoom;

        NoteSprite ns;
        int groupIdx = i;
        int slot = receptorActiveSlot[4 + groupIdx];
        size_t idx = groupIdx * 6 + slot;
        if (noteSubtexFrames.size() > idx && !noteSubtexFrames[idx].empty()) {
            int numFrames = noteSubtexFrames[idx].size();
            int frameIdx = (int)(receptorAnimTime[4 + groupIdx] * 24.0f);
            if (frameIdx >= numFrames) frameIdx = numFrames - 1;
            ns = noteSubtexFrames[idx][frameIdx];
        } else {
            ns = noteSubtexs[idx];
        }

        if (!ns.tex) continue;
        float laneCenterX = lx + (spacing * hudZoom / 2.0f);
        float laneCenterY = ly + (spacing * hudZoom / 2.0f);
        float origW = ns.frameWidth ? ns.frameWidth : ns.w;
        float origH = ns.frameHeight ? ns.frameHeight : ns.h;
        float expectedCenterX = laneCenterX + (origW / 2.0f - ns.w / 2.0f + ns.frameX) * sx;
        float expectedCenterY = laneCenterY + (origH / 2.0f - ns.h / 2.0f + ns.frameY) * sy;
        float drawX, drawY;
        if (ns.rotated) {
            drawX = expectedCenterX - ns.h * sx * 0.5f;
            drawY = expectedCenterY - ns.w * sy * 0.5f;
        } else {
            drawX = expectedCenterX - ns.w * sx * 0.5f;
            drawY = expectedCenterY - ns.h * sy * 0.5f;
        }

        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        u32 col = customPlayerStrumColor[i];
        u8 a_val = (col >> 24) & 0xFF;
        if (a_val == 0 && col != 0) a_val = 255;
        u8 a = (u8)(a_val * playerAlpha);
        u8 r = (col >> 16) & 0xFF;
        u8 g = (col >> 8) & 0xFF;
        u8 b = col & 0xFF;

        if (col != 0xFFFFFFFF || ClientPrefs::noteColorsEnabled) {
            if (ClientPrefs::noteColorsEnabled) {
                unsigned char nr = ClientPrefs::noteColors[i % 4][0];
                unsigned char ng = ClientPrefs::noteColors[i % 4][1];
                unsigned char nb = ClientPrefs::noteColors[i % 4][2];
                C2D_PlainImageTint(&tint, C2D_Color32(nr, ng, nb, a), 1.0f);
                C2D_SetTintMode(C2D_TintMult);
            } else {
                C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, a), 0.7f);
                C2D_SetTintMode(C2D_TintSolid);
            }
            tintPtr = &tint;
        } else {
            if (a < 255) {
                C2D_AlphaImageTint(&tint, a / 255.0f);
                tintPtr = &tint;
            }
        }

        renderNoteSprite(ns, drawX, drawY, 0.75f, tintPtr, sx, sy, playerAngle, customPlayerStrumFlipX[i], customPlayerStrumFlipY[i], customPlayerStrumAntialiasing[i]);
        C2D_SetTintMode(C2D_TintMult);
    }


    // Cap note iterations for performance
    size_t noteLimit = nextNoteIndex + 80;
    if (noteLimit > songNotes.size()) noteLimit = songNotes.size();
    // Cache 3D offset once — constant for the entire note loop
    const float offset3D_notes = get3DOffset(notes3DDepth + camHUD3DDepth);

    for (size_t i = nextNoteIndex; i < noteLimit; i++) {
        Note& n = songNotes[i];
        if (!n.visible) continue;
        if (n.sustainLength <= 0.0f) continue;
        if (n.wasGoodHit && !n.sustainActive) continue;
        if (!n.isPlayer) {
            if (!ClientPrefs::opponentStrums || !ClientPrefs::opponentNotes) continue;
        }

        float diff = n.strumTime - Conductor::songPosition;
        float endDiff = (n.strumTime + n.sustainLength) - Conductor::songPosition;

        if (endDiff <= 0.0f) continue;

        float recX = getLaneX(n.noteData, n.isPlayer);
        float recY = getLaneY(n.noteData, n.isPlayer);
        float strumDir = getLaneDirection(n.noteData, n.isPlayer);
        if (ClientPrefs::downscroll && strumDir == 90.0f) {
            strumDir = 270.0f;
        }
        float dirRad = strumDir * DEG_TO_RAD;

        // Head position (start of sustain)
        float headDiff = diff;
        if (n.sustainActive && endDiff > 0 && diff <= 0) {
            headDiff = 0.0f; // Locked to receptor during active hold
        }
        float laneCenterX = recX + spacing * 0.5f;
        float laneCenterY = recY + spacing * 0.5f;

        float headDistance = headDiff * p3DS * n.multSpeed;
        float tailDistance = endDiff * p3DS * n.multSpeed;

        // Head pos
        float headX = laneCenterX - cosf(dirRad) * headDistance + offset3D_notes;
        float headY = laneCenterY + sinf(dirRad) * headDistance;

        // Tail end position
        float tailX = laneCenterX - cosf(dirRad) * tailDistance + offset3D_notes;
        float tailY = laneCenterY + sinf(dirRad) * tailDistance;

        if (ClientPrefs::frustumCulling) {
            float yBoundMin = -100.0f;
            float yBoundMax = ScreenHeight + 100.0f;
            if ((headY < yBoundMin && tailY < yBoundMin) || (headY > yBoundMax && tailY > yBoundMax)) continue;
            float xBoundMin = -100.0f;
            float xBoundMax = 500.0f;
            if ((headX < xBoundMin && tailX < xBoundMin) || (headX > xBoundMax && tailX > xBoundMax)) continue;
        } else {
            if (headY < -300.0f && tailY < -300.0f) continue;
            if (headY > ScreenHeight + 300.0f && tailY > ScreenHeight + 300.0f) continue;
        }

        float screenHeadX = centerXT + (headX - centerXT) * hudZoom;
        float screenHeadY = centerYT + (headY - centerYT) * hudZoom;

        float screenTailX = centerXT + (tailX - centerXT) * hudZoom;
        float screenTailY = centerYT + (tailY - centerYT) * hudZoom;

        screenHeadX += n.offsetX * hudZoom;
        screenHeadY += n.offsetY * hudZoom;
        screenTailX += n.offsetX * hudZoom;
        screenTailY += n.offsetY * hudZoom;

        float deltaX = screenTailX - screenHeadX;
        float deltaY = screenTailY - screenHeadY;

        float totalSusH = sqrtf(deltaX * deltaX + deltaY * deltaY);
        if (totalSusH <= 0.0f) continue;

        float angleLine = atan2f(deltaY, deltaX);

        NoteSprite holdPiece;
        NoteSprite holdEnd;
        bool hasHoldEnd = false;
        bool customImgFound = false;

        if (!n.texture.empty()) {
            if (customNoteIsSingleSprite.count(n.texture)) {
                continue;
            }
            auto itSub = customNoteSubtexs.find(n.texture);
            if (itSub != customNoteSubtexs.end()) {
                int groupIdx = n.noteData % 4;
                holdPiece = itSub->second[groupIdx * 6 + 4];
                holdEnd = itSub->second[groupIdx * 6 + 5];
                hasHoldEnd = (holdEnd.w > 0.0f);
                customImgFound = true;
            } else {
                auto itImg = customNoteImages.find(n.texture);
                if (itImg != customNoteImages.end()) {
                    C2D_Image imgT = itImg->second;
                    holdPiece.tex = imgT.tex;
                    holdPiece.sub = *imgT.subtex;
                    holdPiece.w = imgT.subtex->width;
                    holdPiece.h = imgT.subtex->height;
                    customImgFound = true;
                }
            }
        }

        if (!customImgFound) {
            if (!n.texture.empty() && customNoteSheets.find(n.texture) != customNoteSheets.end()) {
                C2D_SpriteSheet sheet = customNoteSheets[n.texture];
                int numImages = C2D_SpriteSheetCount(sheet);
                int idxTail = n.noAnimation ? 0 : ((n.noteData % numImages) + 4);
                C2D_Image imgT = C2D_SpriteSheetGetImage(sheet, idxTail % numImages);
                holdPiece.tex = imgT.tex;
                holdPiece.sub = *imgT.subtex;
                holdPiece.w = imgT.subtex->width;
                holdPiece.h = imgT.subtex->height;
            } else {
                int groupIdx = n.noteData;
                holdPiece = noteSubtexs[groupIdx * 6 + 4];
                holdEnd = noteSubtexs[groupIdx * 6 + 5];
                hasHoldEnd = true;
            }
        }

        if (!holdPiece.tex || holdPiece.w <= 0.0f) continue;

        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        float baseAlpha = getLaneAlpha(n.noteData, n.isPlayer) * n.multAlpha;

        unsigned char r = 255, g = 255, b = 255;
        u8 a_note = 255;
        if (n.color != 0xFFFFFFFF) {
            a_note = (n.color >> 24) & 0xFF;
            if (a_note == 0 && n.color != 0) a_note = 255;
            r = (n.color >> 16) & 0xFF;
            g = (n.color >> 8) & 0xFF;
            b = n.color & 0xFF;
        } else if (ClientPrefs::noteColorsEnabled) {
            r = ClientPrefs::noteColors[n.noteData % 4][0];
            g = ClientPrefs::noteColors[n.noteData % 4][1];
            b = ClientPrefs::noteColors[n.noteData % 4][2];
        }

        float aVal = baseAlpha * a_note / 255.0f;
        if (n.isPlayer && !n.sustainActive && diff <= 0) {
            aVal *= 0.5f;
        }
        if (n.color != 0xFFFFFFFF || ClientPrefs::noteColorsEnabled) {
            C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, 255), 1.0f);
            for (int ci = 0; ci < 4; ci++) {
                tint.corners[ci].color = (tint.corners[ci].color & 0x00FFFFFF) | ((u32)(aVal * 255) << 24);
            }
            tintPtr = &tint;
        } else {
            if (aVal < 1.0f) {
                C2D_AlphaImageTint(&tint, aVal);
                tintPtr = &tint;
            }
        }

        float endTipH = 0.0f;
        if (hasHoldEnd && holdEnd.tex) {
            endTipH = holdEnd.h * noteScale * n.scaleY * hudZoom;
        }

        float sustainLengthScreen = totalSusH;
        if (sustainLengthScreen > 0.0f) {
            float pieceH_screen = sustainLengthScreen;
            float bodyCx = screenHeadX + cosf(angleLine) * (pieceH_screen * 0.5f);
            float bodyCy = screenHeadY + sinf(angleLine) * (pieceH_screen * 0.5f);

            float dsX, dsY;
            float drawAngle;
            if (holdPiece.rotated) {
                drawAngle = angleLine;
                dsX = noteScale * n.scaleX * hudZoom;
                dsY = pieceH_screen / holdPiece.sub.width;
            } else {
                drawAngle = angleLine - (3.14159265f / 2.0f);
                dsX = noteScale * n.scaleX * hudZoom;
                dsY = pieceH_screen / holdPiece.sub.height;
            }

            float origW_piece = holdPiece.frameWidth ? holdPiece.frameWidth : holdPiece.w;
            float origH_piece = holdPiece.frameHeight ? holdPiece.frameHeight : holdPiece.h;
            float pieceOffsetX, pieceOffsetY;
            if (holdPiece.rotated) {
                pieceOffsetX = 0.0f;
                pieceOffsetY = (origH_piece / 2.0f - holdPiece.h / 2.0f + holdPiece.frameY) * dsY;
            } else {
                pieceOffsetX = (origW_piece / 2.0f - holdPiece.w / 2.0f + holdPiece.frameX) * dsX;
                pieceOffsetY = 0.0f;
            }

            float offsetXS = pieceOffsetX * cosf(drawAngle) - pieceOffsetY * sinf(drawAngle);
            float offsetYS = pieceOffsetX * sinf(drawAngle) + pieceOffsetY * cosf(drawAngle);

            float finalCx = bodyCx + offsetXS;
            float finalCy = bodyCy + offsetYS;
            C2D_Image img = { holdPiece.tex, &holdPiece.sub };
            GPU_TEXTURE_FILTER_PARAM f = n.antialiasing ? GPU_LINEAR : GPU_NEAREST;
            static C3D_Tex* lastHoldTex = nullptr;
            static GPU_TEXTURE_FILTER_PARAM lastHoldFilt = (GPU_TEXTURE_FILTER_PARAM)-1;
            if (holdPiece.tex && (holdPiece.tex != lastHoldTex || f != lastHoldFilt)) {
                C3D_TexSetFilter(holdPiece.tex, f, f);
                lastHoldTex = holdPiece.tex;
                lastHoldFilt = f;
            }
            float finalScaleX = dsX * (n.flipX ? -1.0f : 1.0f);
            float finalScaleY = dsY * (n.flipY ? -1.0f : 1.0f);
            if (holdPiece.rotated) {
                C2D_DrawImageAtRotated(img, finalCx, finalCy, 0.80f, drawAngle, tintPtr, finalScaleY, finalScaleX);
            } else {
                C2D_DrawImageAtRotated(img, finalCx, finalCy, 0.80f, drawAngle, tintPtr, finalScaleX, finalScaleY);
            }
        }

        // Draw hold end tip (anchored directly where hold piece ends)
        if (hasHoldEnd && holdEnd.tex && endTipH > 0.0f) {
            float endCx = screenTailX;
            float endCy = screenTailY;

            float endDsX = noteScale * n.scaleX * hudZoom;
            float endDsY;
            float endDrawAngle;
            if (holdEnd.rotated) {
                endDrawAngle = angleLine + n.angle * DEG_TO_RAD;
                endDsY = endTipH / holdEnd.sub.width;
            } else {
                endDrawAngle = angleLine - (3.14159265f / 2.0f) + n.angle * DEG_TO_RAD;
                endDsY = endTipH / holdEnd.sub.height;
            }

            float origW_end = holdEnd.frameWidth ? holdEnd.frameWidth : holdEnd.w;
            float origH_end = holdEnd.frameHeight ? holdEnd.frameHeight : holdEnd.h;
            float endOffsetX, endOffsetY;
            if (holdEnd.rotated) {
                endOffsetX = 0.0f;
                endOffsetY = (origH_end / 2.0f - holdEnd.h / 2.0f + holdEnd.frameY) * endDsY;
            } else {
                endOffsetX = (origW_end / 2.0f - holdEnd.w / 2.0f + holdEnd.frameX) * endDsX;
                endOffsetY = 0.0f;
            }

            float endOffsetXS = endOffsetX * cosf(endDrawAngle) - endOffsetY * sinf(endDrawAngle);
            float endOffsetYS = endOffsetX * sinf(endDrawAngle) + endOffsetY * cosf(endDrawAngle);

            float finalEndCx = endCx + endOffsetXS;
            float finalEndCy = endCy + endOffsetYS;

            C2D_Image imgEnd = { holdEnd.tex, &holdEnd.sub };
            GPU_TEXTURE_FILTER_PARAM f_end = n.antialiasing ? GPU_LINEAR : GPU_NEAREST;
            if (holdEnd.tex) C3D_TexSetFilter(holdEnd.tex, f_end, f_end);
            float finalEndScaleX = endDsX * (n.flipX ? -1.0f : 1.0f);
            float finalEndScaleY = endDsY * (n.flipY ? -1.0f : 1.0f);
            if (holdEnd.rotated) {
                C2D_DrawImageAtRotated(imgEnd, finalEndCx, finalEndCy, 0.81f, endDrawAngle, tintPtr, finalEndScaleY, finalEndScaleX);
            } else {
                C2D_DrawImageAtRotated(imgEnd, finalEndCx, finalEndCy, 0.81f, endDrawAngle, tintPtr, finalEndScaleX, finalEndScaleY);
            }
        }
    }

    // Draw note heads
    for (size_t i = nextNoteIndex; i < noteLimit; i++) {
        Note& n = songNotes[i];
        if (!n.visible) continue;
        if (n.isPlayer) {
            if (n.hit && !n.ignoreNote) continue;
        } else {
            if (!ClientPrefs::opponentStrums || !ClientPrefs::opponentNotes) continue;
            if (n.hit) continue;
        }

        float diff = n.strumTime - Conductor::songPosition;
        float targetRecX = getLaneX(n.noteData, n.isPlayer);
        float targetRecY = getLaneY(n.noteData, n.isPlayer);
        float strumDir = getLaneDirection(n.noteData, n.isPlayer);
        if (ClientPrefs::downscroll && strumDir == 90.0f) {
            strumDir = 270.0f;
        }
        float dirRad = strumDir * DEG_TO_RAD;
        float dist = diff * p3DS * n.multSpeed;

        float lx = targetRecX - cosf(dirRad) * dist;
        float ly = targetRecY + sinf(dirRad) * dist;

        if (ClientPrefs::frustumCulling) {
            if (ly < -100.0f || ly > ScreenHeight + 100.0f) {
                if (ClientPrefs::downscroll && ly < -100.0f) break;
                if (!ClientPrefs::downscroll && ly > ScreenHeight + 100.0f) break;
                continue;
            }
            if (lx < -100.0f || lx > 500.0f) continue;
        } else {
            if (ly < -200.0f || ly > ScreenHeight + 200.0f) {
                if (ClientPrefs::downscroll && ly < -300.0f) break;
                if (!ClientPrefs::downscroll && ly > ScreenHeight + 300.0f) break;
                continue;
            }
        }

        float sx = noteScale, sy = noteScale;

        float offset3D_noteHead = offset3D_notes;
        lx = centerXT + (lx - centerXT) * hudZoom + offset3D_noteHead;
        ly = centerYT + (ly - centerYT) * hudZoom;
        sx *= hudZoom; sy *= hudZoom;

        NoteSprite ns;
        bool isCustom = false;
        if (!n.texture.empty()) {
            auto itSub = customNoteSubtexs.find(n.texture);
            if (itSub != customNoteSubtexs.end()) {
                int groupIdx = n.noteData % 4;
                ns = itSub->second[groupIdx * 6 + 2];
                isCustom = true;
            } else {
                auto itImg = customNoteImages.find(n.texture);
                if (itImg != customNoteImages.end()) {
                    C2D_Image imgT = itImg->second;
                    ns.tex = imgT.tex;
                    ns.sub = *imgT.subtex;
                    ns.w = imgT.subtex->width;
                    ns.h = imgT.subtex->height;
                    isCustom = true;
                }
            }
        }

        if (!isCustom) {
            if (!n.texture.empty() && customNoteSheets.find(n.texture) != customNoteSheets.end()) {
                C2D_SpriteSheet sheet = customNoteSheets[n.texture];
                int numImages = C2D_SpriteSheetCount(sheet);
                int imgIdx = n.noAnimation ? 0 : (n.noteData % numImages);
                C2D_Image imgT = C2D_SpriteSheetGetImage(sheet, imgIdx);
                ns.tex = imgT.tex;
                ns.sub = *imgT.subtex;
                ns.w = imgT.subtex->width;
                ns.h = imgT.subtex->height;
            } else {
                int groupIdx = n.noteData;
                ns = noteSubtexs[groupIdx * 6 + 2];
            }
        }

        if (!ns.tex) continue;
        float scaleX = sx * n.scaleX;
        float scaleY = sy * n.scaleY;
        float laneCenterX = lx + (spacing * hudZoom / 2.0f) + (n.offsetX * hudZoom);
        float laneCenterY = ly + (spacing * hudZoom / 2.0f) + (n.offsetY * hudZoom);
        float origW = ns.frameWidth ? ns.frameWidth : ns.w;
        float origH = ns.frameHeight ? ns.frameHeight : ns.h;
        float expectedCenterX = laneCenterX + (origW / 2.0f - ns.w / 2.0f + ns.frameX) * scaleX;
        float expectedCenterY = laneCenterY + (origH / 2.0f - ns.h / 2.0f + ns.frameY) * scaleY;
        float drawX, drawY;
        if (ns.rotated) {
            drawX = expectedCenterX - ns.h * scaleX * 0.5f;
            drawY = expectedCenterY - ns.w * scaleY * 0.5f;
        } else {
            drawX = expectedCenterX - ns.w * scaleX * 0.5f;
            drawY = expectedCenterY - ns.h * scaleY * 0.5f;
        }

        C2D_ImageTint alphaTint;
        C2D_ImageTint* passTint = nullptr;
        float baseAlpha = getLaneAlpha(n.noteData, n.isPlayer) * n.multAlpha;
        float baseLaneAngle = getLaneAngle(n.noteData, n.isPlayer);
        float extraRot = 0.0f;
        if (customNoteIsSingleSprite.count(n.texture)) {
            if (n.autoRotate && !n.noAnimation) {
                static const float rotMap[4] = {-90.0f, 180.0f, 0.0f, 90.0f};
                extraRot = rotMap[n.noteData % 4];
            }
        }
        float noteAngle = (baseLaneAngle + n.angle + extraRot) * DEG_TO_RAD;

        unsigned char r = 255, g = 255, b = 255;
        u8 a_note = 255;
        if (n.color != 0xFFFFFFFF) {
            a_note = (n.color >> 24) & 0xFF;
            if (a_note == 0 && n.color != 0) a_note = 255;
            r = (n.color >> 16) & 0xFF;
            g = (n.color >> 8) & 0xFF;
            b = n.color & 0xFF;
        } else if (ClientPrefs::noteColorsEnabled) {
            r = ClientPrefs::noteColors[n.noteData % 4][0];
            g = ClientPrefs::noteColors[n.noteData % 4][1];
            b = ClientPrefs::noteColors[n.noteData % 4][2];
        }

        float aVal = baseAlpha * a_note / 255.0f;
        if (n.ignoreNote && n.hit) {
            aVal *= 0.3f;
        }
        if (n.color != 0xFFFFFFFF || ClientPrefs::noteColorsEnabled) {
            C2D_PlainImageTint(&alphaTint, C2D_Color32(r, g, b, 255), 1.0f);
            for (int ci = 0; ci < 4; ci++) {
                alphaTint.corners[ci].color = (alphaTint.corners[ci].color & 0x00FFFFFF) | ((u32)(aVal * 255) << 24);
            }
            passTint = &alphaTint;
        } else {
            if (aVal < 1.0f) {
                C2D_AlphaImageTint(&alphaTint, aVal);
                passTint = &alphaTint;
            }
        }

        renderNoteSprite(ns, drawX, drawY, 0.90f, passTint, sx * n.scaleX, sy * n.scaleY, noteAngle, n.flipX, n.flipY, n.antialiasing);
    }

    // Draw debug logs
    int maxLogs = 5;
    for (int i = 0; i < std::min((int)debugLogs.size(), maxLogs); i++) {
        float scale = 0.3f;
        float drawY = 10.0f + (i * 12.0f);

        // Custom alpha tint (very simplified)
        u32 color = C2D_Color32(255, 255, 255, 255);
        if (debugLogs[i].timer < 1.0f) {
            u8 a = (u8)(debugLogs[i].timer * 255);
            color = C2D_Color32(255, 255, 255, a);
        }

        C2D_Text logObj;
        C2D_TextFontParse(&logObj, vcrFont, vcrFontBuf, debugLogs[i].text.c_str());
        C2D_TextOptimize(&logObj);

        // Manual draw to support alpha without affecting others
        float tw, th;
        C2D_TextGetDimensions(&logObj, scale, scale, &tw, &th);

        // Border
        u32 borderColor = C2D_Color32(0, 0, 0, (u8)((color >> 24) & 0xFF));
        DrawTextBorderCardinal(&logObj, 10.0f, drawY, 0.84f, scale, scale, 1.5f, borderColor);
        C2D_DrawText(&logObj, C2D_WithColor, 10.0f, drawY, 0.85f, scale, scale, color);
    }

    if (ClientPrefs::botPlay) {
        if (!botplayTextBuf) {
            botplayTextBuf = C2D_TextBufNew(32);
            C2D_TextFontParse(&botplayTextObj, vcrFont, botplayTextBuf, "BOTPLAY");
            C2D_TextOptimize(&botplayTextObj);
        }
        float playerStartX = getLaneX(0, true);
        float playerEndX = getLaneX(3, true) + spacing;
        float strumCenterX = playerStartX + (playerEndX - playerStartX) * 0.5f;
        float strumCenterY = receptorY + (spacing * 0.5f);

        strumCenterX = centerXT + (strumCenterX - centerXT) * hudZoom + shakeX;
        strumCenterY = centerYT + (strumCenterY - centerYT) * hudZoom + shakeY;

        float textY = strumCenterY;

        float bpScale = 0.55f * hudZoom;
        float bpW = 0.0f, bpH = 0.0f;
        C2D_TextGetDimensions(&botplayTextObj, bpScale, bpScale, &bpW, &bpH);

        float bpX = strumCenterX - (bpW * 0.5f);
        float bpDrawY = textY - (bpH * 0.5f);

        DrawTextBorderCardinal(&botplayTextObj, bpX, bpDrawY, 0.88f, bpScale, bpScale, 1.5f, C2D_Color32(0, 0, 0, 255));
        C2D_DrawText(&botplayTextObj, C2D_WithColor, bpX, bpDrawY, 0.89f, bpScale, bpScale, CWhite);
    }

    // Lua Texts are now handled in the main draw loop for better layering control
}

static void DrawAlignedC2DTextWithBorder(C2D_Text* textObj, u32 flags, float x, float y, float depth, float scaleX, float scaleY, float borderSize, u32 borderColor, u32 textColor) {
    if (borderSize > 0.0f) {
        C2D_DrawText(textObj, flags, x - borderSize, y, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x + borderSize, y, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x, y - borderSize, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x, y + borderSize, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x - borderSize, y - borderSize, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x + borderSize, y - borderSize, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x - borderSize, y + borderSize, depth, scaleX, scaleY, borderColor);
        C2D_DrawText(textObj, flags, x + borderSize, y + borderSize, depth, scaleX, scaleY, borderColor);
    }
    C2D_DrawText(textObj, flags, x, y, depth + 0.01f, scaleX, scaleY, textColor);
}

void PlayState::drawLuaTextsForCamera(const std::string& camera, bool front, float shakeX, float shakeY) {
    int camType = 2; // default camOther / static
    if (camera == "camGame" || camera == "game") camType = 0;
    else if (camera == "camHUD" || camera == "hud") camType = 1;

    for (auto& t : luaTexts) {
        if (!t.active || !t.visible || t.camera != camera || t.front != front) continue;

        updateLuaText(t);

        float finalX = t.x + shakeX;
        float finalY = t.y + shakeY;
        float finalDepth = front ? 0.92f : 0.70f; // Default for HUD

        // Scale by camera zoom if it's camGame
        float drawScale = t.size;
        if (camType == 0) {
             // Treat t.x and t.y as 3DS-scaled world coords, but apply camera offset
             float screenScale = 240.0f / 720.0f;
             float centerXT = 400.0f / 2.0f;
             float centerYT = 240.0f / 2.0f;

             // Scroll factor 1.0 assumed for text by default
             float scrollX = 1.0f;
             float scrollY = 1.0f;

             finalX = (t.x - (camX * scrollX * screenScale)) * camZoom + centerXT;
             finalY = (t.y - (camY * scrollY * screenScale)) * camZoom + centerYT;
             drawScale *= camZoom;
             finalDepth = front ? 0.50f : 0.30f; // Game depth (BF is 0.45, Dad 0.4, GF 0.35)
        } else if (camType == 1) {
             float centerXT = ScreenWidthTop / 2.0f;
             float centerYT = ScreenHeight / 2.0f;
             float offset3D = get3DOffset(t.depth3D + camHUD3DDepth);
             finalX = centerXT + (t.x - centerXT) * hudZoom + shakeX + offset3D;
             finalY = centerYT + (t.y - centerYT) * hudZoom + shakeY;
             drawScale *= hudZoom;
        }

        float tw = 0.0f, th = 0.0f;
        C2D_TextGetDimensions(&t.c2dObj, drawScale, drawScale, &tw, &th);

        u32 drawFlags = C2D_WithColor;
        float drawX = finalX;
        if (t.alignment == "center") {
            drawFlags |= C2D_AlignCenter;
            drawX = finalX + tw / 2.0f;
        } else if (t.alignment == "right") {
            drawFlags |= C2D_AlignRight;
            drawX = finalX + tw;
        }

        u8 a = (u8)(t.alpha * 255.0f);
        u32 bColor = (t.borderColor & 0x00FFFFFF) | ((u32)a << 24);
        u32 finalColor = (t.color & 0x00FFFFFF) | ((u32)a << 24);

        DrawAlignedC2DTextWithBorder(&t.c2dObj, drawFlags, drawX, finalY, finalDepth, drawScale, drawScale, t.borderSize, bColor, finalColor);
    }
}

void PlayState::draw(C3D_RenderTarget* top, C3D_RenderTarget* bottom) {
    ClearTextBuf();
    if (!gameOver && !noteSheet) return;

    this->top = top;
    this->bottom = bottom;

    C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
    if (!g_isRightEye && bottom) C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));

    ShaderManager::get().beginCamera("camGame", top);

    if (gameOver) {
        if (currentStage) currentStage->draw(camX, camY, camZoom, false, csX, csY);
        if (deadBF) {
            deadBF->draw(0, 0, 0.45f, camZoom, camX, camY, csX, csY);
        }
        if (currentStage) currentStage->draw(camX, camY, camZoom, true, csX, csY);
    } else {
        if (!hasCustomCamGameOrder) {
            if (currentStage) currentStage->drawLayer(camX, camY, camZoom, 0, csX, csY);

            // Layer 1: camGame (Back)
            drawLuaSpritesForCamera("camGame", false, csX, csY);
            drawLuaTextsForCamera("camGame", false, csX, csY);

            if (gf && (!currentStage || !currentStage->hideGirlfriend)) gf->draw(0, 0, 0.35f, camZoom, camX, camY, csX, csY);
            if (currentStage) currentStage->drawLayer(camX, camY, camZoom, 1, csX, csY);
            if (dad && (!currentStage || !currentStage->hideOpponent)) dad->draw(0, 0, 0.4f, camZoom, camX, camY, csX, csY);
            if (currentStage) currentStage->drawLayer(camX, camY, camZoom, 2, csX, csY);
            if (bf && (!currentStage || !currentStage->hideBoyfriend))  bf->draw(0, 0, 0.45f, camZoom, camX, camY, csX, csY);

            if (currentStage) currentStage->drawLayer(camX, camY, camZoom, 3, csX, csY);
            // Layer 2: camGame (Front)
            drawLuaSpritesForCamera("camGame", true, csX, csY);
            drawLuaTextsForCamera("camGame", true, csX, csY);
        } else {
            struct CamGameItem {
                int order;
                int kind; // 0=stageLayer, 1=gf, 2=dad, 3=bf, 4=luaSprite
                int idx;
            };
            std::vector<CamGameItem> items;
            items.reserve(10 + luaSprites.size());
            if (currentStage) {
                items.push_back({ 0, 0, 0 });
                items.push_back({ 150, 0, 1 });
                items.push_back({ 250, 0, 2 });
                items.push_back({ 350, 0, 3 });
            }
            if (gf && (!currentStage || !currentStage->hideGirlfriend)) items.push_back({ gfGroupOrder, 1, 0 });
            if (dad && (!currentStage || !currentStage->hideOpponent)) items.push_back({ dadGroupOrder, 2, 0 });
            if (bf && (!currentStage || !currentStage->hideBoyfriend)) items.push_back({ bfGroupOrder, 3, 0 });
            for (int i = 0; i < (int)luaSprites.size(); ++i) {
                const auto& ls = luaSprites[i];
                if (ls.camera != "camGame" && ls.camera != "game") continue;
                if (!ls.visible || ls.alpha <= 0.001f) continue;
                items.push_back({ ls.zOrder, 4, i });
            }
            std::stable_sort(items.begin(), items.end(), [](const CamGameItem& a, const CamGameItem& b) {
                return a.order < b.order;
            });
            drawLuaTextsForCamera("camGame", false, csX, csY);
            for (const auto& it : items) {
                if (it.kind == 0) currentStage->drawLayer(camX, camY, camZoom, it.idx, csX, csY);
                else if (it.kind == 1) gf->draw(0, 0, 0.35f, camZoom, camX, camY, csX, csY);
                else if (it.kind == 2) dad->draw(0, 0, 0.4f, camZoom, camX, camY, csX, csY);
                else if (it.kind == 3) bf->draw(0, 0, 0.45f, camZoom, camX, camY, csX, csY);
                else if (it.kind == 4) drawSingleLuaSprite(luaSprites[it.idx], 0, camGame3DDepth, csX, csY);
            }
            drawLuaTextsForCamera("camGame", true, csX, csY);
        }
        if (inGameVideo && !inGameVideo->inFrontOfHUD) inGameVideo->draw();
    }

    ShaderManager::get().endCamera("camGame", top, g_isRightEye ? nullptr : bottom);

    if (!gameOver) {
        // Layer 3: camHUD (Back)
        ShaderManager::get().beginCamera("camHUD", top);

        drawLuaSpritesForCamera("camHUD", false, hsX, hsY);
        drawLuaTextsForCamera("camHUD", false, hsX, hsY);

        drawNotes(hsX, hsY); // Includes HUD elements like healthbar and strums


        // Layer 4: camHUD (Front)
        drawLuaSpritesForCamera("camHUD", true, hsX, hsY);
        drawLuaTextsForCamera("camHUD", true, hsX, hsY);

        // Draw Rating inside HUD camera so it gets affected by HUD shaders and zoom
        if (ClientPrefs::showRatings && ratingSheet) {
            float offset3D_rating = get3DOffset(rating3DDepth + camHUD3DDepth);

            // Build a sorted draw order: oldest spawnOrder first (drawn behind), newest last (drawn in front)
            int drawOrder[MAX_RATING_POPUPS];
            int drawCount = 0;
            for (int r = 0; r < MAX_RATING_POPUPS; r++) {
                if (ratingPopups[r].active) drawOrder[drawCount++] = r;
            }
            // Simple insertion sort by spawnOrder ascending
            for (int i = 1; i < drawCount; i++) {
                int tmp = drawOrder[i];
                int j = i - 1;
                while (j >= 0 && ratingPopups[drawOrder[j]].spawnOrder > ratingPopups[tmp].spawnOrder) {
                    drawOrder[j + 1] = drawOrder[j];
                    j--;
                }
                drawOrder[j + 1] = tmp;
            }

            for (int i = 0; i < drawCount; i++) {
                const RatingPopup& rp = ratingPopups[drawOrder[i]];
                auto itRating = ratingSubtexs.find(rp.key);
                if (itRating == ratingSubtexs.end()) continue;

                const RatingFrame& rf = itRating->second;
                C2D_Image img = { ratingBaseImage.tex, const_cast<Tex3DS_SubTexture*>(&rf.sub) };

                C2D_ImageTint tint;
                C2D_AlphaImageTint(&tint, rp.alpha * ClientPrefs::comboAlpha);

                float cx = rp.x + hsX + offset3D_rating;
                float cy = rp.y + hsY;
                float s = rp.scale * rf.autoScale;
                float z = 0.95f + 0.01f * (float)i / (float)(drawCount > 1 ? drawCount - 1 : 1);

                float canvasW = rf.frameWidth > 0.0f ? rf.frameWidth : (rf.rotated ? (float)rf.sub.height : (float)rf.sub.width);
                float canvasH = rf.frameHeight > 0.0f ? rf.frameHeight : (rf.rotated ? (float)rf.sub.width : (float)rf.sub.height);

                if (rf.rotated) {
                    float offX = (-rf.frameX + ((float)rf.sub.height - canvasW) * 0.5f) * s;
                    float offY = (-rf.frameY + ((float)rf.sub.width - canvasH) * 0.5f) * s;
                    C2D_DrawImageAtRotated(img, cx + offX, cy + offY, z, -1.5707963267948966f, &tint, s, s);
                } else {
                    float offX = (-rf.frameX + ((float)rf.sub.width - canvasW) * 0.5f) * s;
                    float offY = (-rf.frameY + ((float)rf.sub.height - canvasH) * 0.5f) * s;
                    float drawX = (cx + offX) - (float)rf.sub.width * s * 0.5f;
                    float drawY = (cy + offY) - (float)rf.sub.height * s * 0.5f;
                    C2D_DrawImageAt(img, drawX, drawY, z, &tint, s, s);
                }
            }
        }

        // Draw combo number digits
        if (ClientPrefs::showComboNum && ratingSheet) {
            float offset3D_num = get3DOffset(rating3DDepth + camHUD3DDepth);

            // Build a sorted draw order: oldest spawnOrder first (drawn behind), newest last (drawn in front)
            int drawOrder[MAX_COMBO_DIGITS];
            int drawCount = 0;
            for (int d = 0; d < MAX_COMBO_DIGITS; d++) {
                if (comboDigits[d].active) drawOrder[drawCount++] = d;
            }
            // Simple insertion sort by spawnOrder ascending
            for (int i = 1; i < drawCount; i++) {
                int tmp = drawOrder[i];
                int j = i - 1;
                while (j >= 0 && comboDigits[drawOrder[j]].spawnOrder > comboDigits[tmp].spawnOrder) {
                    drawOrder[j + 1] = drawOrder[j];
                    j--;
                }
                drawOrder[j + 1] = tmp;
            }

            for (int i = 0; i < drawCount; i++) {
                const ComboDigit& cd = comboDigits[drawOrder[i]];
                auto itNum = numSubtexs.find(cd.key);
                if (itNum == numSubtexs.end()) continue;

                const RatingFrame& rf = itNum->second;
                C2D_Image img = { ratingBaseImage.tex, const_cast<Tex3DS_SubTexture*>(&rf.sub) };

                C2D_ImageTint tint;
                C2D_AlphaImageTint(&tint, cd.alpha * ClientPrefs::comboNumAlpha);

                float cx = cd.x + hsX + offset3D_num;
                float cy = cd.y + hsY;
                float s = cd.scale * rf.autoScale;
                float z = 0.93f + 0.01f * (float)i / (float)(drawCount > 1 ? drawCount - 1 : 1);

                float canvasW = rf.frameWidth > 0.0f ? rf.frameWidth : (rf.rotated ? (float)rf.sub.height : (float)rf.sub.width);
                float canvasH = rf.frameHeight > 0.0f ? rf.frameHeight : (rf.rotated ? (float)rf.sub.width : (float)rf.sub.height);

                if (rf.rotated) {
                    float offX = (-rf.frameX + ((float)rf.sub.height - canvasW) * 0.5f) * s;
                    float offY = (-rf.frameY + ((float)rf.sub.width - canvasH) * 0.5f) * s;
                    C2D_DrawImageAtRotated(img, cx + offX, cy + offY, z, -1.5707963267948966f, &tint, s, s);
                } else {
                    float offX = (-rf.frameX + ((float)rf.sub.width - canvasW) * 0.5f) * s;
                    float offY = (-rf.frameY + ((float)rf.sub.height - canvasH) * 0.5f) * s;
                    float drawX = (cx + offX) - (float)rf.sub.width * s * 0.5f;
                    float drawY = (cy + offY) - (float)rf.sub.height * s * 0.5f;
                    C2D_DrawImageAt(img, drawX, drawY, z, &tint, s, s);
                }
            }
        }

        ShaderManager::get().endCamera("camHUD", top, g_isRightEye ? nullptr : bottom);
    }

    // Layer 5: camOther
    ShaderManager::get().beginCamera("camOther", top);
    drawLuaSpritesForCamera("camOther", false, 0, 0);
    drawLuaTextsForCamera("camOther", false, 0, 0);
    drawLuaSpritesForCamera("camOther", true, 0, 0);
    drawLuaTextsForCamera("camOther", true, 0, 0);
    if (inGameVideo && inGameVideo->inFrontOfHUD) inGameVideo->draw();

    ShaderManager::get().endCamera("camOther", top, g_isRightEye ? nullptr : bottom);

    if (!gameOver && !g_isRightEye && bottom) {
        // Layer 6: camBottom (Always on top of bottom screen after extended game/HUD cameras are presented)
        ShaderManager::get().beginCamera("camBottom", bottom);
        drawLuaSpritesForCamera("camBottom", false, hsX, hsY);
        drawLuaTextsForCamera("camBottom", false, hsX, hsY);
        drawHUD(hsX, hsY);
        drawLuaSpritesForCamera("camBottom", true, hsX, hsY);
        drawLuaTextsForCamera("camBottom", true, hsX, hsY);
        ShaderManager::get().endCamera("camBottom", bottom, nullptr);
    }

    if (ClientPrefs::hitboxEnabled && !gameOver && !paused && !g_isRightEye && bottom) {
        C2D_SceneBegin(bottom);
        drawHitboxOverlay();
        C2D_SceneBegin(top);
    }

    if (gameOver && deathConfirmActive) {
        float alpha = 0.0f;
        if (deathConfirmTimer > 0.7f) {
            alpha = (deathConfirmTimer - 0.7f) / 2.0f;
            if (alpha > 1.0f) alpha = 1.0f;
        }
        u8 a = (u8)(alpha * 255);
        C2D_DrawRectSolid(0, 0, 0.99f, ScreenWidthTop, ScreenHeight, C2D_Color32(0, 0, 0, a));

        // Also ensure bottom screen is black (cleared to black by default, but draw just in case)
        if (!g_isRightEye && bottom) {
            C2D_SceneBegin(bottom);
            C2D_DrawRectSolid(0, 0, 0.99f, 320, 240, C2D_Color32(0, 0, 0, a));
            C2D_SceneBegin(top);
        }
    }

    if (paused && pauseSubState) pauseSubState->draw();

    bool hasAnyDebugOption = ClientPrefs::debugFps || ClientPrefs::debugMemory || ClientPrefs::debugHardware;

    if (hasAnyDebugOption && !paused && !g_isRightEye && bottom) {
        C2D_SceneBegin(bottom);
        extern u32 __ctru_heap_size;
        extern u32 __ctru_linear_heap_size;
        float heapTotal    = (float)__ctru_heap_size / (1024.0f * 1024.0f);
        float linearTotal  = (float)__ctru_linear_heap_size / (1024.0f * 1024.0f);
        struct mallinfo mi = mallinfo();
        float heapUsed     = (float)mi.uordblks / (1024.0f * 1024.0f);
        float linearFree   = (float)linearSpaceFree() / (1024.0f * 1024.0f);
        float linearUsed   = linearTotal - linearFree;
        float totalUsed    = heapUsed + linearUsed;
        float totalAvail   = heapTotal + linearTotal;

        float vramUsed = (float)(6 * 1024 * 1024 - vramSpaceFree()) / (1024.0f * 1024.0f);
        float cpuPercent = (C3D_GetProcessingTime() * 6.0f);
        float gpuPercent = (C3D_GetDrawingTime() * 6.0f);
        if (cpuPercent > 100.0f) cpuPercent = 100.0f;
        if (cpuPercent < 0.0f)   cpuPercent = 0.0f;
        if (gpuPercent > 100.0f) gpuPercent = 100.0f;
        if (gpuPercent < 0.0f)   gpuPercent = 0.0f;

        bool isNew3DS = false;
        APT_CheckNew3DS(&isNew3DS);

        std::vector<std::string> debugLines;

        if (ClientPrefs::debugFps && ClientPrefs::debugHardware) {
            char buf[128];
            snprintf(buf, sizeof(buf), "FPS: %d | MODEL: %s", (int)curFPS, isNew3DS ? "New 3DS" : "Old 3DS");
            debugLines.push_back(buf);
        } else if (ClientPrefs::debugFps) {
            char buf[128];
            snprintf(buf, sizeof(buf), "FPS: %d", (int)curFPS);
            debugLines.push_back(buf);
        } else if (ClientPrefs::debugHardware) {
            char buf[128];
            snprintf(buf, sizeof(buf), "MODEL: %s", isNew3DS ? "New 3DS" : "Old 3DS");
            debugLines.push_back(buf);
        }

        if (ClientPrefs::debugMemory) {
            char bufRAM[128];
            snprintf(bufRAM, sizeof(bufRAM), "RAM: %.1f/%.1f MB", totalUsed, totalAvail);
            debugLines.push_back(bufRAM);

            char bufVRAM[128];
            snprintf(bufVRAM, sizeof(bufVRAM), "VRAM: %.1f/6.0 MB", vramUsed);
            debugLines.push_back(bufVRAM);
        }

        if (ClientPrefs::debugHardware) {
            char bufUsage[128];
            snprintf(bufUsage, sizeof(bufUsage), "CPU: %d%% | GPU: %d%%", (int)cpuPercent, (int)gpuPercent);
            debugLines.push_back(bufUsage);
        }

        if (AsyncAssetManager::get().isLoadingAsset) {
            char loadingStr[256];
            sprintf(loadingStr, "Loading \"%s\": %d%%", 
                    AsyncAssetManager::get().loadingAssetName.c_str(), 
                    AsyncAssetManager::get().loadingAssetPercent);
            debugLines.push_back(loadingStr);
        }

        float scale = 0.35f;
        float lineSpacing = 12.0f;
        float totalHeight = debugLines.size() * lineSpacing;
        float startY = 240.0f - totalHeight - 6.0f;

        if (!debugTextBuf) {
            debugTextBuf = C2D_TextBufNew(2048);
        } else {
            C2D_TextBufClear(debugTextBuf);
        }
        std::vector<C2D_Text> lineObjs(debugLines.size());
        std::vector<float> lineWidths(debugLines.size(), 0.0f);
        float maxLineW = 0.0f;

        for (size_t i = 0; i < debugLines.size(); i++) {
            C2D_TextFontParse(&lineObjs[i], vcrFont, debugTextBuf, debugLines[i].c_str());
            C2D_TextOptimize(&lineObjs[i]);

            float lineW = 0, lineH = 0;
            C2D_TextGetDimensions(&lineObjs[i], scale, scale, &lineW, &lineH);
            lineWidths[i] = lineW;
            if (lineW > maxLineW) maxLineW = lineW;
        }

        // Single background
        if (maxLineW > 0.0f && !debugLines.empty()) {
            float padX = 6.0f;
            float padY = 4.0f;
            float boxW = maxLineW + (padX * 2.0f);
            float boxH = totalHeight + (padY * 2.0f);
            float boxX = 160.0f - (boxW / 2.0f);
            float boxY = startY - padY;

            // Draw single solid rectangle over touchscreen hitboxes
            C2D_DrawRectSolid(boxX, boxY, 0.9992f, boxW, boxH, C2D_Color32(0, 0, 0, 180));
        }

        for (size_t i = 0; i < debugLines.size(); i++) {
            float lx = 160.0f - (lineWidths[i] / 2.0f);
            float ly = startY + (float)i * lineSpacing;

            DrawTextBorderCardinal(&lineObjs[i], lx, ly, 0.9995f, scale, scale, 1.2f, C2D_Color32(0, 0, 0, 255));
            C2D_DrawText(&lineObjs[i], C2D_WithColor, lx, ly, 0.9998f, scale, scale, CWhite);
        }
    }
}

void PlayState::drawHitboxOverlay() {
    if (!ClientPrefs::hitboxEnabled || ClientPrefs::hitboxMode == 2) return;

    for (int i = 0; i < 4; i++) {
        bool pressed = keyHeld[i];
        int alpha = 0;
        if (ClientPrefs::hitboxMode == 0) { // Siempre visible
            alpha = pressed ? (int)(255.0f * (ClientPrefs::hitboxAlphaTouch / 100.0f)) : (int)(255.0f * (ClientPrefs::hitboxAlphaNormal / 100.0f));
        } else if (ClientPrefs::hitboxMode == 1) { // Solo al tocar
            alpha = pressed ? (int)(255.0f * (ClientPrefs::hitboxAlphaTouch / 100.0f)) : 0;
        }

        if (alpha <= 0) continue;

        u8 r = 0, g = 0, b = 0;
        if (i == 0) { r = 0x7E; g = 0x6A; b = 0xB5; } // Left
        else if (i == 1) { r = 0x00; g = 0xFF; b = 0xFF; } // Down
        else if (i == 2) { r = 0x12; g = 0xFA; b = 0x05; } // Up
        else if (i == 3) { r = 0xF9; g = 0x39; b = 0x3F; } // Right

        u32 col = C2D_Color32(r, g, b, alpha);
        float x = i * 80.0f;

        if (ClientPrefs::hitboxStyle == 0) { // Completa
            C2D_DrawRectSolid(x, 0.0f, 0.999f, 80.0f, 240.0f, col);
        } else { // Extremos superiores e inferiores
            C2D_DrawRectSolid(x, 0.0f, 0.999f, 80.0f, 15.0f, col);
            C2D_DrawRectSolid(x, 240.0f - 15.0f, 0.999f, 80.0f, 15.0f, col);
        }
    }
}


void PlayState::moveChar(int lane, Character* c, bool altAnim) {
    if (!c) return;
    if (c->isExternalAnim && !c->animFinished) return;
    static const std::string dirs[] = {"LEFT", "DOWN", "UP", "RIGHT"};
    std::string anim = "sing" + dirs[lane];
    if (altAnim && c->hasAnimation(anim + "-alt")) anim += "-alt";
    c->playAnim(anim, true);
    c->holdTimer = 0;
}

void PlayState::addDebugMessage(const std::string& text) {
    DebugLog log;
    log.text = text;
    log.timer = 5.0f;
    debugLogs.push_back(log);
    if (debugLogs.size() > 10) debugLogs.erase(debugLogs.begin());
}



void PlayState::stepHit(int step) {
    LuaManager::get().callFunction("onStepHit", {std::to_string(step)});
}

void PlayState::beatHit(int beat) {
    iconBump = 1.2f;

    if (camZooming && ClientPrefs::camZooms && camZoom < 1.35f && camZoomingFrequency > 0 && (beat % camZoomingFrequency == 0)) {
        camZoom += 0.015f * camZoomingMult;
        hudZoom += 0.030f * camZoomingMult;
    }

    if (gf && gf->danceEveryNumBeats > 0 && (beat % (gfSpeed * gf->danceEveryNumBeats) == 0)) {
        gf->dance();
    }
    if (dad && dad->danceEveryNumBeats > 0 && (beat % dad->danceEveryNumBeats == 0)) dad->dance();
    if (bf && bf->danceEveryNumBeats > 0 && (beat % bf->danceEveryNumBeats == 0)) bf->dance();

    if (currentStage) currentStage->onBeatHit(beat);
    LuaManager::get().callFunction("onBeatHit", {std::to_string(beat)});
}

void PlayState::endSong() {
    SongInfo info = WeekData::findSongInfo(curSong);

    if (!ClientPrefs::botPlay) {
        if (isStoryMode && curSongIdx + 1 >= (int)weekData.songs.size()) {
            Achievements::unlockAchievement(weekData.fileName);
        }
    }

    if (isStoryMode) {
        campaignScore += score;
        campaignSicks += sicks;
        campaignGoods += goods;
        campaignBads += bads;
        campaignShits += shits;
        campaignMisses += misses;
        campaignTotalNotes += (int)totalNotesHit + misses;
        if (maxCombo > campaignMaxCombo) {
            campaignMaxCombo = maxCombo;
        }
    }

    MusicBeatState* nextState = nullptr;
    if (isStoryMode && curSongIdx + 1 < (int)weekData.songs.size()) {
        PlayState::blueBalls = 0;
        nextState = new PlayState(weekData, curSongIdx + 1, currentDifficulty);
    } else {
        std::string resName = isStoryMode ? (weekData.fileName.empty() ? weekData.weekName : weekData.fileName) : curSong;
        int resTotalNotes = isStoryMode ? campaignTotalNotes : ((int)totalNotesHit + misses);
        int resMaxCombo   = isStoryMode ? campaignMaxCombo   : maxCombo;
        int resSicks      = isStoryMode ? campaignSicks      : sicks;
        int resGoods      = isStoryMode ? campaignGoods      : goods;
        int resBads       = isStoryMode ? campaignBads       : bads;
        int resShits      = isStoryMode ? campaignShits      : shits;
        int resMisses     = isStoryMode ? campaignMisses     : misses;
        long long resScore= isStoryMode ? campaignScore      : score;

        nextState = new ResultState(isStoryMode, false, resName, currentDifficulty, resTotalNotes, resMaxCombo, resSicks, resGoods, resBads, resShits, resMisses, resScore);
    }

    if (!info.outroVideo.empty()) {
        switchState(new VideoState(info.outroVideo, nextState));
    } else {
        switchState(nextState);
    }
}



void PlayState::focusCamera(bool isPlayer) {
    if (camFollowLocked) {
        camFollowX = lockedCamX;
        camFollowY = lockedCamY;
        return;
    }
    if (!currentStage) return;
    Character* c = isPlayer ? bf : dad;
    if (!c) return;

    if (isPlayer) {
        camFollowX = c->x + 150.0f + c->camOffsetX + currentStage->bfCamX;
        camFollowY = c->y + 150.0f + c->camOffsetY + currentStage->bfCamY;
    } else {
        camFollowX = c->x + 150.0f + c->camOffsetX + currentStage->dadCamX;
        camFollowY = c->y + 150.0f + c->camOffsetY + currentStage->dadCamY;
    }
}


void PlayState::exitState() {
    if (deadBF) {
        delete deadBF;
        deadBF = nullptr;
    }
    stopVideo();
    aptSetHomeAllowed(true); // Ensure Home button is re-enabled if a Lua script disabled it
    ShaderManager::get().cleanup(); // Free all render targets and active shaders from L-RAM/VRAM

    // Stop the async background thread FIRST to prevent deadlocks during teardown.
    // The thread accesses Character objects and texture data — must not run concurrently.
    AsyncAssetManager::get().suspend();

    if (noteSheet && !SpritesheetCache::get().contains(noteSheet)) {
        C2D_SpriteSheetFree(noteSheet);
    }
    noteSheet = nullptr;

    if (ratingSheet && !SpritesheetCache::get().contains(ratingSheet)) {
        C2D_SpriteSheetFree(ratingSheet);
    }
    ratingSheet = nullptr;
    for (auto& pair : customNoteSheets) {
        C2D_SpriteSheet sheet = pair.second;
        if (sheet && !SpritesheetCache::get().contains(sheet)) {
            C2D_SpriteSheetFree(sheet);
        }
    }
    customNoteSheets.clear();

    for (auto& pair : customNoteImages) {
        C2D_Image& img = pair.second;
        if (img.tex) {
            if (!SpritesheetCache::get().containsRawTex(img.tex)) {
                if (img.tex->data) {
                    linearFree(img.tex->data);
                    img.tex->data = nullptr;
                }
                C3D_TexDelete(img.tex);
                delete img.tex;
            }
        }
        if (img.subtex) {
            if (!SpritesheetCache::get().containsRawSub(img.subtex)) {
                delete img.subtex;
            }
        }
    }
    customNoteImages.clear();
    customNoteSubtexs.clear();
    customNoteSubtexFrames.clear();
    customNoteIsSingleSprite.clear();

    for (auto& t : luaTexts) {
        if (t.buf) C2D_TextBufDelete(t.buf);
    }
    luaTexts.clear();
    luaTextIndices.clear();

    LuaManager::get().clearAllSprites();
    luaSprites.clear();
    luaSpriteIndices.clear();
    activeTweens.clear();

    LuaManager::get().close();
    PlayState::instance = nullptr;

    noteSheet = nullptr;
    countdownSheet = nullptr;
    ratingSheet = nullptr;

    for (auto& pair : healthIconCache) {
        HealthIconData& ic = pair.second;
        if (ic.sheet) {
            C2D_SpriteSheetFree(ic.sheet);
            ic.sheet = nullptr;
        } else if (ic.loaded && ic.vramData) {
            ic.tex.data = nullptr;
            C3D_TexDelete(&ic.tex);
            if (addrIsVRAM(ic.vramData)) vramFree(ic.vramData);
            else linearFree(ic.vramData);
            ic.vramData = nullptr;
        }
    }
    healthIconCache.clear();
    iconBf = HealthIconData();
    iconDad = HealthIconData();
    bf = nullptr;
    dad = nullptr;
    gf = nullptr;

    // clearAll deletes Character objects (their destructors decrement charTextureCache refs).
    // Must happen BEFORE SpritesheetCache::clear() which wipes the spritesheet memory.
    AsyncAssetManager::get().clearAll();

    // Now that all characters and sprites are gone, clear the shared texture pools.
    SpritesheetCache::get().clear();

    if (currentStage) { delete currentStage; currentStage = nullptr; }
    if (vcrFontBuf) { C2D_TextBufDelete(vcrFontBuf); vcrFontBuf = nullptr; }
    if (botplayTextBuf) {
        C2D_TextBufDelete(botplayTextBuf);
        botplayTextBuf = nullptr;
    }
    if (timeTextBuf) {
        C2D_TextBufDelete(timeTextBuf);
        timeTextBuf = nullptr;
    }
    if (pauseSubState) {
        delete pauseSubState;
        pauseSubState = nullptr;
    }
    PauseSubState::freeNesAudio();
    if (lyricsTextBuf) { C2D_TextBufDelete(lyricsTextBuf); lyricsTextBuf = nullptr; }
    if (debugTextBuf) {
        C2D_TextBufDelete(debugTextBuf);
        debugTextBuf = nullptr;
    }
    if (lazyBGSheet) C2D_SpriteSheetFree(lazyBGSheet);

    if (lazyIsRaw) {
        if (lazyRawTex) {
            C3D_TexDelete(lazyRawTex);
            delete lazyRawTex;
        }
        if (lazyRawSub) delete lazyRawSub;
    }
    lazyRawTex = nullptr;
    lazyRawSub = nullptr;
    lazyIsRaw = false;

    // AudioEngine teardown goes last — after all texture/sprite/character memory is freed.
    // Calling it earlier risks race conditions if any destructor touches audio state.
    AudioEngine::exit();
    AudioEngine::freeCountdownSounds();

    // Resume background asset loading for the next state (e.g. FreeplayState / StoryMenuState)
    AsyncAssetManager::get().resume();
}




void PlayState::drawLuaSpritesForCamera(const std::string& camera, bool front, float shakeX, float shakeY) {
    int camType = 2; // default camOther / other
    float camDepth3D = camOther3DDepth;
    if (camera == "camGame" || camera == "game") {
        camType = 0;
        camDepth3D = camGame3DDepth;
    } else if (camera == "camHUD" || camera == "hud") {
        camType = 1;
        camDepth3D = camHUD3DDepth;
    }

    std::vector<StageSprite*> sortedSprites;
    for (auto& ls : luaSprites) {
        if (ls.camera != camera || ls.front != front) continue;
        if (!ls.visible || ls.alpha <= 0.001f) continue;
        if (!ls.isGraphic && !ls.img.tex && !(ls.isSpritemap && ls.spritemapAnim && ls.spritemapAnim->smTex)) continue;
        sortedSprites.push_back(&ls);
    }

    std::sort(sortedSprites.begin(), sortedSprites.end(), [](StageSprite* a, StageSprite* b) {
        return a->zOrder < b->zOrder;
    });

    for (auto* lsPtr : sortedSprites) {
        drawSingleLuaSprite(*lsPtr, camType, camDepth3D, shakeX, shakeY);
    }
}

void PlayState::drawSingleLuaSprite(StageSprite& ls, int camType, float camDepth3D, float shakeX, float shakeY) {
    if (!ls.visible || ls.alpha <= 0.001f) return;
    if (!ls.isGraphic && !ls.img.tex && !(ls.isSpritemap && ls.spritemapAnim && ls.spritemapAnim->smTex)) return;

    float screenScale = 240.0f / 720.0f;
    C2D_Image useImg = ls.img;
    bool frameRotated = false;

    const Frame* curFrame = nullptr;
    if (ls.forcedFrameIdx >= 0 && ls.forcedFrameIdx < (int)ls.frames.size()) {
        curFrame = &ls.frames[ls.forcedFrameIdx];
    } else if (ls.animated && ls.currentAnim && !ls.currentAnim->indices.empty()) {
        int animFrame = (int)ls.curFrame;
        if (animFrame < 0) animFrame = 0;
        if (animFrame >= (int)ls.currentAnim->indices.size())
            animFrame = (int)ls.currentAnim->indices.size() - 1;
        int frameIdx = ls.currentAnim->indices[animFrame];
        if (frameIdx >= 0 && frameIdx < (int)ls.frames.size()) {
            curFrame = &ls.frames[frameIdx];
        }
    }

    if (curFrame) {
        if (curFrame->tex) useImg.tex = curFrame->tex;
        useImg.subtex = &curFrame->uv;
        frameRotated = curFrame->rotated;
    }

    float currentZoom = 1.0f;
    float finalX = 0, finalY = 0;
    float offset3D = get3DOffset(ls.depth3D + camDepth3D);

    if (camType == 0) {
        currentZoom = camZoom;
        finalX = (ls.x - (camX * ls.scrollX)) * currentZoom * screenScale + (ScreenWidthTop / 2.0f);
        finalY = (ls.y - (camY * ls.scrollY)) * currentZoom * screenScale + (ScreenHeight / 2.0f);
    } else if (camType == 1) {
        currentZoom = hudZoom;
        float centerXT = ScreenWidthTop / 2.0f;
        float centerYT = ScreenHeight / 2.0f;
        finalX = centerXT + (ls.x - centerXT) * currentZoom;
        finalY = centerYT + (ls.y - centerYT) * currentZoom;
    } else {
        finalX = ls.x;
        finalY = ls.y;
    }

    finalX += shakeX + offset3D;
    finalY += shakeY;

    float absScaleX = fabsf(ls.scaleX * currentZoom);
    float absScaleY = fabsf(ls.scaleY * currentZoom);
    if (camType == 0) {
        absScaleX *= screenScale;
        absScaleY *= screenScale;
    }
    float drawScaleX = ls.flipX ? -absScaleX : absScaleX;
    float drawScaleY = ls.flipY ? -absScaleY : absScaleY;

    float depth = ls.front ? 0.52f : 0.11f;
    if (ls.depth >= 0.0f) depth = ls.depth;
    if (camType == 1 && ls.depth < 0.0f) depth += 0.4f;
    else if (camType == 2 && ls.depth < 0.0f) depth += 0.47f;

    float finalAlpha = ls.alpha;
    if (camType == 0) finalAlpha *= camAlpha;
    else if (camType == 1) finalAlpha *= hudAlpha;
    if (finalAlpha <= 0.001f) return;

    if (ls.isGraphic) {
        float w = ls.graphicWidth * drawScaleX;
        float h = ls.graphicHeight * drawScaleY;

        u32 color = ls.graphicColor;
        if (finalAlpha < 1.0f) {
            u8 r = color & 0xFF;
            u8 g = (color >> 8) & 0xFF;
            u8 b = (color >> 16) & 0xFF;
            u8 a = (color >> 24) & 0xFF;
            a = (u8)(a * finalAlpha);
            color = C2D_Color32(r, g, b, a);
        }
        C2D_DrawRectSolid(finalX, finalY, depth, w, h, color);
        return;
    }

    if (ls.isSpritemap && ls.spritemapAnim) {
        float baseScale = (camType == 0) ? (currentZoom * screenScale) : currentZoom;
        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        if (finalAlpha < 1.0f) {
            C2D_AlphaImageTint(&tint, finalAlpha);
            tintPtr = &tint;
        }
        float prevAlpha = ls.alpha;
        ls.alpha = finalAlpha;
        ls.drawSpritemap(finalX, finalY, depth, baseScale, baseScale, tintPtr);
        ls.alpha = prevAlpha;
        return;
    }

    if (!useImg.tex) return;

    C2D_ImageTint* tintPtr = nullptr;
    C2D_ImageTint tint;
    if (ls.graphicColor != 0xFFFFFFFF) {
        u8 r = ls.graphicColor & 0xFF;
        u8 g = (ls.graphicColor >> 8) & 0xFF;
        u8 b = (ls.graphicColor >> 16) & 0xFF;
        u8 a = (u8)(((ls.graphicColor >> 24) & 0xFF) * finalAlpha);
        C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, a), 1.0f);
        tintPtr = &tint;
    } else if (finalAlpha < 1.0f) {
        C2D_AlphaImageTint(&tint, finalAlpha);
        tintPtr = &tint;
    }

    float drawX = finalX;
    float drawY = finalY;
    float baseScaleUnit = (camType == 0) ? (screenScale * currentZoom) : currentZoom;

    if (curFrame) {
        float originX = curFrame->frameW / 2.0f;
        float originY = curFrame->frameH / 2.0f;
        drawX += originX * (1.0f - ls.scaleX) * baseScaleUnit;
        drawY += originY * (1.0f - ls.scaleY) * baseScaleUnit;

        float frameX = curFrame->frameX;
        float frameY = curFrame->frameY;
        float animOffX = ls.currentAnim ? ls.currentAnim->offsetX : 0.0f;
        float animOffY = ls.currentAnim ? ls.currentAnim->offsetY : 0.0f;
        if (ls.flipX) {
            drawX += (curFrame->frameW + frameX) * absScaleX;
        } else {
            drawX -= frameX * absScaleX;
        }
        drawX -= animOffX * baseScaleUnit;
        if (ls.flipY) {
            drawY += (curFrame->frameH + frameY) * absScaleY;
        } else {
            drawY -= frameY * absScaleY;
        }
        drawY -= animOffY * baseScaleUnit;
    }
    drawX -= ls.offsetX * baseScaleUnit;
    drawY -= ls.offsetY * baseScaleUnit;

    static Tex3DS_SubTexture defaultSubtex;
    if (useImg.subtex == nullptr) {
        defaultSubtex.width = useImg.tex ? useImg.tex->width : 0;
        defaultSubtex.height = useImg.tex ? useImg.tex->height : 0;
        defaultSubtex.left = 0.0f;
        defaultSubtex.top = 0.0f;
        defaultSubtex.right = 1.0f;
        defaultSubtex.bottom = 1.0f;
        useImg.subtex = &defaultSubtex;
    }

    float w = (float)useImg.subtex->width;
    float h = (float)useImg.subtex->height;

    float imgW = frameRotated ? h : w;
    float imgH = frameRotated ? w : h;

    float scaleX = ls.flipX ? -absScaleX : absScaleX;
    float scaleY = ls.flipY ? -absScaleY : absScaleY;
    if (frameRotated) {
        scaleX = ls.flipY ? -absScaleX : absScaleX;
        scaleY = ls.flipX ? -absScaleY : absScaleY;
    }

    float centerX = drawX + (imgW * (ls.flipX ? -absScaleX : absScaleX)) / 2.0f;
    float centerY = drawY + (imgH * (ls.flipY ? -absScaleY : absScaleY)) / 2.0f;

    float angleRad = ls.angle * DEG_TO_RAD;
    if (frameRotated) {
        angleRad -= (3.14159265f / 2.0f);
    }

    if (ClientPrefs::frustumCulling && camZoom >= 0.2f) {
        float halfW = imgW * absScaleX * 0.5f;
        float halfH = imgH * absScaleY * 0.5f;
        float boundExtX = halfW;
        float boundExtY = halfH;
        if (angleRad != 0.0f) {
            float maxHalf = halfW > halfH ? halfW : halfH;
            boundExtX = maxHalf * 1.41421356f;
            boundExtY = boundExtX;
        }
        float screenMinX = -100.0f;
        float screenMaxX = (camType == 3 ? 420.0f : 500.0f);
        if (centerX + boundExtX < screenMinX || centerX - boundExtX > screenMaxX) return;
        if (centerY + boundExtY < -100.0f || centerY - boundExtY > 340.0f) return;
    }

    if (ls.angle != 0.0f || frameRotated || !legacyPositioning || ls.flipX || ls.flipY) {
        C2D_DrawImageAtRotated(useImg, centerX, centerY, depth, angleRad, tintPtr, scaleX, scaleY);
    } else {
        C2D_DrawImageAt(useImg, roundf(drawX), roundf(drawY), depth, tintPtr, scaleX, scaleY);
    }
}

void PlayState::applyCharacterSwap(const std::string& charType, const std::string& charName, Character* newChar) {
    if (!newChar) return;

    if (newChar->curCharacterName.empty()) {
        newChar->curCharacterName = charName;
    }

    std::string type = charType;
    std::transform(type.begin(), type.end(), type.begin(), ::tolower);

    if (type == "dad" || type == "0" || type == "opponent") {
        float oldStageX = currentStage ? currentStage->dadX : 0.0f;
        float oldStageY = currentStage ? currentStage->dadY : 0.0f;
        float oldSpawnX = dad ? (dad->baseX + oldStageX) : 0.0f;
        float oldSpawnY = dad ? (dad->baseY + oldStageY) : 0.0f;
        float offsetX = dad ? (dad->x - oldSpawnX) : 0.0f;
        float offsetY = dad ? (dad->y - oldSpawnY) : 0.0f;
        bool oldVisible = dad ? dad->visible : true;
        float oldAlpha = dad ? dad->alpha : 1.0f;
        float oldAngle = dad ? dad->angle : 0.0f;
        float oldDepth3D = dad ? dad->depth3D : 0.0f;

        newChar->isPlayer = false;
        dad = newChar;
        dad->x = dad->baseX + offsetX + oldStageX;
        dad->y = dad->baseY + offsetY + oldStageY;
        dad->visible = oldVisible;
        dad->alpha = oldAlpha;
        dad->angle = oldAngle;
        dad->depth3D = oldDepth3D;

        AsyncAssetManager::get().suspend();
        loadHealthIcon(iconDad, dad->healthIcon);
        AsyncAssetManager::get().resume();

        LuaManager::get().setVar("dadName", dad->curCharacterName);
        newChar->dance(true);
    } else if (type == "bf" || type == "boyfriend" || type == "1" || type == "player") {
        float oldSpawnX = bf ? (bf->baseX + (currentStage ? currentStage->bfX : 0.0f)) : 0.0f;
        float oldSpawnY = bf ? (bf->baseY + (currentStage ? currentStage->bfY : 0.0f)) : 0.0f;
        float offsetX = bf ? (bf->x - oldSpawnX) : 0.0f;
        float offsetY = bf ? (bf->y - oldSpawnY) : 0.0f;
        bool oldVisible = bf ? bf->visible : true;
        float oldAlpha = bf ? bf->alpha : 1.0f;
        float oldAngle = bf ? bf->angle : 0.0f;
        float oldDepth3D = bf ? bf->depth3D : 0.0f;

        newChar->isPlayer = true;
        bf = newChar;
        bf->x = bf->baseX + offsetX; bf->y = bf->baseY + offsetY;
        if (currentStage) { bf->x += currentStage->bfX; bf->y += currentStage->bfY; }
        bf->visible = oldVisible;
        bf->alpha = oldAlpha;
        bf->angle = oldAngle;
        bf->depth3D = oldDepth3D;
        AsyncAssetManager::get().suspend();
        loadHealthIcon(iconBf, bf->healthIcon);
        AsyncAssetManager::get().resume();

        LuaManager::get().setVar("boyfriendName", bf->curCharacterName);
        newChar->dance(true);
    } else if (type == "gf" || type == "girlfriend" || type == "2") {
        float oldSpawnX = gf ? (gf->baseX + (currentStage ? currentStage->gfX : 0.0f)) : 0.0f;
        float oldSpawnY = gf ? (gf->baseY + (currentStage ? currentStage->gfY : 0.0f)) : 0.0f;
        float offsetX = gf ? (gf->x - oldSpawnX) : 0.0f;
        float offsetY = gf ? (gf->y - oldSpawnY) : 0.0f;
        bool oldVisible = gf ? gf->visible : true;
        float oldAlpha = gf ? gf->alpha : 1.0f;
        float oldAngle = gf ? gf->angle : 0.0f;
        float oldDepth3D = gf ? gf->depth3D : 0.0f;

        newChar->isPlayer = false;
        gf = newChar;
        gf->x = gf->baseX + offsetX; gf->y = gf->baseY + offsetY;
        if (currentStage) { gf->x += currentStage->gfX; gf->y += currentStage->gfY; }
        gf->visible = oldVisible;
        gf->alpha = oldAlpha;
        gf->angle = oldAngle;
        gf->depth3D = oldDepth3D;

        LuaManager::get().setVar("gfName", gf->curCharacterName);
        newChar->dance(true);
    }

    // Schedule GPU-safe cleanup for next frame
    deferredClearUnused = true;
}

void PlayState::triggerEvent(const Event& event) {
    if (event.name == "Lyrics") {
        currentLyrics = event.value1;
        currentLyricsColor = C2D_Color32(255, 255, 255, 255); // Default
        currentLyricsSize = 0.7f; // Default

        if (!event.value2.empty()) {
            size_t comma = event.value2.find(',');
            std::string hexStr = event.value2;
            if (comma != std::string::npos) {
                hexStr = event.value2.substr(0, comma);
                currentLyricsSize = std::atof(event.value2.substr(comma + 1).c_str()) / 30.0f; // Scale rough guess for 3DS
            }
            currentLyricsColor = HexParser::parseStringToC2D(hexStr, C2D_Color32(255, 255, 255, 255));
        }

        std::string wrappedLyrics = wrapString(currentLyrics, currentLyricsSize, 300.0f);

        if (!wrappedLyrics.empty()) {
            if (!lyricsTextBuf) {
                lyricsTextBuf = C2D_TextBufNew(2048);
            }
            C2D_TextBufClear(lyricsTextBuf);
            C2D_TextFontParse(&lyricsTextObj, vcrFont, lyricsTextBuf, wrappedLyrics.c_str());
            C2D_TextOptimize(&lyricsTextObj);
        }
    }
    else if (event.name == "Set GF Speed") {
        int val = !event.value1.empty() ? std::atoi(event.value1.c_str()) : 1;
        gfSpeed = (val < 1) ? 1 : val;
    }
    else if (event.name == "Add Camera Zoom") {
        if (!event.value1.empty()) camZoom += std::atof(event.value1.c_str());
        if (!event.value2.empty()) hudZoom += std::atof(event.value2.c_str());
    }
    else if (event.name == "Change BPM") {
        float newBpm = std::atof(event.value1.c_str());
        if (newBpm > 0.0f) {
            Conductor::changeBPM(newBpm);
        }
    }
    else if (event.name == "Play Animation") {
        auto normalizeSlot = [](std::string s) -> std::string {
            std::transform(s.begin(), s.end(), s.begin(), ::tolower);
            if (s == "opponent" || s == "0" || s == "dad" || s.empty()) return "dad";
            if (s == "boyfriend" || s == "1" || s == "player" || s == "bf") return "bf";
            if (s == "girlfriend" || s == "2" || s == "gf") return "gf";
            return s;
        };
        std::string normTarget = normalizeSlot(event.value2);

        for (auto& swap : pendingSwaps) {
            if (normalizeSlot(swap.charType) == normTarget) {
                swap.pendingAnim = event.value1;
                swap.pendingAnimForce = true;
            }
        }

        Character* c = nullptr;
        if (normTarget == "bf") c = bf;
        else if (normTarget == "dad") c = dad;
        else if (normTarget == "gf") c = gf;

        if (c) {
            c->playAnim(event.value1, true);
            if (event.value1 != "idle" && event.value1 != "danceLeft" &&
                event.value1 != "danceRight" && event.value1 != "dance" &&
                event.value1.rfind("sing", 0) != 0) {
                c->specialAnim = true;
            }
        }
    }
    else if (event.name == "Screen Shake") {
        auto parseShake = [](const std::string& str, float& dur, float& inten) {
            size_t comma = str.find(',');
            if (comma != std::string::npos) {
                dur = std::atof(str.substr(0, comma).c_str());
                inten = std::atof(str.substr(comma + 1).c_str());
            }
        };
        parseShake(event.value1, camShakeTimer, camShakeIntensity);
        parseShake(event.value2, hudShakeTimer, hudShakeIntensity);
    }
    else if (event.name == "Change Scroll Speed") {
        if (!event.value1.empty()) SongParser::songSpeed = SongParser::originalSongSpeed * std::atof(event.value1.c_str());
        LuaManager::get().callFunction("onEvent", { event.name, event.value1, event.value2 });
    } else if (event.name == "Change Character") {

        std::string charType = event.value1;
        std::string newCharName = event.value2;

        auto slotsMatch = [](const std::string& type1, const std::string& type2) {
            auto normalize = [](std::string s) -> std::string {
                std::transform(s.begin(), s.end(), s.begin(), ::tolower);
                if (s == "opponent" || s == "0" || s == "dad") return "dad";
                if (s == "boyfriend" || s == "1" || s == "player" || s == "bf") return "bf";
                if (s == "girlfriend" || s == "2" || s == "gf") return "gf";
                return s;
            };
            return normalize(type1) == normalize(type2);
        };

        // Remove any existing pending swaps for this slot to prevent out-of-order overrides
        for (auto it = pendingSwaps.begin(); it != pendingSwaps.end(); ) {
            if (slotsMatch(it->charType, charType)) {
                it = pendingSwaps.erase(it);
            } else {
                ++it;
            }
        }

        std::transform(charType.begin(), charType.end(), charType.begin(), ::tolower);

        Character* newChar = AsyncAssetManager::get().getCharacter(newCharName);
        if (newChar) {
            // Already in cache — apply immediately (the common case with 10s lookahead)
            applyCharacterSwap(charType, newCharName, newChar);
        } else {
            // Not ready yet — request it and defer; applyCharacterSwap fires from update()
            // once the background thread finishes. No stutter, no SD contention.
            AsyncAssetManager::get().requestCharacter(newCharName);
            PendingCharSwap swap;
            swap.charType = charType;
            swap.charName = newCharName;
            pendingSwaps.push_back(swap);
        }

    } else if (event.name == "Camera Follow Pos") {
        std::string xStr = event.value1;
        std::string yStr = event.value2;
        xStr.erase(remove_if(xStr.begin(), xStr.end(), isspace), xStr.end());
        yStr.erase(remove_if(yStr.begin(), yStr.end(), isspace), yStr.end());

        if (xStr.empty() && yStr.empty()) {
            camFollowLocked = false;
            // Immediately focus camera on the active character
            bool isPlayer = false;
            if (curSection >= 0 && curSection < (int)songData.sections.size()) {
                isPlayer = songData.sections[curSection].mustHitSection;
            }
            focusCamera(isPlayer);
        } else {
            camFollowLocked = true;
            if (!xStr.empty()) lockedCamX = std::atof(xStr.c_str());
            if (!yStr.empty()) lockedCamY = std::atof(yStr.c_str());
            camFollowX = lockedCamX;
            camFollowY = lockedCamY;
        }
    }

    LuaManager::get().callFunction("onEvent", {event.name, event.value1, event.value2});
}

std::string PlayState::wrapString(const std::string& text, float scale, float maxWidth) {
    if (text.empty()) return "";

    std::string result = "";
    std::string line = "";
    std::string word = "";
    std::stringstream ss(text);

    // We'll use a temporary text object to measure widths
    C2D_TextBuf tempBuf = C2D_TextBufNew(text.length() + 32);

    while (ss >> word) {
        std::string testLine = line.empty() ? word : line + " " + word;

        C2D_Text tempText;
        C2D_TextFontParse(&tempText, vcrFont, tempBuf, testLine.c_str());
        float w = tempText.width * scale;

        if (w > maxWidth && !line.empty()) {
            result += line + "\n";
            line = word;
        } else {
            line = testLine;
        }
        C2D_TextBufClear(tempBuf);
    }
    result += line;

    C2D_TextBufDelete(tempBuf);
    return result;
}

void PlayState::tickCountdown() {
    countdownTick++;
    AudioEngine::playCountdownSound(countdownTick - 1);

    // Characters dance on countdown beats
    if (gf  && gf->danceEveryNumBeats > 0 && (countdownTick % (gfSpeed * gf->danceEveryNumBeats) == 0)) gf->dance();
    if (dad && dad->danceEveryNumBeats > 0 && (countdownTick % dad->danceEveryNumBeats == 0)) dad->dance();
    if (bf  && bf->danceEveryNumBeats > 0 && (countdownTick % bf->danceEveryNumBeats  == 0)) bf->dance();
    if (currentStage) currentStage->onBeatHit(countdownTick);

    if (countdownTick == 2) {
        currentCountdownFrame = "ready";
        countdownActive = true;
        countdownAlpha = 1.0f;
        countdownScale = 1.0f;
        countdownYOffset = 0.0f;
        countdownTimer = 0.0f;
    } else if (countdownTick == 3) {
        currentCountdownFrame = "set";
        countdownActive = true;
        countdownAlpha = 1.0f;
        countdownScale = 1.0f;
        countdownYOffset = 0.0f;
        countdownTimer = 0.0f;
    } else if (countdownTick == 4) {
        currentCountdownFrame = "go";
        countdownActive = true;
        countdownAlpha = 1.0f;
        countdownScale = 1.0f;
        countdownYOffset = 0.0f;
        countdownTimer = 0.0f;
    }
}

static void setupHealthIconSubtextures(HealthIconData& icon, float u0, float u1, float v0, float v1, u16 fullW, u16 fullH) {
    int iSize = (fullH > 0) ? std::max(1, (int)std::lround((float)fullW / (float)fullH)) : 1;
    u16 frameW = (u16)(fullW / iSize);
    float du = u1 - u0;
    float stepU = du / (float)iSize;

    icon.normalSub.width  = frameW;
    icon.normalSub.height = fullH;
    icon.normalSub.left   = u0;
    icon.normalSub.right  = u0 + stepU;
    icon.normalSub.top    = v0;
    icon.normalSub.bottom = v1;

    icon.losingSub.width  = frameW;
    icon.losingSub.height = fullH;
    icon.losingSub.left   = (iSize >= 2) ? (u0 + stepU) : u0;
    icon.losingSub.right  = (iSize >= 2) ? (u0 + stepU * 2.0f) : (u0 + stepU);
    icon.losingSub.top    = v0;
    icon.losingSub.bottom = v1;

    icon.hasWinning = (iSize >= 3);
    icon.winningSub = icon.normalSub;
    if (icon.hasWinning) {
        icon.winningSub.left  = u0 + stepU * 2.0f;
        icon.winningSub.right = u0 + stepU * 3.0f;
    }
}

void PlayState::loadHealthIcon(HealthIconData& icon, const std::string& name) {
    bool isPixel = (name.find("-pixel") != std::string::npos);
    if (!isPixel) {
        std::string resolvedPath = Paths::healthIcon(name);
        if (resolvedPath.find("-pixel") != std::string::npos) {
            isPixel = true;
        }
    }

    if (&icon == &iconBf) {
        iconP1Antialiasing = !isPixel;
    } else if (&icon == &iconDad) {
        iconP2Antialiasing = !isPixel;
    }

    if (icon.loaded && icon.iconName == name) return;
    auto itCache = healthIconCache.find(name);
    if (itCache != healthIconCache.end() && itCache->second.loaded) {
        icon = itCache->second;
        return;
    }

    // Clear any stale pointers from previous loads to prevent duplicate references and double-free crashes
    icon.sheet = nullptr;
    icon.vramData = nullptr;
    memset(&icon.tex, 0, sizeof(C3D_Tex));
    icon.loaded = false;
    icon.iconName = name;

    std::string path = Paths::healthIcon(name);
    bool isRawtex = (path.find(".rawtex") != std::string::npos);

    ImageData* preloaded = AsyncAssetManager::get().consumeHealthIcon(name);

    if (isRawtex) {
        void* vramBuf = nullptr;
        uint16_t w = 0, h = 0, ow = 0, oh = 0;

        if (preloaded) {
            vramBuf = preloaded->fileBuffer; // We stored the vram alloc here in AsyncAssetManager hack
            w = preloaded->rawWidth;
            h = preloaded->rawHeight;
            ow = preloaded->origWidth;
            oh = preloaded->origHeight;
            delete preloaded;
        } else {
            FILE* f = fopen(path.c_str(), "rb");
            if (!f) {
                printf("\x1b[14;1HWARN: Icon file not found: %s\x1b[K\n", name.c_str());
                return;
            }
            RawTexHeader header;
            if (fread(&header, sizeof(RawTexHeader), 1, f) != 1 || strncmp(header.magic, "RWTX", 4) != 0) {
                fclose(f);
                printf("\x1b[14;1HWARN: Invalid rawtex icon: %s\x1b[K\n", name.c_str());
                return;
            }

            size_t dataSize = (size_t)header.width * header.height * 4;
            vramBuf = linearAlloc(dataSize);
            if (!vramBuf) {
                fclose(f);
                printf("\x1b[14;1HWARN: Linear RAM Full for Icon: %s\x1b[K\n", name.c_str());
                return;
            }

            fread(vramBuf, dataSize, 1, f);
            fclose(f);

            w = header.width;
            h = header.height;
            ow = header.origW;
            oh = header.origH;
        }

        if (!C3D_TexInit(&icon.tex, w, h, GPU_RGBA8)) {
            if (addrIsVRAM(vramBuf)) vramFree(vramBuf);
            else linearFree(vramBuf);
            printf("\x1b[14;1HERROR: C3D_TexInit failed for Icon: %s\x1b[K\n", name.c_str());
            return;
        }

        // C3D_TexInit allocates a default linear buffer we don't need, free it to avoid leaks!
        if (icon.tex.data) {
            linearFree(icon.tex.data);
        }

        icon.tex.data = vramBuf;
        icon.vramData = vramBuf;

        setupHealthIconSubtextures(icon, 0.0f, (float)ow / w, 1.0f, 1.0f - ((float)oh / h), ow, oh);

        icon.loaded = true;
        GPU_TEXTURE_FILTER_PARAM filter = isPixel ? GPU_NEAREST : (ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexSetFilter(&icon.tex, filter, filter);
        healthIconCache[name] = icon;
    } else {
        C2D_SpriteSheet s = nullptr;
        if (preloaded && preloaded->sheet) {
            s = preloaded->sheet;
            preloaded->sheet = nullptr; // Take ownership
            delete preloaded;
        } else if (path.find(".png") == std::string::npos) {
            s = C2D_SpriteSheetLoad(path.c_str());
        }
        if (!s) {
            std::string pngPath = path;
            if (pngPath.find(".png") == std::string::npos) {
                size_t dot = pngPath.find_last_of('.');
                if (dot != std::string::npos) pngPath = pngPath.substr(0, dot) + ".png";
            }
            C3D_Tex* tex = nullptr;
            Tex3DS_SubTexture* sub = nullptr;
            if (TextureLoader::loadPng(pngPath, &tex, &sub)) {
                icon.tex = *tex;
                icon.vramData = tex->data;
                delete tex;

                setupHealthIconSubtextures(icon, 0.0f, sub->right, 1.0f, sub->bottom, sub->width, sub->height);

                delete sub;

                icon.loaded = true;
                GPU_TEXTURE_FILTER_PARAM filter = isPixel ? GPU_NEAREST : (ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);
                C3D_TexSetFilter(&icon.tex, filter, filter);
                healthIconCache[name] = icon;
                return;
            }

            printf("\x1b[14;1HWARN: Icon not found: %s\x1b[K\n", name.c_str());
            return;
        }
        icon.sheet = s;
        C2D_Image img = C2D_SpriteSheetGetImage(s, 0);
        if (img.subtex == nullptr) {
            return;
        }
        icon.sheet = s;
        icon.tex   = *img.tex;

        setupHealthIconSubtextures(icon, img.subtex->left, img.subtex->right, img.subtex->top, img.subtex->bottom, img.subtex->width, img.subtex->height);

        icon.loaded = true;
        GPU_TEXTURE_FILTER_PARAM filter = isPixel ? GPU_NEAREST : (ClientPrefs::globalAntialiasing ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexSetFilter(&icon.tex, filter, filter);
        healthIconCache[name] = icon;
    }
}

void PlayState::startVideo(const std::string& name, bool inFrontOfHUD, bool loop) {
    stopVideo();
    inGameVideo = new InGameVideoPlayer(name, inFrontOfHUD, loop);
}

void PlayState::stopVideo() {
    if (inGameVideo) {
        delete inGameVideo;
        inGameVideo = nullptr;
    }
}
