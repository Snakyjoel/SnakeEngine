#pragma once
#include <string>
#include <vector>
#include <memory>
#include <citro2d.h>
#include "../backend/SpritesheetCache.hpp"
#include "../backend/savedata/ClientPrefs.hpp"
#include "CppAnimate.hpp"
#include <map>

struct StageSprite {
    std::string name;
    C2D_SpriteSheet sheet = nullptr;
    C2D_Image img = {nullptr, nullptr};
    float x = 0.0f;
    float y = 0.0f;
    float scrollX = 1.0f;
    float scrollY = 1.0f;
    float scale = 1.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    bool front = false;
    float alpha = 1.0f;
    bool visible = true;
    float angle = 0.0f;
    bool flipX = false;
    bool flipY = false;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    int forcedFrameIdx = -1;
    std::string camera = "camGame";
    void* vramData = nullptr;
    bool isGraphic = false;
    u32 graphicColor = 0xFFFFFFFF;
    float graphicWidth = 0.0f;
    float graphicHeight = 0.0f;
    bool antialiasing = true;
    int zOrder = 0;
    int layerSlot = 0;
    int qualityFilters = 3;
    int danceEvery = 0;
    bool danced = false;
    std::string firstAnimation;
    float depth = -1.0f;
    float depth3D = 0.0f;

    // Animation support
    bool animated = false;
    bool isSpritemap = false;
    std::shared_ptr<CppAnimate> spritemapAnim;
    std::vector<Frame> frames;
    std::map<std::string, Animation> animations;
    Animation* currentAnim = nullptr;
    float curFrame = 0;
    float frameTimer = 0;
    bool animFinished = false;
    bool animReversed = false;
    
    // External Anim Support
    bool isExternalAnim = false;
    std::vector<Frame> externalFrames;
    Animation externalAnimData;

    void update(float dt) {
        if (isSpritemap && spritemapAnim) {
            spritemapAnim->update(dt);
            animFinished = spritemapAnim->animFinished;
            return;
        }
        if (!animated || !currentAnim || currentAnim->indices.empty() || animFinished) return;
        int totalFrames = (int)currentAnim->indices.size();
        frameTimer += dt * currentAnim->fps;
        while (frameTimer >= 1.0f && !animFinished) {
            frameTimer -= 1.0f;
            if (animReversed) {
                curFrame--;
                if (curFrame < 0.0f) {
                    if (currentAnim->loop) {
                        curFrame = (float)(totalFrames - 1);
                    } else {
                        curFrame = 0.0f;
                        animFinished = true;
                        frameTimer = 0.0f;
                    }
                }
            } else {
                curFrame++;
                if (curFrame >= (float)totalFrames) {
                    if (currentAnim->loop) {
                        curFrame = 0.0f;
                    } else {
                        curFrame = (float)(totalFrames - 1);
                        animFinished = true;
                        frameTimer = 0.0f;
                    }
                }
            }
        }
    }

    bool loadSpritemap(const std::string& imgName);
    void drawSpritemap(float drawX, float drawY, float depth, float baseScaleX, float baseScaleY, C2D_ImageTint* tintPtr = nullptr);

    void playAnim(const std::string& animName, bool force = false, bool reversed = false, int startFrame = 0) {
        if (isSpritemap && spritemapAnim) {
            if (spritemapAnim->hasAnim(animName)) {
                isExternalAnim = false;
                auto it = animations.find(animName);
                currentAnim = (it != animations.end()) ? &it->second : nullptr;
                spritemapAnim->play(animName, force, startFrame, reversed);
                animFinished = spritemapAnim->animFinished;
            }
            return;
        }
        if (!force && currentAnim && currentAnim->name == animName && !animFinished) return;
        auto it = animations.find(animName);
        if (it != animations.end()) {
            isExternalAnim = false;
            currentAnim = &it->second;
            animReversed = reversed;
            int totalFrames = (int)currentAnim->indices.size();
            if (totalFrames <= 0) {
                curFrame = 0.0f;
            } else if (reversed && startFrame <= 0) {
                curFrame = (float)(totalFrames - 1);
            } else if (startFrame < 0) {
                curFrame = 0.0f;
            } else if (startFrame >= totalFrames) {
                curFrame = (float)(totalFrames - 1);
            } else {
                curFrame = (float)startFrame;
            }
            frameTimer = 0.0f;
            animFinished = false;
        }
    }

    void playAnimFES(const std::string& path, const std::string& animName, int fps, bool loop, float offsetX, float offsetY) {
        auto* cs = SpritesheetCache::get().load(path);
        if (!cs) return;

        GPU_TEXTURE_FILTER_PARAM filter = (antialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
        if (cs->sheet) {
            size_t count = C2D_SpriteSheetCount(cs->sheet);
            for (size_t i = 0; i < count; i++) {
                C2D_Image im = C2D_SpriteSheetGetImage(cs->sheet, i);
                if (im.tex) C3D_TexSetFilter(im.tex, filter, filter);
            }
        }
        if (cs->rawTex) C3D_TexSetFilter(cs->rawTex, filter, filter);
        for (auto& ef : cs->frames) {
            if (ef.tex) C3D_TexSetFilter(ef.tex, filter, filter);
        }

        isExternalAnim = true;
        externalFrames = cs->frames;

        externalAnimData.name = "FES_" + animName;
        externalAnimData.prefix = animName;
        externalAnimData.fps = fps;
        externalAnimData.loop = loop;
        externalAnimData.offsetX = offsetX;
        externalAnimData.offsetY = offsetY;
        externalAnimData.indices.clear();

        for (int i = 0; i < (int)externalFrames.size(); i++) {
            if (externalFrames[i].name.find(animName) == 0) {
                externalAnimData.indices.push_back(i);
            }
        }

        if (externalAnimData.indices.empty()) {
            printf("\x1b[17;1HFES ERROR: Anim '%s' not found in external XML!\x1b[K\n", animName.c_str());
        } else {
            currentAnim = &externalAnimData;
            animReversed = false;
            curFrame = 0.0f;
            frameTimer = 0.0f;
            animFinished = false;
        }
    }
};

class Stage {
public:
    Stage(const std::string& path);
    ~Stage();

    void loadFromJson(const std::string& path);
    void update(float dt);
    void onBeatHit(int beat);
    void draw(float camX, float camY, float camZoom, bool frontLayer, float shakeX = 0, float shakeY = 0);
    void drawLayer(float camX, float camY, float camZoom, int layerSlot, float shakeX = 0, float shakeY = 0);



    float defaultZoom = 1.05f;
    float cameraSpeed = 1.0f;

    float bfX = 770.0f;
    float bfY = 100.0f;
    float dadX = 100.0f;
    float dadY = 100.0f;
    float gfX = 400.0f;
    float gfY = 130.0f;

    // Stage-specific camera offsets
    float bfCamX = 0.0f;
    float bfCamY = 0.0f;
    float dadCamX = 0.0f;
    float dadCamY = 0.0f;
    float gfCamX = 0.0f;
    float gfCamY = 0.0f;

    // Visibility flags
    bool hideGirlfriend = false;
    bool hideOpponent = false;
    bool hideBoyfriend = false;
    bool isPixelStage = false;

    std::vector<StageSprite> sprites;
};
