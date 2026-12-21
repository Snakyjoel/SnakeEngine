#include "Character.hpp"
#include "../backend/AsyncAssetManager.hpp"
#include "../states/PlayState.hpp"
#include "../backend/ModHandler.hpp"
#include "../backend/Conductor.hpp"
#include "../backend/SpritesheetCache.hpp"
#include "../backend/TextureLoader.hpp"
#include <jansson.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <cmath>
#include <sys/stat.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct CachedCharacterTexture {
    C3D_Tex* tex;
    Tex3DS_SubTexture* subtex;
    int refCount;
};
static std::map<std::string, CachedCharacterTexture> charTextureCache;

// --- Helper JSON Functions ---
static inline float getJsonFloat(json_t* parent, const char* key, float defaultVal) {
    json_t* item = json_object_get(parent, key);
    return json_is_number(item) ? (float)json_number_value(item) : defaultVal;
}

static inline bool getJsonBool(json_t* parent, const char* key, bool defaultVal) {
    json_t* item = json_object_get(parent, key);
    return json_is_boolean(item) ? json_boolean_value(item) : defaultVal;
}

static inline std::string getJsonString(json_t* parent, const char* key, const std::string& defaultVal) {
    json_t* item = json_object_get(parent, key);
    return json_is_string(item) ? json_string_value(item) : defaultVal;
}

Character::Character() {
    animations.clear();
    frames.clear();
    sheet = nullptr;
    rawTex = nullptr;
    rawSub = nullptr;
    mainImage.tex = nullptr;
    mainImage.subtex = nullptr;
    currentAnimData = nullptr;
    fileBuffer = nullptr;
    charTexturePath = "";
    curFrame = 0;
    frameTimer = 0.0f;
    animFinished = false;
    visible = true;
    isSpritemap = false;
}

Character::~Character() {
    if (sheet) {
        C2D_SpriteSheetFree(sheet);
        sheet = nullptr;
    }
    
    if (!charTexturePath.empty()) {
        auto it = charTextureCache.find(charTexturePath);
        if (it != charTextureCache.end()) {
            it->second.refCount--;
            if (it->second.refCount <= 0) {
                C3D_Tex* t = it->second.tex;
                Tex3DS_SubTexture* s = it->second.subtex;
                if (t) {
                    C3D_TexDelete(t);
                    delete t;
                }
                if (s) delete s;
                charTextureCache.erase(it);
            }
        }
    } else {
        if (rawTex) {
            C3D_TexDelete(rawTex);
            delete rawTex;
        }
        if (rawSub) delete rawSub;
    }
    if (fileBuffer) linearFree(fileBuffer);
}

void Character::loadSparrowXml(const std::string& xmlPath) {
    SparrowParser::parseXml(xmlPath, frames);
}

static void ensureDirExists(const std::string& path) {
    size_t pos = 0;
    while ((pos = path.find('/', pos + 1)) != std::string::npos) {
        std::string dir = path.substr(0, pos);
        struct stat st;
        if (stat(dir.c_str(), &st) != 0) {
            mkdir(dir.c_str(), 0777);
        }
    }
}

static bool readChunked(FILE* f, void* buffer, size_t size) {
    uint8_t* ptr = (uint8_t*)buffer;
    size_t remaining = size;
    const size_t CHUNK_SIZE = 128 * 1024;
    while (remaining > 0) {
        size_t toRead = (remaining < CHUNK_SIZE) ? remaining : CHUNK_SIZE;
        if (fread(ptr, 1, toRead, f) != toRead) {
            return false;
        }
        ptr += toRead;
        remaining -= toRead;
        
        size_t loaded = size - remaining;
        AsyncAssetManager::get().loadingAssetPercent = (int)((loaded * 100) / size);

        if (remaining > 0) {
            svcSleepThread(1000000LL);
        }
    }
    return true;
}

bool Character::loadFromCache(const std::string& path, CharacterData* data) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;

    CharCacheHeader header;
    if (fread(&header, sizeof(CharCacheHeader), 1, f) != 1) {
        fclose(f);
        return false;
    }
    if (strncmp(header.magic, "CHAR", 4) != 0 || header.version != 2) {
        fclose(f);
        return false;
    }

    data->charScale = header.charScale;
    data->flipX = header.flipX;
    data->noAntialiasing = header.noAntialiasing;
    data->healthIcon = header.healthIcon;
    data->healthbarR = header.healthbarR;
    data->healthbarG = header.healthbarG;
    data->healthbarB = header.healthbarB;
    data->camOffsetX = header.camOffsetX;
    data->camOffsetY = header.camOffsetY;
    data->baseX = header.baseX;
    data->baseY = header.baseY;
    data->singDuration = header.singDuration;
    data->danceEveryNumBeats = header.danceEveryNumBeats;
    
    data->frames.resize(header.numFrames);
    for (uint32_t i = 0; i < header.numFrames; i++) {
        FrameBin fb;
        fread(&fb, sizeof(FrameBin), 1, f);
        Frame fr;
        fr.name = fb.name;
        fr.x = fb.x; fr.y = fb.y; fr.w = fb.w; fr.h = fb.h;
        fr.frameX = fb.frameX; fr.frameY = fb.frameY; fr.frameW = fb.frameW; fr.frameH = fb.frameH;
        fr.rotated = fb.rotated;
        fr.index = (int)i;
        data->frames[i] = fr;
    }

    for (uint32_t i = 0; i < header.numAnimations; i++) {
        AnimBin ab;
        fread(&ab, sizeof(AnimBin), 1, f);
        Animation anim;
        anim.name = ab.name;
        anim.prefix = ab.prefix;
        anim.fps = ab.fps;
        anim.loop = ab.loop;
        anim.offsetX = ab.offsetX;
        anim.offsetY = ab.offsetY;
        
        anim.indices.resize(ab.numIndices);
        if (ab.numIndices > 0) {
            fread(anim.indices.data(), sizeof(int), ab.numIndices, f);
        }
        data->animations[anim.name] = anim;
    }
    
    data->isRawTex = header.isRawTex;
    std::string fullPath = header.imagePath;

    std::string rawPath = ModHandler::get().getModPath("images/" + fullPath + ".rawtex");
    if (rawPath.empty() && Paths::fileExists("romfs:/preload/images/" + fullPath + ".rawtex")) {
        rawPath = "romfs:/preload/images/" + fullPath + ".rawtex";
    }
    if (rawPath.empty() && Paths::fileExists("romfs:/shared/images/" + fullPath + ".rawtex")) {
        rawPath = "romfs:/shared/images/" + fullPath + ".rawtex";
    }

    std::string resolvedImg = Paths::image(fullPath);
    if (rawPath.empty() && resolvedImg.find(".rawtex") != std::string::npos && Paths::fileExists(resolvedImg)) {
        rawPath = resolvedImg;
    }

    if (data->isRawTex && Paths::fileExists(rawPath)) {
        FILE* ft = fopen(rawPath.c_str(), "rb");
        if (ft) {
            struct RawTexHdr { char magic[4]; uint16_t w; uint16_t h; uint16_t ow; uint16_t oh; } rtex;
            fread(&rtex, sizeof(RawTexHdr), 1, ft);
            data->rawWidth = header.rawWidth;
            data->rawHeight = header.rawHeight;
            data->rawOrigW = header.rawOrigW;
            data->rawOrigH = header.rawOrigH;
            data->fileSize = header.fileSize;
            data->fileBuffer = linearAlloc(data->fileSize);
            if (data->fileBuffer) {
                readChunked(ft, data->fileBuffer, data->fileSize);
                data->rawTex = new C3D_Tex();
                memset(data->rawTex, 0, sizeof(C3D_Tex));
                if (C3D_TexInit(data->rawTex, data->rawWidth, data->rawHeight, GPU_RGBA8)) {
                    if (data->rawTex->data) linearFree(data->rawTex->data);
                    data->rawTex->data = data->fileBuffer;
                    GSPGPU_FlushDataCache(data->rawTex->data, data->fileSize);
                    data->fileBuffer = nullptr;
                    
                    data->rawSub = new Tex3DS_SubTexture();
                    data->rawSub->width = data->rawOrigW;
                    data->rawSub->height = data->rawOrigH;
                    data->rawSub->left = 0.0f;
                    data->rawSub->top = 1.0f;
                    data->rawSub->right = (float)data->rawOrigW / data->rawWidth;
                    data->rawSub->bottom = 1.0f - ((float)data->rawOrigH / data->rawHeight);
                    data->isRawTex = false;
                } else {
                    delete data->rawTex;
                    data->rawTex = nullptr;
                    linearFree(data->fileBuffer);
                    data->fileBuffer = nullptr;
                }
            }
            fclose(ft);
        }
    } else {
        std::string t3xCandidate = (resolvedImg.find(".t3x") != std::string::npos) ? resolvedImg : "";
        if (!t3xCandidate.empty() && Paths::fileExists(t3xCandidate)) {
            FILE* ft = fopen(t3xCandidate.c_str(), "rb");
            if (ft) {
                fseek(ft, 0, SEEK_END);
                data->fileSize = ftell(ft);
                fseek(ft, 0, SEEK_SET);
                data->fileBuffer = linearAlloc(data->fileSize);
                if (data->fileBuffer) readChunked(ft, data->fileBuffer, data->fileSize);
                data->isRawTex = false;
                fclose(ft);
                
                if (data->fileBuffer && data->fileSize > 0) {
                    data->rawTex = new C3D_Tex();
                    memset(data->rawTex, 0, sizeof(C3D_Tex));
                    Tex3DS_Texture t3x = Tex3DS_TextureImport(data->fileBuffer, data->fileSize, data->rawTex, nullptr, false);
                    if (t3x) {
                        const Tex3DS_SubTexture* sub = Tex3DS_GetSubTexture(t3x, 0);
                        data->rawSub = new Tex3DS_SubTexture();
                        if (sub) {
                            *data->rawSub = *sub;
                        } else {
                            data->rawSub->width = data->rawTex->width;
                            data->rawSub->height = data->rawTex->height;
                            data->rawSub->left = 0.0f;
                            data->rawSub->top = 1.0f;
                            data->rawSub->right = 1.0f;
                            data->rawSub->bottom = 0.0f;
                        }
                        Tex3DS_TextureFree(t3x);
                    } else {
                        delete data->rawTex;
                        data->rawTex = nullptr;
                    }
                    linearFree(data->fileBuffer);
                    data->fileBuffer = nullptr;
                    data->fileSize = 0;
                }
            }
        } else if (Paths::fileExists(rawPath)) {
            FILE* ft = fopen(rawPath.c_str(), "rb");
            if (ft) {
                struct RawTexHdr { char magic[4]; uint16_t w; uint16_t h; uint16_t ow; uint16_t oh; } rtex;
                fread(&rtex, sizeof(RawTexHdr), 1, ft);
                data->rawWidth = header.rawWidth;
                data->rawHeight = header.rawHeight;
                data->rawOrigW = header.rawOrigW;
                data->rawOrigH = header.rawOrigH;
                data->fileSize = header.fileSize;
                data->fileBuffer = linearAlloc(data->fileSize);
                if (data->fileBuffer) {
                    readChunked(ft, data->fileBuffer, data->fileSize);
                    data->rawTex = new C3D_Tex();
                    memset(data->rawTex, 0, sizeof(C3D_Tex));
                    if (C3D_TexInit(data->rawTex, data->rawWidth, data->rawHeight, GPU_RGBA8)) {
                        if (data->rawTex->data) linearFree(data->rawTex->data);
                        data->rawTex->data = data->fileBuffer;
                        GSPGPU_FlushDataCache(data->rawTex->data, data->fileSize);
                        data->fileBuffer = nullptr;
                        
                        data->rawSub = new Tex3DS_SubTexture();
                        data->rawSub->width = data->rawOrigW;
                        data->rawSub->height = data->rawOrigH;
                        data->rawSub->left = 0.0f;
                        data->rawSub->top = 1.0f;
                        data->rawSub->right = (float)data->rawOrigW / data->rawWidth;
                        data->rawSub->bottom = 1.0f - ((float)data->rawOrigH / data->rawHeight);
                        data->isRawTex = false;
                    } else {
                        delete data->rawTex;
                        data->rawTex = nullptr;
                        linearFree(data->fileBuffer);
                        data->fileBuffer = nullptr;
                    }
                }
                fclose(ft);
            }
        } else {
            std::string pngPath = (resolvedImg.find(".png") != std::string::npos) ? resolvedImg : TextureLoader::resolveImagePath(fullPath);
            if (!pngPath.empty() && Paths::fileExists(pngPath)) {
                C3D_Tex* tex = nullptr;
                Tex3DS_SubTexture* sub = nullptr;
                if (TextureLoader::loadPng(pngPath, &tex, &sub)) {
                    data->rawTex = tex;
                    data->rawSub = sub;
                    data->isRawTex = false;
                }
            }
        }
    }

    if (!data->fileBuffer && !data->rawTex) {
        fclose(f);
        return false;
    }

    fclose(f);
    return true;
}

void Character::saveToCache(const std::string& path, CharacterData* data, const std::string& imagePath) {
    ensureDirExists(path);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;

    CharCacheHeader header;
    memset(&header, 0, sizeof(CharCacheHeader));
    memcpy(header.magic, "CHAR", 4);
    header.version = 2;
    header.charScale = data->charScale;
    header.flipX = data->flipX;
    header.noAntialiasing = data->noAntialiasing;
    strncpy(header.healthIcon, data->healthIcon.c_str(), 31);
    header.healthbarR = data->healthbarR;
    header.healthbarG = data->healthbarG;
    header.healthbarB = data->healthbarB;
    header.camOffsetX = data->camOffsetX;
    header.camOffsetY = data->camOffsetY;
    header.baseX = data->baseX;
    header.baseY = data->baseY;
    header.singDuration = data->singDuration;
    header.danceEveryNumBeats = data->danceEveryNumBeats;
    strncpy(header.imagePath, imagePath.c_str(), 127);
    
    header.numFrames = (uint32_t)data->frames.size();
    header.numAnimations = (uint32_t)data->animations.size();
    header.isRawTex = data->isRawTex;
    header.fileSize = data->fileSize;
    header.rawWidth = data->rawWidth;
    header.rawHeight = data->rawHeight;
    header.rawOrigW = data->rawOrigW;
    header.rawOrigH = data->rawOrigH;

    fwrite(&header, sizeof(CharCacheHeader), 1, f);

    for (const auto& fr : data->frames) {
        FrameBin fb;
        memset(&fb, 0, sizeof(FrameBin));
        strncpy(fb.name, fr.name.c_str(), 127);
        fb.x = fr.x; fb.y = fr.y; fb.w = fr.w; fb.h = fr.h;
        fb.frameX = fr.frameX; fb.frameY = fr.frameY; fb.frameW = fr.frameW; fb.frameH = fr.frameH;
        fb.rotated = fr.rotated;
        fwrite(&fb, sizeof(FrameBin), 1, f);
    }

    for (const auto& pair : data->animations) {
        const Animation& anim = pair.second;
        AnimBin ab;
        memset(&ab, 0, sizeof(AnimBin));
        strncpy(ab.name, anim.name.c_str(), 63);
        strncpy(ab.prefix, anim.prefix.c_str(), 63);
        ab.fps = anim.fps;
        ab.loop = anim.loop;
        ab.offsetX = anim.offsetX;
        ab.offsetY = anim.offsetY;
        ab.numIndices = (uint32_t)anim.indices.size();
        fwrite(&ab, sizeof(AnimBin), 1, f);
        
        if (ab.numIndices > 0) {
            fwrite(anim.indices.data(), sizeof(int), ab.numIndices, f);
        }
    }

    fclose(f);
}

CharacterData* Character::parseDataAsync(const std::string& charName) {
    CharacterData* data = new CharacterData();
    data->charName = charName;
    
    std::string cachePath = Paths::characterCache(charName);
    std::string jsonPath = Paths::characterJson(charName);
    
    std::string animCheck = Paths::getPath("Animation.json", "images/characters/" + charName);
    if (Paths::fileExists(animCheck)) {
        remove(cachePath.c_str());
    }
    
    bool useCache = false;
    if (Paths::fileExists(cachePath) && Paths::fileExists(jsonPath)) {
        struct stat cacheSt, jsonSt;
        if (stat(cachePath.c_str(), &cacheSt) == 0 && stat(jsonPath.c_str(), &jsonSt) == 0) {
            if (cacheSt.st_mtime >= jsonSt.st_mtime) {
                useCache = true;
            }
        }
    }
    
    if (useCache) {
        if (loadFromCache(cachePath, data)) {
            return data;
        }
    }
    
    if (!Paths::fileExists(jsonPath)) {
        printf("\x1b[14;1HWARN: Character '%s' not found. Using Placeholder.\x1b[K\n", charName.c_str());
        data->isPlaceholder = true;
        jsonPath = Paths::characterJson("bf-pixel");
    }

    json_error_t error;
    json_t* root = json_load_file(jsonPath.c_str(), 0, &error);
    if (!root) {
        printf("\x1b[14;1HERROR JSON: %s\x1b[K\n", jsonPath.c_str());
        delete data;
        return nullptr;
    }

    data->charScale = getJsonFloat(root, "scale", data->charScale);
    data->flipX = getJsonBool(root, "flip_x", data->flipX);
    data->noAntialiasing = getJsonBool(root, "no_antialiasing", data->noAntialiasing);
    data->healthIcon = getJsonString(root, "healthicon", data->healthIcon);

    json_t *jsonHBC = json_object_get(root, "healthbar_colors");
    if (json_is_array(jsonHBC) && json_array_size(jsonHBC) >= 3) {
        data->healthbarR = (float)json_number_value(json_array_get(jsonHBC, 0)) / 255.0f;
        data->healthbarG = (float)json_number_value(json_array_get(jsonHBC, 1)) / 255.0f;
        data->healthbarB = (float)json_number_value(json_array_get(jsonHBC, 2)) / 255.0f;
    }

    json_t *jsonCam = json_object_get(root, "camera_position");
    if (json_is_array(jsonCam) && json_array_size(jsonCam) >= 2) {
        data->camOffsetX = (float)json_number_value(json_array_get(jsonCam, 0));
        data->camOffsetY = (float)json_number_value(json_array_get(jsonCam, 1));
    }
    json_t *jsonPos = json_object_get(root, "position");
    if (json_is_array(jsonPos) && json_array_size(jsonPos) >= 2) {
        data->baseX = (float)json_number_value(json_array_get(jsonPos, 0));
        data->baseY = (float)json_number_value(json_array_get(jsonPos, 1));
    }

    std::string fullPath = "";
    json_t *jsonImage = json_object_get(root, "image");
    if (json_is_string(jsonImage)) {
        fullPath = json_string_value(jsonImage);
        data->imagePath = fullPath;
        
        std::string animJsonPath = Paths::getPath("Animation.json", "images/" + fullPath);
        std::string atlasJsonPath = Paths::getPath("spritemap1.json", "images/" + fullPath);
        
        if (Paths::fileExists(animJsonPath) && Paths::fileExists(atlasJsonPath)) {
            data->isSpritemap = true;
        } else {
            data->isSpritemap = false;
            SparrowParser::parseXml(Paths::xml(fullPath), data->frames);
            
            std::string t3xPath = Paths::image(fullPath);
            std::string rawPath = ModHandler::get().getModPath("images/" + fullPath + ".rawtex");
            if (rawPath.empty() && Paths::fileExists("romfs:/preload/images/" + fullPath + ".rawtex")) {
                rawPath = "romfs:/preload/images/" + fullPath + ".rawtex";
            }
            if (rawPath.empty() && Paths::fileExists("romfs:/shared/images/" + fullPath + ".rawtex")) {
                rawPath = "romfs:/shared/images/" + fullPath + ".rawtex";
            }

            if (rawPath.empty() && t3xPath.find(".rawtex") != std::string::npos && Paths::fileExists(t3xPath)) {
                rawPath = t3xPath;
            }

            if (Paths::fileExists(rawPath)) {
                FILE* f = fopen(rawPath.c_str(), "rb");
                if (f) {
                    struct RawTexHeader { char magic[4]; uint16_t w; uint16_t h; uint16_t ow; uint16_t oh; } header;
                    if (fread(&header, sizeof(RawTexHeader), 1, f) == 1 && strncmp(header.magic, "RWTX", 4) == 0) {
                        data->rawWidth = header.w;
                        data->rawHeight = header.h;
                        data->rawOrigW = header.ow;
                        data->rawOrigH = header.oh;
                        data->fileSize = (size_t)header.w * header.h * 4;
                        data->fileBuffer = linearAlloc(data->fileSize);
                        if (data->fileBuffer) {
                            readChunked(f, data->fileBuffer, data->fileSize);
                            data->rawTex = new C3D_Tex();
                            memset(data->rawTex, 0, sizeof(C3D_Tex));
                            if (C3D_TexInit(data->rawTex, header.w, header.h, GPU_RGBA8)) {
                                if (data->rawTex->data) linearFree(data->rawTex->data);
                                data->rawTex->data = data->fileBuffer;
                                GSPGPU_FlushDataCache(data->rawTex->data, data->fileSize);
                                data->fileBuffer = nullptr;
                                
                                data->rawSub = new Tex3DS_SubTexture();
                                data->rawSub->width = header.ow;
                                data->rawSub->height = header.oh;
                                data->rawSub->left = 0.0f;
                                data->rawSub->top = 1.0f;
                                data->rawSub->right = (float)header.ow / header.w;
                                data->rawSub->bottom = 1.0f - ((float)header.oh / header.h);
                                data->isRawTex = false;
                            } else {
                                delete data->rawTex;
                                data->rawTex = nullptr;
                                linearFree(data->fileBuffer);
                                data->fileBuffer = nullptr;
                            }
                        }
                    }
                    fclose(f);
                }
            } else if (t3xPath.find(".t3x") != std::string::npos && Paths::fileExists(t3xPath)) {
                FILE* f = fopen(t3xPath.c_str(), "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    data->fileSize = ftell(f);
                    fseek(f, 0, SEEK_SET);
                    void* tempBuf = linearAlloc(data->fileSize);
                    if (tempBuf) {
                        readChunked(f, tempBuf, data->fileSize);
                        data->isRawTex = false;
                        data->fileBuffer = tempBuf;
                        
                        if (data->fileBuffer && data->fileSize > 0) {
                            data->rawTex = new C3D_Tex();
                            memset(data->rawTex, 0, sizeof(C3D_Tex));
                            Tex3DS_Texture t3x = Tex3DS_TextureImport(data->fileBuffer, data->fileSize, data->rawTex, nullptr, false);
                            if (t3x) {
                                const Tex3DS_SubTexture* sub = Tex3DS_GetSubTexture(t3x, 0);
                                data->rawSub = new Tex3DS_SubTexture();
                                if (sub) {
                                    *data->rawSub = *sub;
                                } else {
                                    data->rawSub->width = data->rawTex->width;
                                    data->rawSub->height = data->rawTex->height;
                                    data->rawSub->left = 0.0f;
                                    data->rawSub->top = 1.0f;
                                    data->rawSub->right = 1.0f;
                                    data->rawSub->bottom = 0.0f;
                                }
                                Tex3DS_TextureFree(t3x);
                            } else {
                                delete data->rawTex;
                                data->rawTex = nullptr;
                            }
                            linearFree(data->fileBuffer);
                            data->fileBuffer = nullptr;
                            data->fileSize = 0;
                        }
                    }
                    fclose(f);
                }
            } else {
                // PNG fallback
                std::string pngPath = (t3xPath.find(".png") != std::string::npos) ? t3xPath : TextureLoader::resolveImagePath(fullPath);
                if (!pngPath.empty() && Paths::fileExists(pngPath)) {
                    C3D_Tex* tex = nullptr;
                    Tex3DS_SubTexture* sub = nullptr;
                    if (TextureLoader::loadPng(pngPath, &tex, &sub)) {
                        data->rawTex = tex;
                        data->rawSub = sub;
                        data->isRawTex = false;
                    }
                }
            }
        }
    }

    json_t *anims = json_object_get(root, "animations");
    if (json_is_array(anims)) {
        size_t index; json_t *value;
        json_array_foreach(anims, index, value) {
            Animation anim;
            anim.name = getJsonString(value, "anim", "");
            anim.prefix = getJsonString(value, "name", "");
            anim.fps = (int)getJsonFloat(value, "fps", 24.0f);
            anim.loop = getJsonBool(value, "loop", false);
            json_t *offsets = json_object_get(value, "offsets");
            if (json_is_array(offsets) && json_array_size(offsets) >= 2) {
                anim.offsetX = (float)json_number_value(json_array_get(offsets, 0));
                anim.offsetY = (float)json_number_value(json_array_get(offsets, 1));
            } else {
                anim.offsetX = 0.0f; anim.offsetY = 0.0f;
            }

            if (data->isSpritemap) {
                data->animations[anim.name] = anim;
            } else {
                std::vector<int> prefixIndices;
                for (int i = 0; i < (int)data->frames.size(); i++) {
                    std::string frameName = data->frames[i].name;
                    if (frameName.find(anim.prefix) == 0) {
                        bool matches = false;
                        if (frameName.length() == anim.prefix.length()) matches = true;
                        else {
                            std::string rest = frameName.substr(anim.prefix.length());
                            size_t firstPos = rest.find_first_not_of(" \t");
                            if (firstPos != std::string::npos) {
                                std::string actualRest = rest.substr(firstPos);
                                if (isdigit(actualRest[0]) || actualRest.find("instancia") == 0) matches = true;
                            }
                        }
                        if (matches) prefixIndices.push_back(i);
                    }
                }

                json_t *indices = json_object_get(value, "indices");
                if (json_is_array(indices) && json_array_size(indices) > 0) {
                    size_t iIdx; json_t *iVal;
                    json_array_foreach(indices, iIdx, iVal) {
                        int localIdx = (int)json_integer_value(iVal);
                        if (localIdx >= 0 && localIdx < (int)prefixIndices.size()) {
                            anim.indices.push_back(prefixIndices[localIdx]);
                        }
                    }
                } else {
                    anim.indices = prefixIndices;
                }

                data->animations[anim.name] = anim;
            }
        }
    }

    data->singDuration = getJsonFloat(root, "sing_duration", data->singDuration);

    auto itLeft = data->animations.find("danceLeft");
    auto itRight = data->animations.find("danceRight");
    if (itLeft != data->animations.end() && itRight != data->animations.end() && 
        (data->isSpritemap || (!itLeft->second.indices.empty() && !itRight->second.indices.empty()))) {
        data->danceEveryNumBeats = 1;
    } else {
        data->danceEveryNumBeats = 2;
    }

    json_decref(root);
    
    if (!data->isPlaceholder && !fullPath.empty() && !data->isSpritemap) {
        bool isPlaying = (PlayState::instance != nullptr && Conductor::songPosition >= 0.0f);
        if (!isPlaying) {
            saveToCache(cachePath, data, fullPath);
        }
    }
    
    return data;
}

void Character::instantiateFromData(CharacterData* data) {
    curCharacterName = data->charName;
    isPlaceholder = data->isPlaceholder;
    charScale = data->charScale;
    charScaleX = data->charScale;
    charScaleY = data->charScale;
    flipX = data->flipX;
    noAntialiasing = data->noAntialiasing;
    healthIcon = data->healthIcon;
    healthbarR = data->healthbarR;
    healthbarG = data->healthbarG;
    healthbarB = data->healthbarB;
    camOffsetX = data->camOffsetX;
    camOffsetY = data->camOffsetY;
    baseX = data->baseX;
    baseY = data->baseY;
    x = baseX;
    y = baseY;
    singDuration = data->singDuration;
    danceEveryNumBeats = data->danceEveryNumBeats;
    animations = std::move(data->animations);
    frames = std::move(data->frames);

    isSpritemap = data->isSpritemap;
    if (isSpritemap) {
        std::string animJsonPath = Paths::getPath("Animation.json", "images/" + data->imagePath);
        std::string atlasJsonPath = Paths::getPath("spritemap1.json", "images/" + data->imagePath);
        std::string pngPath = Paths::getPath("spritemap1.t3x", "images/" + data->imagePath);
        
        spritemapAnim.loadSpritemap(pngPath, atlasJsonPath, animJsonPath);
        spritemapAnim.scaleX = charScale;
        spritemapAnim.scaleY = charScale;
        
        for (const auto& pair : animations) {
            const auto& anim = pair.second;
            spritemapAnim.addSpritemapAnim(anim.name, anim.prefix, anim.indices, anim.fps, anim.loop);
        }
    } else {
        if (data->isRawTex && data->fileBuffer && data->fileSize > 0) {
            rawTex = new C3D_Tex();
            memset(rawTex, 0, sizeof(C3D_Tex));
            if (!C3D_TexInit(rawTex, data->rawWidth, data->rawHeight, GPU_RGBA8)) {
                delete rawTex;
                rawTex = nullptr;
                printf("\x1b[16;1HERROR: RAM Full for Async Char Load\x1b[K\n");
            } else {
                if (rawTex->data) linearFree(rawTex->data);
                rawTex->data = data->fileBuffer;
                data->fileBuffer = nullptr;
                
                rawSub = new Tex3DS_SubTexture();
                rawSub->width = data->rawOrigW;
                rawSub->height = data->rawOrigH;
                rawSub->left = 0.0f;
                rawSub->top = 1.0f;
                rawSub->right = (float)data->rawOrigW / data->rawWidth;
                rawSub->bottom = 1.0f - ((float)data->rawOrigH / data->rawHeight);
                
                mainImage.tex = rawTex;
                mainImage.subtex = rawSub;
            }
        } else if (data->sheet) {
            sheet = data->sheet;
            mainImage = C2D_SpriteSheetGetImage(sheet, 0);
            data->sheet = nullptr;
        } else if (!data->isRawTex && data->rawTex) {
            rawTex = data->rawTex;
            rawSub = data->rawSub;
            
            mainImage.tex = rawTex;
            mainImage.subtex = rawSub;
            
            data->rawTex = nullptr;
            data->rawSub = nullptr;
        }
    }
    
    if (mainImage.tex) {
        GPU_TEXTURE_FILTER_PARAM filter = (!noAntialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
        C3D_TexSetFilter(mainImage.tex, filter, filter);
        float rw = mainImage.subtex->right - mainImage.subtex->left;
        float rh = mainImage.subtex->bottom - mainImage.subtex->top;
        for (auto& f : frames) {
            f.tex = mainImage.tex;
            f.uv.width  = (u16)f.w;
            f.uv.height = (u16)f.h;
            f.uv.left   = mainImage.subtex->left + ((float)f.x       * rw / (float)mainImage.subtex->width);
            f.uv.top    = mainImage.subtex->top  + ((float)f.y       * rh / (float)mainImage.subtex->height);
            f.uv.right  = mainImage.subtex->left + ((float)(f.x+f.w) * rw / (float)mainImage.subtex->width);
            f.uv.bottom = mainImage.subtex->top  + ((float)(f.y+f.h) * rh / (float)mainImage.subtex->height);
        }
    }

    dance();
}

void Character::loadFromPsychJson(const std::string& jsonPath) {
    size_t slash = jsonPath.find_last_of("\\/");
    std::string filename = (slash == std::string::npos) ? jsonPath : jsonPath.substr(slash + 1);
    size_t dot = filename.find_last_of(".");
    curCharacterName = (dot == std::string::npos) ? filename : filename.substr(0, dot);


    json_t *root;
    json_error_t error;
    
    if (!Paths::fileExists(jsonPath)) {
        printf("\x1b[14;1HWARN: Character '%s' not found. Using Placeholder.\x1b[K\n", jsonPath.c_str());
        isPlaceholder = true;
        loadFromPsychJson(Paths::characterJson("bf-pixel"));
        return;
    }

    if (jsonPath.find("bf-pixel") == std::string::npos) isPlaceholder = false;

    root = json_load_file(jsonPath.c_str(), 0, &error);
    if (!root) {
        printf("\x1b[14;1HERROR JSON: %s\x1b[K\n", jsonPath.c_str());
        return;
    }

    charScale = getJsonFloat(root, "scale", 6.0f);
    charScaleX = charScale;
    charScaleY = charScale;

    flipX = getJsonBool(root, "flip_x", false);

    json_t *jsonEdPlayer = json_object_get(root, "_editor_isPlayer");
    if (json_is_boolean(jsonEdPlayer)) {
        isPlayer = json_boolean_value(jsonEdPlayer);
    } else {
        isPlayer = getJsonBool(root, "isPlayer", false);
    }

    noAntialiasing = getJsonBool(root, "no_antialiasing", false);
    healthIcon = getJsonString(root, "healthicon", "face");

    json_t *jsonHBC = json_object_get(root, "healthbar_colors");
    if (json_is_array(jsonHBC) && json_array_size(jsonHBC) >= 3) {
        healthbarR = (float)json_number_value(json_array_get(jsonHBC, 0)) / 255.0f;
        healthbarG = (float)json_number_value(json_array_get(jsonHBC, 1)) / 255.0f;
        healthbarB = (float)json_number_value(json_array_get(jsonHBC, 2)) / 255.0f;
    }

    json_t *jsonCam = json_object_get(root, "camera_position");
    if (json_is_array(jsonCam) && json_array_size(jsonCam) >= 2) {
        camOffsetX = (float)json_number_value(json_array_get(jsonCam, 0));
        camOffsetY = (float)json_number_value(json_array_get(jsonCam, 1));
    }
    json_t *jsonPos = json_object_get(root, "position");
    if (json_is_array(jsonPos) && json_array_size(jsonPos) >= 2) {
        x = (float)json_number_value(json_array_get(jsonPos, 0));
        y = (float)json_number_value(json_array_get(jsonPos, 1));
        baseX = x;
        baseY = y;
    }

    json_t *jsonImage = json_object_get(root, "image");
    if (json_is_string(jsonImage)) {
        std::string fullPath = json_string_value(jsonImage);
        charTexturePath = fullPath;
        
        std::string animJsonPath = Paths::getPath("Animation.json", "images/" + fullPath);
        std::string atlasJsonPath = Paths::getPath("spritemap1.json", "images/" + fullPath);
        std::string pngPath = Paths::getPath("spritemap1.t3x", "images/" + fullPath);
        
        if (Paths::fileExists(animJsonPath) && Paths::fileExists(atlasJsonPath)) {
            bool success = spritemapAnim.loadSpritemap(pngPath, atlasJsonPath, animJsonPath);
            if (success) {
                isSpritemap = true;
                spritemapAnim.scaleX = charScale;
                spritemapAnim.scaleY = charScale;
            } else {
                isSpritemap = false;
                curAnim = "ERROR_SPRITEMAP_LOAD_FAILED";
            }
        } else {
            isSpritemap = false;
            std::string xmlPath = Paths::xml(fullPath);
            std::string imgPath = Paths::image(fullPath);
            loadSparrowXml(xmlPath);
            addSpriteSheet(imgPath);
        }
    }

    json_t *anims = json_object_get(root, "animations");
    if (!json_is_array(anims)) { json_decref(root); return; }

    size_t index;
    json_t *value;
    json_array_foreach(anims, index, value) {
        Animation anim;
        anim.name = getJsonString(value, "anim", "");
        anim.prefix = getJsonString(value, "name", "");
        anim.fps = (int)getJsonFloat(value, "fps", 24.0f);
        anim.loop = getJsonBool(value, "loop", false);
        json_t *offsets = json_object_get(value, "offsets");
        if (json_is_array(offsets) && json_array_size(offsets) >= 2) {
            anim.offsetX = (float)json_number_value(json_array_get(offsets, 0));
            anim.offsetY = (float)json_number_value(json_array_get(offsets, 1));
        } else {
            anim.offsetX = 0.0f; anim.offsetY = 0.0f;
        }

        if (isSpritemap) {
            json_t *indices = json_object_get(value, "indices");
            if (json_is_array(indices) && json_array_size(indices) > 0) {
                size_t iIdx;
                json_t *iVal;
                json_array_foreach(indices, iIdx, iVal) {
                    anim.indices.push_back((int)json_integer_value(iVal));
                }
            }
            animations[anim.name] = anim;

            spritemapAnim.addSpritemapAnim(anim.name, anim.prefix, anim.indices, anim.fps, anim.loop);
        } else {
            json_t *indices = json_object_get(value, "indices");
            
            std::vector<int> prefixIndices;
            for (int i = 0; i < (int)frames.size(); i++) {
                std::string frameName = frames[i].name;
                if (frameName.find(anim.prefix) == 0) {
                    bool matches = false;
                    if (frameName.length() == anim.prefix.length()) matches = true;
                    else {
                        std::string rest = frameName.substr(anim.prefix.length());
                        size_t firstPos = rest.find_first_not_of(" \t");
                        if (firstPos != std::string::npos) {
                            std::string actualRest = rest.substr(firstPos);
                            if (isdigit(actualRest[0]) || actualRest.find("instancia") == 0) {
                                matches = true;
                            }
                        }
                    }

                    if (matches) {
                        prefixIndices.push_back(i);
                    }
                }
            }

            if (json_is_array(indices) && json_array_size(indices) > 0) {
                size_t iIdx; json_t *iVal;
                json_array_foreach(indices, iIdx, iVal) {
                    int localIdx = (int)json_integer_value(iVal);
                    if (localIdx >= 0 && localIdx < (int)prefixIndices.size()) {
                        anim.indices.push_back(prefixIndices[localIdx]);
                    }
                }
            } else {
                anim.indices = prefixIndices;
            }

            animations[anim.name] = anim;
        }
    }

    singDuration = getJsonFloat(root, "sing_duration", 4.0f);

    auto itLeft = animations.find("danceLeft");
    auto itRight = animations.find("danceRight");
    if (isSpritemap) {
        if (itLeft != animations.end() && itRight != animations.end()) {
            danceEveryNumBeats = 1;
        } else {
            danceEveryNumBeats = 2;
        }
    } else {
        if (itLeft != animations.end() && itRight != animations.end() && 
            !itLeft->second.indices.empty() && !itRight->second.indices.empty()) {
            danceEveryNumBeats = 1;
        } else {
            danceEveryNumBeats = 2;
        }
    }

    json_decref(root);
    dance();
}

void Character::saveToPsychJson(const std::string& path) {
    ensureDirExists(path);
    json_t* root = json_object();
    
    // Arrays
    json_t* anims_array = json_array();
    for (const auto& kv : animations) {
        json_t* anim = json_object();
        json_object_set_new(anim, "anim", json_string(kv.first.c_str()));
        json_object_set_new(anim, "name", json_string(kv.second.prefix.c_str()));
        json_object_set_new(anim, "fps", json_integer(kv.second.fps));
        json_object_set_new(anim, "loop", kv.second.loop ? json_true() : json_false());
        
        json_t* offsets = json_array();
        json_array_append_new(offsets, json_integer((int)kv.second.offsetX));
        json_array_append_new(offsets, json_integer((int)kv.second.offsetY));
        json_object_set_new(anim, "offsets", offsets);
        
        json_t* indices = json_array();
        for (int idx : kv.second.indices) {
            json_array_append_new(indices, json_integer(idx));
        }
        json_object_set_new(anim, "indices", indices);
        
        json_array_append_new(anims_array, anim);
    }
    json_object_set_new(root, "animations", anims_array);
    
    // Convert charTexturePath back to image string
    std::string img = charTexturePath;
    if (img.find("shared/images/") == 0) img = img.substr(14);
    json_object_set_new(root, "image", json_string(img.c_str()));
    
    json_object_set_new(root, "healthicon", json_string(healthIcon.c_str()));
    json_object_set_new(root, "flip_x", flipX ? json_true() : json_false());
    json_object_set_new(root, "_editor_isPlayer", isPlayer ? json_true() : json_false());
    json_object_set_new(root, "no_antialiasing", noAntialiasing ? json_true() : json_false());
    json_object_set_new(root, "scale", json_real(charScale));
    json_object_set_new(root, "sing_duration", json_real(singDuration));
    
    json_t* pos = json_array();
    json_array_append_new(pos, json_integer((int)baseX));
    json_array_append_new(pos, json_integer((int)baseY));
    json_object_set_new(root, "position", pos);
    
    json_t* cam = json_array();
    json_array_append_new(cam, json_integer((int)camOffsetX));
    json_array_append_new(cam, json_integer((int)camOffsetY));
    json_object_set_new(root, "camera_position", cam);
    
    json_t* hb = json_array();
    json_array_append_new(hb, json_integer((int)(healthbarR * 255.0f)));
    json_array_append_new(hb, json_integer((int)(healthbarG * 255.0f)));
    json_array_append_new(hb, json_integer((int)(healthbarB * 255.0f)));
    json_object_set_new(root, "healthbar_colors", hb);
    
    json_dump_file(root, path.c_str(), JSON_INDENT(4));
    json_decref(root);
}

void Character::dance(bool forced) {
    if (!forced && (specialAnim || stunned || skipDance || heyTimer > 0.0f)) return;
    if (!forced && isExternalAnim && !animFinished) return;
    if (isExternalAnim) isExternalAnim = false;

    bool isSinging = (curAnim.find("sing") != std::string::npos);
    float singThreshold = (Conductor::stepCrochet * 0.0011f) * singDuration;
    
    if (!forced && isSinging && holdTimer < singThreshold) return;

    auto itLeft = animations.find("danceLeft");
    auto itRight = animations.find("danceRight");
    auto itIdle = animations.find("idle");
    auto itDance = animations.find("dance");

    if (isSpritemap) {
        if (itLeft != animations.end() && itRight != animations.end()) {
            danced = !danced;
            playAnim(danced ? "danceRight" : "danceLeft", forced);
        } else if (itIdle != animations.end()) {
            playAnim("idle", forced);
        } else if (itDance != animations.end()) {
            playAnim("dance", forced);
        }
    } else {
        if (itLeft != animations.end() && itRight != animations.end() && 
            !itLeft->second.indices.empty() && !itRight->second.indices.empty()) {
            danced = !danced;
            playAnim(danced ? "danceRight" : "danceLeft", forced);
        } else if (itIdle != animations.end() && !itIdle->second.indices.empty()) {
            playAnim("idle", forced);
        } else if (itDance != animations.end() && !itDance->second.indices.empty()) {
            playAnim("dance", forced);
        }
    }
}

struct RawTexHeader {
    char magic[4];
    uint16_t width;
    uint16_t height;
    uint16_t origW;
    uint16_t origH;
};

void Character::addSpriteSheet(const std::string& t3xPath) {
    printf("CharSheet: %s\n", t3xPath.c_str());
    if (sheet) {
        C2D_SpriteSheetFree(sheet);
        sheet = nullptr;
    }
    
    if (!charTexturePath.empty()) {
        auto it = charTextureCache.find(charTexturePath);
        if (it != charTextureCache.end()) {
            it->second.refCount--;
            if (it->second.refCount <= 0) {
                C3D_Tex* t = it->second.tex;
                Tex3DS_SubTexture* s = it->second.subtex;
                if (t) {
                    C3D_TexDelete(t);
                    delete t;
                }
                if (s) delete s;
                charTextureCache.erase(it);
            }
        }
    } else {
        if (rawTex) { C3D_TexDelete(rawTex); delete rawTex; }
        if (rawSub) { delete rawSub; }
    }
    rawTex = nullptr;
    rawSub = nullptr;
    mainImage.tex = nullptr;
    mainImage.subtex = nullptr;
    charTexturePath = "";
    
    for (auto& f : frames) {
        f.tex = nullptr;
    }

    sheet = nullptr;
    
    bool loadedFromCache = false;
    auto cacheIt = charTextureCache.find(t3xPath);
    if (cacheIt != charTextureCache.end()) {
        cacheIt->second.refCount++;
        rawTex = cacheIt->second.tex;
        rawSub = cacheIt->second.subtex;
        mainImage.tex = rawTex;
        mainImage.subtex = rawSub;
        charTexturePath = t3xPath;
        loadedFromCache = true;
    }

    if (!loadedFromCache) {
        std::string actualPath = t3xPath;

        std::string rawPath = "";
        if (actualPath.find(".rawtex") != std::string::npos) {
            rawPath = actualPath;
        } else {
            size_t lastDot = actualPath.find_last_of(".");
            std::string base = (lastDot != std::string::npos) ? actualPath.substr(0, lastDot) : actualPath;
            std::string candidate = base + ".rawtex";
            if (Paths::fileExists(candidate)) rawPath = candidate;
        }

        std::string t3xFile = "";
        if (actualPath.find(".t3x") != std::string::npos) {
            t3xFile = actualPath;
        } else if (actualPath.find(".rawtex") == std::string::npos && actualPath.find(".png") == std::string::npos) {
            std::string candidate = actualPath + ".t3x";
            if (Paths::fileExists(candidate)) t3xFile = candidate;
        }

        if (!t3xFile.empty() && Paths::fileExists(t3xFile)) {
            FILE* f = fopen(t3xFile.c_str(), "rb");
            if (f) {
                rawTex = new C3D_Tex();
                memset(rawTex, 0, sizeof(C3D_Tex));
                Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, rawTex, nullptr, false);
                if (t3x) {
                    const Tex3DS_SubTexture* sub = Tex3DS_GetSubTexture(t3x, 0);
                    rawSub = new Tex3DS_SubTexture();
                    if (sub) {
                        *rawSub = *sub;
                    } else {
                        rawSub->width = rawTex->width;
                        rawSub->height = rawTex->height;
                        rawSub->left = 0.0f;
                        rawSub->top = 1.0f;
                        rawSub->right = 1.0f;
                        rawSub->bottom = 0.0f;
                    }
                    mainImage.tex = rawTex;
                    mainImage.subtex = rawSub;
                    Tex3DS_TextureFree(t3x);
                } else {
                    delete rawTex;
                    rawTex = nullptr;
                }
                fclose(f);
            }
        }

        if (!mainImage.tex && !rawPath.empty() && Paths::fileExists(rawPath)) {
            FILE* f = fopen(rawPath.c_str(), "rb");
            if (f) {
                RawTexHeader header;
                if (fread(&header, sizeof(RawTexHeader), 1, f) == 1 && strncmp(header.magic, "RWTX", 4) == 0) {
                    rawTex = new C3D_Tex();
                    memset(rawTex, 0, sizeof(C3D_Tex));
                    if (!C3D_TexInit(rawTex, header.width, header.height, GPU_RGBA8)) {
                        delete rawTex;
                        rawTex = nullptr;
                        printf("\x1b[16;1HERROR: VRAM Full. Cannot load %s\x1b[K\n", rawPath.c_str());
                    } else {
                        size_t dataSize = (size_t)header.width * header.height * 4;
                        void* data = linearAlloc(dataSize);
                        if (data) {
                            fread(data, dataSize, 1, f);
                            C3D_TexUpload(rawTex, data);
                            C3D_TexFlush(rawTex);
                            linearFree(data);
                            
                            rawSub = new Tex3DS_SubTexture();
                            rawSub->width = header.origW;
                            rawSub->height = header.origH;
                            rawSub->left = 0.0f;
                            rawSub->top = 1.0f;
                            rawSub->right = (float)header.origW / header.width;
                            rawSub->bottom = 1.0f - ((float)header.origH / header.height);
                            
                            mainImage.tex = rawTex;
                            mainImage.subtex = rawSub;
                        } else {
                            delete rawTex;
                            rawTex = nullptr;
                        }
                    }
                }
                fclose(f);
            }
        }

        if (!mainImage.tex) {
            std::string pngPath = "";
            if (actualPath.find(".png") != std::string::npos) {
                pngPath = actualPath;
            } else {
                size_t lastDot = actualPath.find_last_of(".");
                std::string base = (lastDot != std::string::npos) ? actualPath.substr(0, lastDot) : actualPath;
                std::string candidate = base + ".png";
                if (Paths::fileExists(candidate)) pngPath = candidate;
            }

            if (!pngPath.empty() && Paths::fileExists(pngPath)) {
                C3D_Tex* tex = nullptr;
                Tex3DS_SubTexture* sub = nullptr;
                if (TextureLoader::loadPng(pngPath, &tex, &sub)) {
                    rawTex = tex;
                    rawSub = sub;
                    mainImage.tex = rawTex;
                    mainImage.subtex = rawSub;
                }
            }
        }

        if (mainImage.tex) {
            charTexturePath = t3xPath;
            CachedCharacterTexture cached;
            cached.tex = rawTex;
            cached.subtex = rawSub;
            cached.refCount = 1;
            charTextureCache[t3xPath] = cached;
        }
    }

    if (!mainImage.tex) {
        printf("\x1b[15;1HERROR TEXTURE: %s\x1b[K\n", t3xPath.c_str());
        return;
    }
    
    GPU_TEXTURE_FILTER_PARAM filter = (!noAntialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
    C3D_TexSetFilter(mainImage.tex, filter, filter);

    float rw = mainImage.subtex->right - mainImage.subtex->left;
    float rh = mainImage.subtex->bottom - mainImage.subtex->top;

    for (auto& f : frames) {
        f.tex = mainImage.tex;
        f.uv.width  = (u16)f.w;
        f.uv.height = (u16)f.h;
        f.uv.left   = mainImage.subtex->left + ((float)f.x       * rw / (float)mainImage.subtex->width);
        f.uv.top    = mainImage.subtex->top  + ((float)f.y       * rh / (float)mainImage.subtex->height);
        f.uv.right  = mainImage.subtex->left + ((float)(f.x+f.w) * rw / (float)mainImage.subtex->width);
        f.uv.bottom = mainImage.subtex->top  + ((float)(f.y+f.h) * rh / (float)mainImage.subtex->height);
    }
}

void Character::playAnim(const std::string& animName, bool forced, bool reversed, int startFrame) {
    if (isSpritemap) {
        if (!forced && curAnim == animName && !animFinished) return;
        if (spritemapAnim.hasAnim(animName)) {
            specialAnim = false;
            isExternalAnim = false;
            heyTimer = 0.0f;
            curAnim = animName;
            animReversed = reversed;
            spritemapAnim.play(animName, forced, startFrame, reversed);
            animFinished = spritemapAnim.animFinished;

            if (curCharacterName.rfind("gf-", 0) == 0 || curCharacterName == "gf") {
                if (animName == "singLEFT") danced = true;
                else if (animName == "singRIGHT") danced = false;
                else if (animName == "singUP" || animName == "singDOWN") danced = !danced;
            }
        }
        return;
    }

    if (!forced && curAnim == animName && !animFinished) return;
    auto it = animations.find(animName);
    if (it != animations.end()) {
        specialAnim = false;
        isExternalAnim = false;
        heyTimer = 0.0f;
        curAnim = animName;
        currentAnimData = &it->second;
        animReversed = reversed;
        int totalFrames = (int)currentAnimData->indices.size();
        if (totalFrames <= 0) {
            curFrame = 0;
        } else if (reversed && startFrame <= 0) {
            curFrame = totalFrames - 1;
        } else if (startFrame < 0) {
            curFrame = 0;
        } else if (startFrame >= totalFrames) {
            curFrame = totalFrames - 1;
        } else {
            curFrame = startFrame;
        }
        frameTimer = 0.0f;
        animFinished = false;

        if (curCharacterName.rfind("gf-", 0) == 0 || curCharacterName == "gf") {
            if (animName == "singLEFT") danced = true;
            else if (animName == "singRIGHT") danced = false;
            else if (animName == "singUP" || animName == "singDOWN") danced = !danced;
        }
    }
}

void Character::playAnimFES(const std::string& path, const std::string& animName, int fps, bool loop, float x, float y) {
    CachedSpritesheet* cs = SpritesheetCache::get().load(path);
    if (!cs) return;

    GPU_TEXTURE_FILTER_PARAM filter = (!noAntialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
    if (cs->sheet) {
        size_t count = C2D_SpriteSheetCount(cs->sheet);
        for (size_t i = 0; i < count; i++) {
            C2D_Image im = C2D_SpriteSheetGetImage(cs->sheet, i);
            if (im.tex) C3D_TexSetFilter(im.tex, filter, filter);
        }
    }
    if (cs->rawTex) {
        C3D_TexSetFilter(cs->rawTex, filter, filter);
    }
    for (auto& ef : cs->frames) {
        if (ef.tex) C3D_TexSetFilter(ef.tex, filter, filter);
    }

    isExternalAnim = true;
    externalFrames = cs->frames;
    
    externalAnimData.name = "FES_" + animName;
    externalAnimData.prefix = animName;
    externalAnimData.fps = fps;
    externalAnimData.loop = loop;
    
    float baseOX = 0.0f;
    float baseOY = 0.0f;
    auto itIdle = animations.find("idle");
    auto itLeft = animations.find("danceLeft");
    if (itIdle != animations.end()) {
        baseOX = itIdle->second.offsetX;
        baseOY = itIdle->second.offsetY;
    } else if (itLeft != animations.end()) {
        baseOX = itLeft->second.offsetX;
        baseOY = itLeft->second.offsetY;
    }

    externalAnimData.offsetX = baseOX + x;
    externalAnimData.offsetY = baseOY + y;
    externalAnimData.indices.clear();

    for (int i = 0; i < (int)externalFrames.size(); i++) {
        if (externalFrames[i].name.find(animName) == 0) {
            externalAnimData.indices.push_back(i);
        }
    }

    if (externalAnimData.indices.empty()) {
        printf("\x1b[17;1HFES ERROR: Anim '%s' not found in external XML!\x1b[K\n", animName.c_str());
    } else {
        curAnim = externalAnimData.name;
        currentAnimData = &externalAnimData;
        animReversed = false;
        curFrame = 0;
        frameTimer = 0.0f;
        animFinished = false;
    }
}

void Character::update(float dt) {
    if (curAnim.empty()) return;

    if (heyTimer > 0.0f) {
        heyTimer -= dt;
        if (heyTimer <= 0.0f) {
            heyTimer = 0.0f;
            if (!stunned) {
                specialAnim = false;
                dance(true);
            }
        }
    }

    bool isSinging = (curAnim.find("sing") != std::string::npos);
    bool isMissing = (curAnim.find("miss") != std::string::npos);

    if (isSpritemap) {
        if (isSinging) {
            holdTimer += dt;
        } else {
            holdTimer = 0.0f;
        }

        if (!isPlayer && isSinging && !isMissing) {
            float singThreshold = (Conductor::stepCrochet * 0.0011f) * singDuration;
            if (holdTimer >= singThreshold) {
                dance();
                holdTimer = 0.0f;
            }
        }

        spritemapAnim.update(dt);
        animFinished = spritemapAnim.animFinished;

        if (animFinished) {
            if (hasAnimation(curAnim + "-loop")) {
                bool wasSpecial = specialAnim;
                playAnim(curAnim + "-loop");
                specialAnim = wasSpecial;
            } else if (specialAnim && heyTimer <= 0.0f) {
                specialAnim = false;
                dance();
            }
        }
        return;
    }

    if (!currentAnimData || currentAnimData->indices.empty()) return;
    
    if (isSinging) {
        holdTimer += dt;
    } else {
        holdTimer = 0.0f;
    }

    if (!isPlayer && isSinging && !isMissing) {
        float singThreshold = (Conductor::stepCrochet * 0.0011f) * singDuration;
        if (holdTimer >= singThreshold) {
            dance();
            holdTimer = 0.0f;
        }
    }

    if (animFinished) return;
    
    int totalFrames = (int)currentAnimData->indices.size();
    frameTimer += dt * currentAnimData->fps;
    while (frameTimer >= 1.0f && !animFinished) {
        frameTimer -= 1.0f;
        if (animReversed) {
            curFrame--;
            if (curFrame < 0) {
                if (currentAnimData->loop) {
                    curFrame = totalFrames - 1;
                } else {
                    curFrame = 0;
                    animFinished = true;
                    frameTimer = 0.0f;
                }
            }
        } else {
            curFrame++;
            if (curFrame >= totalFrames) {
                if (currentAnimData->loop) {
                    curFrame = 0;
                } else { 
                    curFrame = totalFrames - 1; 
                    animFinished = true; 
                    frameTimer = 0.0f;
                }
            }
        }
    }

    if (animFinished) {
        if (hasAnimation(curAnim + "-loop")) {
            bool wasSpecial = specialAnim;
            playAnim(curAnim + "-loop");
            specialAnim = wasSpecial;
        } else if (specialAnim && !isExternalAnim && heyTimer <= 0.0f) {
            specialAnim = false;
            dance();
        }
    }
}

bool Character::hasAnimation(const std::string& animName) {
    if (isSpritemap) return spritemapAnim.hasAnim(animName);
    return animations.find(animName) != animations.end();
}

void Character::draw(float stageX, float stageY, float depth, float zoom, float camX, float camY, float shakeX, float shakeY) {
    if (!visible || alpha <= 0.001f) return;

    if (isSpritemap) {
        if (curAnim.empty()) return;

        float screenScale = 240.0f / 720.0f;
        float finalScaleX = charScaleX * screenScale * zoom;
        float finalScaleY = charScaleY * screenScale * zoom;

        float baseX = stageX + x - camX;
        float baseY = stageY + y - camY;
        float totalDepth3D_sp = depth3D + (PlayState::instance ? PlayState::instance->camGame3DDepth : 0.0f);
        float drawX = (baseX * screenScale * zoom) + (ScreenWidthTop / 2.0f) + shakeX + get3DOffset(totalDepth3D_sp);
        float drawY = (baseY * screenScale * zoom) + (ScreenHeight / 2.0f) + shakeY;

        float offX = 0.0f;
        float offY = 0.0f;
        auto itAnim = animations.find(curAnim);
        if (itAnim != animations.end()) {
            offX = itAnim->second.offsetX;
            offY = itAnim->second.offsetY;
        }

        bool shouldFlip = (isPlayer != flipX);

        if (shouldFlip) {
            drawX += offX * finalScaleX;
        } else {
            drawX -= offX * finalScaleX;
        }
        drawY -= offY * finalScaleY;

        C2D_ImageTint tint;
        C2D_ImageTint* tintPtr = nullptr;
        if (isHighlighted) {
            C2D_PlainImageTint(&tint, C2D_Color32(0, 255, 255, (u8)(alpha * 255.0f)), 0.6f);
            tintPtr = &tint;
        } else if (alpha < 1.0f) {
            C2D_AlphaImageTint(&tint, alpha);
            tintPtr = &tint;
        }

        spritemapAnim.scaleX = charScaleX;
        spritemapAnim.scaleY = charScaleY;
        spritemapAnim.flipX = shouldFlip;
        spritemapAnim.alpha = alpha;
        spritemapAnim.angle = angle;
        spritemapAnim.draw(drawX, drawY, depth, screenScale * zoom, screenScale * zoom, tintPtr);
        return;
    }

    if (!currentAnimData || currentAnimData->indices.empty()) {
        const std::vector<Frame>& useFrames = isExternalAnim ? externalFrames : frames;
        if (!useFrames.empty()) {
             const Frame& f0 = useFrames[0];
             C2D_Image img = { f0.tex, &f0.uv };
             float screenScale = 240.0f / 720.0f;
             float baseX = stageX + x - camX;
             float baseY = stageY + y - camY;
             float totalDepth3D_fb = depth3D + (PlayState::instance ? PlayState::instance->camGame3DDepth : 0.0f);
             float drawX = (baseX * screenScale * zoom) + (ScreenWidthTop / 2.0f) + shakeX + get3DOffset(totalDepth3D_fb);
             float drawY = (baseY * screenScale * zoom) + (ScreenHeight / 2.0f) + shakeY;
             C2D_ImageTint tint;
             C2D_ImageTint* tintPtr = nullptr;
             
             if (img.tex) {
                 GPU_TEXTURE_FILTER_PARAM filter = (!noAntialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
                 C3D_TexSetFilter(img.tex, filter, filter);
             }
             
             if (!img.tex || isPlaceholder) {
                 C2D_PlainImageTint(&tint, C2D_Color32(100, 100, 100, (u8)(alpha * 255.0f)), 1.0f);
                 tintPtr = &tint;
                 if (!img.tex) {
                     float finalScaleX = charScaleX * screenScale * zoom;
                     float finalScaleY = charScaleY * screenScale * zoom;
                     C2D_DrawRectSolid(drawX, drawY, depth, 64.0f * finalScaleX, 64.0f * finalScaleY, C2D_Color32(100, 100, 100, (u8)(alpha * 255.0f)));
                     return;
                 }
             } else if (isHighlighted) {
                 C2D_PlainImageTint(&tint, C2D_Color32(0, 255, 255, (u8)(alpha * 255.0f)), 0.6f);
                 tintPtr = &tint;
             } else if (alpha < 1.0f) {
                 C2D_AlphaImageTint(&tint, alpha);
                 tintPtr = &tint;
             }
             
             float totalAngle = angle;
             float finalScaleX = charScaleX * screenScale * zoom;
             float finalScaleY = charScaleY * screenScale * zoom;
             bool shouldFlip = (isPlayer != flipX);
             {
                 float angleRad = totalAngle * (3.14159265f / 180.0f);
                 if (f0.rotated) angleRad -= (3.14159265f / 2.0f);
                 float imgW = f0.rotated ? (float)f0.h : (float)f0.w;
                 float imgH = f0.rotated ? (float)f0.w : (float)f0.h;
                 float centerX = drawX + imgW * (shouldFlip ? -finalScaleX : finalScaleX) / 2.0f;
                 float centerY = drawY + imgH * finalScaleY / 2.0f;

                 float scaleX = shouldFlip ? -finalScaleX : finalScaleX;
                 float scaleY = finalScaleY;
                 if (f0.rotated) {
                     scaleX = finalScaleX;
                     scaleY = shouldFlip ? -finalScaleY : finalScaleY;
                 }
                 C2D_DrawImageAtRotated(img, centerX, centerY, depth, angleRad, tintPtr, scaleX, scaleY);
             }
        }
        return;
    }
    
    int frameIdx = currentAnimData->indices[curFrame];
    const std::vector<Frame>& useFrames = isExternalAnim ? externalFrames : frames;
    if (frameIdx < 0 || frameIdx >= (int)useFrames.size()) return;

    const Frame& f = useFrames[frameIdx];
    C2D_Image img = { f.tex, &f.uv };
    if (img.tex) {
        GPU_TEXTURE_FILTER_PARAM filter = (!noAntialiasing && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
        C3D_TexSetFilter(img.tex, filter, filter);
    }

    // Rotated frames: swap scale axes so charScaleX always controls horizontal
    float drawCharScaleX = charScaleX;
    float drawCharScaleY = charScaleY;
    if (f.rotated) {
        drawCharScaleX = charScaleY;
        drawCharScaleY = charScaleX;
    }

    float screenScale = 240.0f / 720.0f;
    float finalScaleX = drawCharScaleX * screenScale * zoom;
    float finalScaleY = drawCharScaleY * screenScale * zoom;
    bool shouldFlip = (isPlayer != flipX);

    float baseX = stageX + x - camX;
    float baseY = stageY + y - camY;
    float totalDepth3D = depth3D + (PlayState::instance ? PlayState::instance->camGame3DDepth : 0.0f);
    float offset3D = get3DOffset(totalDepth3D);
    float drawX = (baseX * screenScale * zoom) + (ScreenWidthTop / 2.0f) + shakeX + offset3D;
    float drawY = (baseY * screenScale * zoom) + (ScreenHeight / 2.0f) + shakeY;

    if (!PlayState::instance || !PlayState::instance->legacyPositioning) {
        float originX = f.frameW / 2.0f;
        float originY = f.frameH / 2.0f;
        drawX += originX * (1.0f - charScaleX) * screenScale * zoom;
        drawY += originY * (1.0f - charScaleY) * screenScale * zoom;
    }

    if (shouldFlip) {
        drawX += (f.frameW + f.frameX) * finalScaleX;
    } else {
        drawX -= f.frameX * finalScaleX;
    }
    drawX -= currentAnimData->offsetX * screenScale * zoom;
    drawY -= f.frameY * finalScaleY;
    drawY -= currentAnimData->offsetY * screenScale * zoom;

    C2D_ImageTint tint;
    C2D_ImageTint* tintPtr = nullptr;
    if (!img.tex || isPlaceholder) {
        C2D_PlainImageTint(&tint, C2D_Color32(100, 100, 100, (u8)(alpha * 255.0f)), 1.0f);
        tintPtr = &tint;
        if (!img.tex) {
            float finalWidth = f.frameW * finalScaleX;
            float finalHeight = f.frameH * finalScaleY;
            if (finalWidth <= 0) finalWidth = 100.0f * finalScaleX;
            if (finalHeight <= 0) finalHeight = 100.0f * finalScaleY;
            C2D_DrawRectSolid(drawX, drawY, depth, finalWidth, finalHeight, C2D_Color32(100, 100, 100, (u8)(alpha * 255.0f)));
            return;
        }
    } else if (alpha < 1.0f) {
        C2D_AlphaImageTint(&tint, alpha);
        tintPtr = &tint;
    }

    float totalAngle = angle;

    float angleRad = totalAngle * (3.14159265f / 180.0f);
    if (f.rotated) angleRad -= (3.14159265f / 2.0f);

    float imgW = f.rotated ? (float)f.h : (float)f.w;
    float imgH = f.rotated ? (float)f.w : (float)f.h;
    float centerX = drawX + imgW * (shouldFlip ? -finalScaleX : finalScaleX) / 2.0f;
    float centerY = drawY + imgH * finalScaleY / 2.0f;

    if (ClientPrefs::frustumCulling && zoom >= 0.2f) {
        float halfW = imgW * fabsf(finalScaleX) * 0.5f;
        float halfH = imgH * fabsf(finalScaleY) * 0.5f;
        float boundExtX = halfW;
        float boundExtY = halfH;
        if (angleRad != 0.0f) {
            float maxHalf = halfW > halfH ? halfW : halfH;
            boundExtX = maxHalf * 1.41421356f;
            boundExtY = boundExtX;
        }
        if (centerX + boundExtX < -100.0f || centerX - boundExtX > 500.0f) return;
        if (centerY + boundExtY < -100.0f || centerY - boundExtY > 340.0f) return;
    }

    if (totalAngle != 0.0f || f.rotated) {
        
        float scaleX = shouldFlip ? -finalScaleX : finalScaleX;
        float scaleY = finalScaleY;
        if (f.rotated) {
            scaleX = finalScaleX;
            scaleY = shouldFlip ? -finalScaleY : finalScaleY;
        }

        C2D_DrawImageAtRotated(img, centerX, centerY, depth, angleRad, tintPtr, scaleX, scaleY);
    } else {
        C2D_DrawImageAt(img, drawX, drawY, depth, tintPtr, (shouldFlip ? -finalScaleX : finalScaleX), finalScaleY);
    }
}

void Character::setAntialiasing(bool antialiased) {
    noAntialiasing = !antialiased;
    GPU_TEXTURE_FILTER_PARAM filter = (antialiased && ClientPrefs::globalAntialiasing) ? GPU_LINEAR : GPU_NEAREST;
    if (mainImage.tex) {
        C3D_TexSetFilter(mainImage.tex, filter, filter);
    }
    if (rawTex) {
        C3D_TexSetFilter(rawTex, filter, filter);
    }
    if (sheet) {
        size_t count = C2D_SpriteSheetCount(sheet);
        for (size_t i = 0; i < count; i++) {
            C2D_Image img = C2D_SpriteSheetGetImage(sheet, i);
            if (img.tex) C3D_TexSetFilter(img.tex, filter, filter);
        }
    }
    for (auto& f : frames) {
        if (f.tex) C3D_TexSetFilter(f.tex, filter, filter);
    }
    for (auto& f : externalFrames) {
        if (f.tex) C3D_TexSetFilter(f.tex, filter, filter);
    }
    if (isSpritemap) {
        spritemapAnim.antialiasing = antialiased;
        if (spritemapAnim.smTex) {
            C3D_TexSetFilter(spritemapAnim.smTex, filter, filter);
        }
        if (spritemapAnim.smSheet) {
            size_t count = C2D_SpriteSheetCount(spritemapAnim.smSheet);
            for (size_t i = 0; i < count; i++) {
                C2D_Image img = C2D_SpriteSheetGetImage(spritemapAnim.smSheet, i);
                if (img.tex) C3D_TexSetFilter(img.tex, filter, filter);
            }
        }
    }
}

void Character::setAnimLoop(const std::string& animName, bool loop) {
    auto it = animations.find(animName);
    if (it != animations.end()) {
        it->second.loop = loop;
    }
    if (isSpritemap) {
        spritemapAnim.setLoop(animName, loop);
    }
}
