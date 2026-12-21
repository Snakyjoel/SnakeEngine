#include "Stage.hpp"
#include "../states/PlayState.hpp"
#include <jansson.h>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <cctype>
#include <algorithm>

static float getJsonFloat(json_t* obj, const char* key, float defaultValue) {
    json_t* val = json_object_get(obj, key);
    if (json_is_number(val)) return (float)json_number_value(val);
    return defaultValue;
}

static int getJsonInt(json_t* obj, const char* key, int defaultValue) {
    json_t* val = json_object_get(obj, key);
    if (json_is_integer(val)) return (int)json_integer_value(val);
    if (json_is_number(val)) return (int)std::round(json_number_value(val));
    return defaultValue;
}

static bool getJsonBool(json_t* obj, const char* key, bool defaultValue) {
    json_t* val = json_object_get(obj, key);
    if (json_is_boolean(val)) return json_boolean_value(val);
    return defaultValue;
}

static std::string getJsonString(json_t* obj, const char* key, const std::string& defaultValue) {
    json_t* val = json_object_get(obj, key);
    if (json_is_string(val)) return json_string_value(val);
    return defaultValue;
}

static u32 parseHexColorRGB(const std::string& hexStr, u32 defaultRgb = 0xFFFFFF) {
    if (hexStr.empty()) return defaultRgb;
    const char* p = hexStr.c_str();
    if (*p == '#') p++;
    else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    char* end = nullptr;
    unsigned long v = std::strtoul(p, &end, 16);
    if (end == p) return defaultRgb;
    return (u32)(v & 0xFFFFFF);
}

bool StageSprite::loadSpritemap(const std::string& imgName) {
    if (imgName.empty()) return false;
    std::string animJsonPath = Paths::getPath("Animation.json", "images/" + imgName);
    std::string atlasJsonPath = Paths::getPath("spritemap1.json", "images/" + imgName);
    std::string smTexPath = Paths::getPath("spritemap1.t3x", "images/" + imgName);
    if (animJsonPath.empty() || atlasJsonPath.empty() || smTexPath.empty() ||
        !Paths::fileExists(animJsonPath) || !Paths::fileExists(atlasJsonPath) || !Paths::fileExists(smTexPath)) {
        return false;
    }
    auto animPtr = std::make_shared<CppAnimate>();
    if (!animPtr->loadSpritemap(smTexPath, atlasJsonPath, animJsonPath)) return false;
    animPtr->antialiasing = (antialiasing && ClientPrefs::globalAntialiasing);
    isSpritemap = true;
    spritemapAnim = animPtr;
    return true;
}

void StageSprite::drawSpritemap(float drawX, float drawY, float depth, float baseScaleX, float baseScaleY, C2D_ImageTint* tintPtr) {
    if (!isSpritemap || !spritemapAnim) return;
    spritemapAnim->scaleX = scaleX;
    spritemapAnim->scaleY = scaleY;
    spritemapAnim->flipX = flipX;
    spritemapAnim->flipY = flipY;
    spritemapAnim->alpha = alpha;
    spritemapAnim->angle = angle;
    spritemapAnim->antialiasing = (antialiasing && ClientPrefs::globalAntialiasing);
    float offX = currentAnim ? currentAnim->offsetX : 0.0f;
    float offY = currentAnim ? currentAnim->offsetY : 0.0f;
    spritemapAnim->extraOffsetX = -offX * baseScaleX * scaleX;
    spritemapAnim->extraOffsetY = -offY * baseScaleY * scaleY;
    spritemapAnim->draw(drawX, drawY, depth, baseScaleX, baseScaleY, tintPtr);
}

Stage::Stage(const std::string& path) {
    loadFromJson(path);
}

Stage::~Stage() {
    // Textures are owned by SpritesheetCache — do NOT free them here.
    sprites.clear();
}

void Stage::loadFromJson(const std::string& path) {
    json_t* root = nullptr;
    json_error_t error;

    if (!Paths::fileExists(path)) {
        loadFromJson(Paths::stageJson("StageTest"));
        return;
    }

    root = json_load_file(path.c_str(), 0, &error);
    if (!root) return;

    defaultZoom = getJsonFloat(root, "defaultZoom", defaultZoom);
    cameraSpeed = getJsonFloat(root, "camera_speed", cameraSpeed);

    // Coord parsing helper
    auto parseCoords = [&](const char* key, float& rx, float& ry) -> bool {
        json_t* arr = json_object_get(root, key);
        if (json_is_array(arr) && json_array_size(arr) >= 2) {
            rx = (float)json_number_value(json_array_get(arr, 0));
            ry = (float)json_number_value(json_array_get(arr, 1));
            return true;
        }
        return false;
    };

    parseCoords("boyfriend", bfX, bfY);
    parseCoords("opponent", dadX, dadY);
    parseCoords("girlfriend", gfX, gfY);

    if (!parseCoords("camera_boyfriend", bfCamX, bfCamY)) parseCoords("boyfriend_camera", bfCamX, bfCamY);
    if (!parseCoords("camera_opponent", dadCamX, dadCamY)) parseCoords("opponent_camera", dadCamX, dadCamY);
    if (!parseCoords("camera_girlfriend", gfCamX, gfCamY)) parseCoords("girlfriend_camera", gfCamX, gfCamY);

    hideGirlfriend = getJsonBool(root, "hide_girlfriend", hideGirlfriend);
    hideOpponent = getJsonBool(root, "hide_opponent", hideOpponent);
    hideBoyfriend = getJsonBool(root, "hide_boyfriend", hideBoyfriend);
    isPixelStage = getJsonBool(root, "isPixelStage", isPixelStage);

    json_t* jObjects = json_object_get(root, "objects");
    if (json_is_array(jObjects)) {
        int currentLayer = 0;
        size_t index;
        json_t* val;
        json_array_foreach(jObjects, index, val) {
            if (!json_is_object(val)) continue;
            std::string type = getJsonString(val, "type", "sprite");
            if (type == "gf" || type == "girlfriend") {
                if (currentLayer < 1) currentLayer = 1;
                continue;
            }
            if (type == "dad" || type == "opponent") {
                if (currentLayer < 2) currentLayer = 2;
                continue;
            }
            if (type == "boyfriend" || type == "bf") {
                if (currentLayer < 3) currentLayer = 3;
                continue;
            }

            int filters = getJsonInt(val, "filters", 3);
            if (ClientPrefs::lowQuality && (filters & 1) == 0) continue;
            if (!ClientPrefs::lowQuality && (filters & 2) == 0) continue;

            StageSprite s;
            s.layerSlot = currentLayer;
            s.front = (currentLayer >= 3);
            s.qualityFilters = filters;
            s.name = getJsonString(val, "name", "");
            std::string imgRel = getJsonString(val, "image", "");
            if (s.name.empty()) s.name = imgRel;

            s.x = getJsonFloat(val, "x", 0.0f);
            s.y = getJsonFloat(val, "y", 0.0f);
            s.flipX = getJsonBool(val, "flipX", false);
            s.flipY = getJsonBool(val, "flipY", false);
            s.antialiasing = getJsonBool(val, "antialiasing", !isPixelStage);
            s.angle = getJsonFloat(val, "angle", 0.0f);
            s.depth3D = getJsonFloat(val, "depth3D", 0.0f);
            s.danceEvery = getJsonInt(val, "danceEvery", 0);
            s.firstAnimation = getJsonString(val, "firstAnimation", "");

            json_t* jScroll = json_object_get(val, "scroll");
            if (json_is_array(jScroll) && json_array_size(jScroll) >= 2) {
                s.scrollX = (float)json_number_value(json_array_get(jScroll, 0));
                s.scrollY = (float)json_number_value(json_array_get(jScroll, 1));
            } else {
                s.scrollX = getJsonFloat(val, "scrollX", 1.0f);
                s.scrollY = getJsonFloat(val, "scrollY", 1.0f);
            }

            json_t* jScale = json_object_get(val, "scale");
            if (json_is_array(jScale) && json_array_size(jScale) >= 2) {
                s.scaleX = (float)json_number_value(json_array_get(jScale, 0));
                s.scaleY = (float)json_number_value(json_array_get(jScale, 1));
                s.scale = s.scaleX;
            } else if (json_is_number(jScale)) {
                s.scale = (float)json_number_value(jScale);
                s.scaleX = s.scale;
                s.scaleY = s.scale;
            } else {
                s.scaleX = getJsonFloat(val, "scaleX", 1.0f);
                s.scaleY = getJsonFloat(val, "scaleY", 1.0f);
                s.scale = s.scaleX;
            }

            json_t* jAlpha = json_object_get(val, "alpha");
            if (json_is_number(jAlpha)) s.alpha = (float)json_number_value(jAlpha);
            else if (json_is_boolean(jAlpha)) s.alpha = json_boolean_value(jAlpha) ? 1.0f : 0.0f;
            else s.alpha = 1.0f;

            std::string colorHex = getJsonString(val, "color", "FFFFFF");
            s.graphicColor = parseHexColorRGB(colorHex, 0xFFFFFF);

            if (type == "square") {
                s.isGraphic = true;
                s.graphicWidth = getJsonFloat(val, "width", 1.0f);
                s.graphicHeight = getJsonFloat(val, "height", 1.0f);
                sprites.push_back(s);
                continue;
            }

            if (imgRel.empty()) continue;
            bool smLoaded = (type == "animatedSprite") && s.loadSpritemap(imgRel);
            if (!smLoaded && type == "animatedSprite" && imgRel.find("stages/") != 0) {
                smLoaded = s.loadSpritemap("stages/" + imgRel);
            }

            decltype(SpritesheetCache::get().load(imgRel)) cs = nullptr;
            if (!smLoaded) {
                cs = SpritesheetCache::get().load(imgRel);
                if (!cs || cs->frames.empty()) {
                    if (imgRel.find("stages/") != 0) {
                        cs = SpritesheetCache::get().load("stages/" + imgRel);
                    }
                }
                if (!cs || cs->frames.empty()) continue;

                s.sheet = cs->sheet;
                if (cs->sheet) {
                    s.img = C2D_SpriteSheetGetImage(s.sheet, 0);
                } else if (cs->rawTex) {
                    s.img.tex = cs->rawTex;
                    s.img.subtex = cs->rawSub;
                }
            }

            json_t* jAnims = json_object_get(val, "animations");
            if (type == "animatedSprite" || (json_is_array(jAnims) && json_array_size(jAnims) > 0)) {
                s.animated = true;
                if (!smLoaded && cs) s.frames = cs->frames;
                if (json_is_array(jAnims)) {
                    size_t aIdx;
                    json_t* aVal;
                    json_array_foreach(jAnims, aIdx, aVal) {
                        if (!json_is_object(aVal)) continue;
                        Animation anim;
                        anim.name = getJsonString(aVal, "anim", "");
                        anim.prefix = getJsonString(aVal, "name", "");
                        anim.fps = getJsonInt(aVal, "fps", 24);
                        anim.loop = getJsonBool(aVal, "loop", false);
                        anim.offsetX = 0.0f;
                        anim.offsetY = 0.0f;
                        json_t* jOff = json_object_get(aVal, "offsets");
                        if (json_is_array(jOff) && json_array_size(jOff) >= 2) {
                            anim.offsetX = (float)json_number_value(json_array_get(jOff, 0));
                            anim.offsetY = (float)json_number_value(json_array_get(jOff, 1));
                        }

                        if (smLoaded && s.spritemapAnim) {
                            std::vector<int> smIndices;
                            json_t* jIdx = json_object_get(aVal, "indices");
                            if (json_is_array(jIdx) && json_array_size(jIdx) > 0) {
                                size_t k; json_t* kv;
                                json_array_foreach(jIdx, k, kv) smIndices.push_back((int)json_integer_value(kv));
                            }
                            if (!anim.name.empty()) {
                                std::string sym = anim.prefix.empty() ? s.spritemapAnim->smData.rootSymbolName : anim.prefix;
                                s.spritemapAnim->addSpritemapAnim(anim.name, sym, smIndices, (float)anim.fps, anim.loop);
                                s.animations[anim.name] = anim;
                                if (s.firstAnimation.empty()) s.firstAnimation = anim.name;
                            }
                            continue;
                        }

                        std::vector<int> prefixIndices;
                        for (int fi = 0; fi < (int)s.frames.size(); fi++) {
                            if (s.frames[fi].name.find(anim.prefix) == 0) {
                                prefixIndices.push_back(fi);
                            }
                        }

                        json_t* jIdx = json_object_get(aVal, "indices");
                        if (json_is_array(jIdx) && json_array_size(jIdx) > 0) {
                            size_t k;
                            json_t* kv;
                            json_array_foreach(jIdx, k, kv) {
                                int li = (int)json_integer_value(kv);
                                if (li >= 0 && li < (int)prefixIndices.size()) {
                                    anim.indices.push_back(prefixIndices[li]);
                                }
                            }
                        } else {
                            anim.indices = prefixIndices;
                        }

                        if (!anim.name.empty()) {
                            s.animations[anim.name] = anim;
                            if (s.firstAnimation.empty()) s.firstAnimation = anim.name;
                        }
                    }
                }
                // animations resolved below after push_back so currentAnim pointer stays valid
            }

            if (s.img.tex || s.animated || s.isSpritemap) {
                sprites.push_back(s);
            }
        }
        for (auto& sp : sprites) {
            if (sp.animated && !sp.firstAnimation.empty()) {
                sp.playAnim(sp.firstAnimation, true);
            }
        }
    }

    json_t* jSprites = json_object_get(root, "sprites");
    if (json_is_array(jSprites)) {
        size_t index;
        json_t* val;
        json_array_foreach(jSprites, index, val) {
            StageSprite s;
            json_t* jImg = json_object_get(val, "image");
            if (json_is_string(jImg)) {
                s.name = json_string_value(jImg);
            }
            s.x = getJsonFloat(val, "x", 0.0f);
            s.y = getJsonFloat(val, "y", 0.0f);
            s.scrollX = getJsonFloat(val, "scrollX", 1.0f);
            s.scrollY = getJsonFloat(val, "scrollY", 1.0f);
            s.scale = getJsonFloat(val, "scale", 1.0f);
            s.scaleX = getJsonFloat(val, "scaleX", s.scale);
            s.scaleY = getJsonFloat(val, "scaleY", s.scale);
            s.front = getJsonBool(val, "front", false);

            json_t* jAlpha = json_object_get(val, "alpha");
            if (json_is_number(jAlpha)) {
                s.alpha = (float)json_number_value(jAlpha);
            } else if (json_is_boolean(jAlpha)) {
                s.alpha = json_boolean_value(jAlpha) ? 1.0f : 0.0f;
            } else {
                s.alpha = 1.0f;
            }

            // Load texture using SpritesheetCache so identical images share one copy in RAM
            std::string imgPath = "stages/" + s.name;
            auto* cs = SpritesheetCache::get().load(imgPath);
            if (cs && !cs->frames.empty()) {
                s.sheet = cs->sheet;
                if (cs->sheet) {
                    s.img = C2D_SpriteSheetGetImage(s.sheet, 0);
                } else if (cs->rawTex) {
                    s.img.tex = cs->rawTex;
                    s.img.subtex = cs->rawSub;
                }
                if (s.img.tex) {
                    C3D_TexSetFilter(s.img.tex, GPU_NEAREST, GPU_NEAREST);
                    sprites.push_back(s);
                }
            }
        }
    }

    json_decref(root);
}

void Stage::update(float dt) {
    for (auto& s : sprites) {
        if (s.animated) {
            s.update(dt);
        }
    }
}

void Stage::onBeatHit(int beat) {
    for (auto& s : sprites) {
        if (!s.animated || s.danceEvery <= 0 || (beat % s.danceEvery != 0)) continue;
        bool hasLeft = (s.animations.find("danceLeft") != s.animations.end());
        bool hasRight = (s.animations.find("danceRight") != s.animations.end());
        if (hasLeft && hasRight) {
            s.danced = !s.danced;
            s.playAnim(s.danced ? "danceRight" : "danceLeft", true);
        } else if (!s.firstAnimation.empty()) {
            s.playAnim(s.firstAnimation, true);
        } else if (s.animations.find("idle") != s.animations.end()) {
            s.playAnim("idle", true);
        } else if (s.animations.find("dance") != s.animations.end()) {
            s.playAnim("dance", true);
        }
    }
}

void Stage::draw(float camX, float camY, float camZoom, bool frontLayer, float shakeX, float shakeY) {
    drawLayer(camX, camY, camZoom, frontLayer ? 3 : 0, shakeX, shakeY);
}

void Stage::drawLayer(float camX, float camY, float camZoom, int layerSlot, float shakeX, float shakeY) {
    constexpr float screenScale = 240.0f / 720.0f;
    static const float slotDepth[4] = { 0.10f, 0.37f, 0.42f, 0.48f };
    float baseDepth = (layerSlot >= 0 && layerSlot < 4) ? slotDepth[layerSlot] : 0.10f;

    int renderedCount = 0;
    for (auto& s : sprites) {
        int sSlot = s.front ? (s.layerSlot >= 3 ? s.layerSlot : 3) : s.layerSlot;
        if (sSlot != layerSlot) continue;
        if (!s.visible || s.alpha <= 0.0f) continue;

        float totalDepth3D = s.depth3D + (PlayState::instance ? PlayState::instance->camGame3DDepth : 0.0f);
        float offset3D = get3DOffset(totalDepth3D);
        float drawX = ((s.x - (camX * s.scrollX)) * camZoom * screenScale) + (ScreenWidthTop * 0.5f) + shakeX + offset3D;
        float drawY = ((s.y - (camY * s.scrollY)) * camZoom * screenScale) + (ScreenHeight * 0.5f) + shakeY;
        float drawDepth = baseDepth + ((float)renderedCount * 0.002f);

        if (s.isGraphic) {
            float rw = s.graphicWidth * s.scaleX * screenScale * camZoom;
            float rh = s.graphicHeight * s.scaleY * screenScale * camZoom;
            u8 r = (u8)((s.graphicColor >> 16) & 0xFF);
            u8 g = (u8)((s.graphicColor >> 8) & 0xFF);
            u8 b = (u8)(s.graphicColor & 0xFF);
            u8 a = (u8)(std::max(0.0f, std::min(1.0f, s.alpha)) * 255.0f);
            C2D_DrawRectSolid(drawX, drawY, drawDepth, rw, rh, C2D_Color32(r, g, b, a));
            renderedCount++;
            continue;
        }

        if (s.isSpritemap && s.spritemapAnim) {
            C2D_ImageTint tint;
            C2D_ImageTint* tintPtr = nullptr;
            u32 rgb = s.graphicColor & 0xFFFFFF;
            if (rgb != 0xFFFFFF) {
                u8 r = (u8)((rgb >> 16) & 0xFF);
                u8 g = (u8)((rgb >> 8) & 0xFF);
                u8 b = (u8)(rgb & 0xFF);
                u8 a = (u8)(std::max(0.0f, std::min(1.0f, s.alpha)) * 255.0f);
                C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, a), 1.0f);
                tintPtr = &tint;
            } else if (s.alpha < 1.0f) {
                C2D_AlphaImageTint(&tint, s.alpha);
                tintPtr = &tint;
            }
            float baseScale = screenScale * camZoom;
            s.drawSpritemap(drawX, drawY, drawDepth, baseScale, baseScale, tintPtr);
            renderedCount++;
            continue;
        }

        float absScaleX = fabsf(s.scaleX) * screenScale * camZoom;
        float absScaleY = fabsf(s.scaleY) * screenScale * camZoom;

        float frameW = 0.0f;
        float frameH = 0.0f;
        C2D_Image img = s.img;
        bool frameRotated = false;
        const Frame* activeFrame = nullptr;

        static Tex3DS_SubTexture defaultSubtex;
        if (img.subtex == nullptr) {
            defaultSubtex.width = img.tex ? img.tex->width : 0;
            defaultSubtex.height = img.tex ? img.tex->height : 0;
            defaultSubtex.left = 0.0f;
            defaultSubtex.top = 0.0f;
            defaultSubtex.right = 1.0f;
            defaultSubtex.bottom = 1.0f;
            img.subtex = &defaultSubtex;
        }

        if (s.animated && s.currentAnim && !s.currentAnim->indices.empty()) {
            int frameIdx = s.currentAnim->indices[(int)s.curFrame];
            const std::vector<Frame>& useFrames = s.isExternalAnim ? s.externalFrames : s.frames;
            if (frameIdx >= 0 && frameIdx < (int)useFrames.size()) {
                activeFrame = &useFrames[frameIdx];
                img.subtex = &activeFrame->uv;
                img.tex = activeFrame->tex;
                frameRotated = activeFrame->rotated;
                frameW = activeFrame->frameW;
                frameH = activeFrame->frameH;
            }
        } else if (img.subtex) {
            frameW = img.subtex->width;
            frameH = img.subtex->height;
        }

        float w = img.subtex ? (float)img.subtex->width : 0.0f;
        float h = img.subtex ? (float)img.subtex->height : 0.0f;
        float imgW = frameRotated ? h : w;
        float imgH = frameRotated ? w : h;

        if (s.animated && (!PlayState::instance || !PlayState::instance->legacyPositioning)) {
            float originX = (frameW > 0.0f ? frameW : imgW) * 0.5f;
            float originY = (frameH > 0.0f ? frameH : imgH) * 0.5f;
            drawX += originX * (1.0f - s.scaleX) * screenScale * camZoom;
            drawY += originY * (1.0f - s.scaleY) * screenScale * camZoom;
        }

        if (activeFrame && s.currentAnim) {
            if (s.flipX) {
                drawX += (frameW + activeFrame->frameX) * absScaleX;
            } else {
                drawX -= activeFrame->frameX * absScaleX;
            }
            drawX -= s.currentAnim->offsetX * screenScale * camZoom;
            if (s.flipY) {
                drawY += (frameH + activeFrame->frameY) * absScaleY;
            } else {
                drawY -= activeFrame->frameY * absScaleY;
            }
            drawY -= s.currentAnim->offsetY * screenScale * camZoom;
        }

        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        u32 rgb = s.graphicColor & 0xFFFFFF;
        if (rgb != 0xFFFFFF) {
            u8 r = (u8)((rgb >> 16) & 0xFF);
            u8 g = (u8)((rgb >> 8) & 0xFF);
            u8 b = (u8)(rgb & 0xFF);
            u8 a = (u8)(std::max(0.0f, std::min(1.0f, s.alpha)) * 255.0f);
            C2D_PlainImageTint(&tint, C2D_Color32(r, g, b, a), 1.0f);
            tintPtr = &tint;
        } else if (s.alpha < 1.0f) {
            C2D_AlphaImageTint(&tint, s.alpha);
            tintPtr = &tint;
        }

        if (img.tex) {
            GPU_TEXTURE_FILTER_PARAM filter = (s.antialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
            C3D_TexSetFilter(img.tex, filter, filter);
        }

        float scaleX = s.flipX ? -absScaleX : absScaleX;
        float scaleY = s.flipY ? -absScaleY : absScaleY;
        if (frameRotated) {
            scaleX = s.flipY ? -absScaleX : absScaleX;
            scaleY = s.flipX ? -absScaleY : absScaleY;
        }

        float extraAngle = s.angle * (3.14159265f / 180.0f);
        if (frameRotated || extraAngle != 0.0f || s.flipX || s.flipY) {
            float angleRad = extraAngle + (frameRotated ? -1.57079632679f : 0.0f);
            float cx = drawX + (imgW * (s.flipX ? -absScaleX : absScaleX)) * 0.5f;
            float cy = drawY + (imgH * (s.flipY ? -absScaleY : absScaleY)) * 0.5f;
            C2D_DrawImageAtRotated(img, cx, cy, drawDepth, angleRad, tintPtr, scaleX, scaleY);
        } else {
            C2D_DrawImageAt(img, drawX, drawY, drawDepth, tintPtr, scaleX, scaleY);
        }
        renderedCount++;
    }
}
