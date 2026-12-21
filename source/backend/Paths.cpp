#include "ModHandler.hpp"
#include "parsers/SparrowParser.hpp"
#include "TextureLoader.hpp"
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <stdio.h>
#include <algorithm>
#include <unordered_map>

static LightLock s_romfsCacheLock;
static bool s_romfsCacheLockInit = false;
static std::unordered_map<std::string, bool> s_romfsExistsCache;
static std::unordered_map<std::string, std::string> s_romfsResolveCache;

static inline void ensureRomfsCacheLock() {
    if (!s_romfsCacheLockInit) {
        LightLock_Init(&s_romfsCacheLock);
        s_romfsCacheLockInit = true;
    }
}

std::string Paths::resolve(const std::string& path) {
    if (path.empty()) return path;

    std::string modResolved;
    bool modExists = false;
    if (ModHandler::get().tryResolveIndexedModPath(path, modResolved, modExists)) {
        return modResolved;
    }

    if (path.find("romfs:/") == 0) {
        ensureRomfsCacheLock();
        LightLock_Lock(&s_romfsCacheLock);
        auto it = s_romfsResolveCache.find(path);
        if (it != s_romfsResolveCache.end()) {
            std::string res = it->second;
            LightLock_Unlock(&s_romfsCacheLock);
            return res;
        }
        LightLock_Unlock(&s_romfsCacheLock);
    }

    struct stat st;
    if (stat(path.c_str(), &st) == 0) {
        return path;
    }

    std::string prefix = "";
    std::string remaining = path;

    if (path.find("romfs:/") == 0) {
        prefix = "romfs:/";
        remaining = path.substr(7);
    } else if (path.find("sdmc:/") == 0) {
        prefix = "sdmc:/";
        remaining = path.substr(6);
    }

    std::vector<std::string> segments;
    size_t start = 0;
    while (true) {
        size_t nextSlash = remaining.find_first_of("\\/", start);
        if (nextSlash == std::string::npos) {
            segments.push_back(remaining.substr(start));
            break;
        }
        segments.push_back(remaining.substr(start, nextSlash - start));
        start = nextSlash + 1;
    }

    std::string currentPath = prefix;
    for (size_t i = 0; i < segments.size(); ++i) {
        const std::string& segment = segments[i];
        if (segment.empty() || segment == "." || segment == "..") {
            if (!currentPath.empty() && currentPath.back() != '/') currentPath += "/";
            currentPath += segment;
            continue;
        }

        std::string searchDir = currentPath.empty() ? "." : currentPath;
        DIR* dir = opendir(searchDir.c_str());
        bool found = false;
        if (dir) {
            struct dirent* entry;
            std::string segmentLower = segment;
            std::transform(segmentLower.begin(), segmentLower.end(), segmentLower.begin(), ::tolower);
            
            while ((entry = readdir(dir)) != nullptr) {
                std::string entryName = entry->d_name;
                std::string entryLower = entryName;
                std::transform(entryLower.begin(), entryLower.end(), entryLower.begin(), ::tolower);
                if (segmentLower == entryLower) {
                    if (!currentPath.empty() && currentPath.back() != '/') currentPath += "/";
                    currentPath += entryName;
                    found = true;
                    break;
                }
            }
            closedir(dir);
        }

        if (!found) {
            if (!currentPath.empty() && currentPath.back() != '/') currentPath += "/";
            currentPath += segment;
        }
    }

    if (path.find("romfs:/") == 0) {
        ensureRomfsCacheLock();
        LightLock_Lock(&s_romfsCacheLock);
        s_romfsResolveCache[path] = currentPath;
        LightLock_Unlock(&s_romfsCacheLock);
    }
    return currentPath;
}

static bool checkAndResolve(const std::string& candidatePath, std::string& outPath) {
    if (candidatePath.empty()) return false;
    std::string resolved;
    bool exists = false;
    if (ModHandler::get().tryResolveIndexedModPath(candidatePath, resolved, exists)) {
        if (exists) { outPath = resolved; return true; }
        return false;
    }
    if (Paths::fileExists(candidatePath)) {
        outPath = Paths::resolve(candidatePath);
        return true;
    }
    return false;
}

bool Paths::fileExists(const std::string& path) {
    if (path.empty()) return false;

    std::string modResolved;
    bool modExists = false;
    if (ModHandler::get().tryResolveIndexedModPath(path, modResolved, modExists)) {
        return modExists;
    }

    if (path.find("romfs:/") == 0) {
        ensureRomfsCacheLock();
        LightLock_Lock(&s_romfsCacheLock);
        auto it = s_romfsExistsCache.find(path);
        if (it != s_romfsExistsCache.end()) {
            bool ex = it->second;
            LightLock_Unlock(&s_romfsCacheLock);
            return ex;
        }
        LightLock_Unlock(&s_romfsCacheLock);

        struct stat buffer;
        bool ex = (stat(resolve(path).c_str(), &buffer) == 0);
        LightLock_Lock(&s_romfsCacheLock);
        s_romfsExistsCache[path] = ex;
        LightLock_Unlock(&s_romfsCacheLock);
        return ex;
    }

    struct stat buffer;
    return (stat(resolve(path).c_str(), &buffer) == 0);
}

std::string Paths::getPath(const std::string& file, const std::string& type, const std::string& library) {
    std::string relPath = type + "/" + file;
    std::string modPath = ModHandler::get().getModPath(relPath);
    if (!modPath.empty()) return resolve(modPath);

    // Automatic .rawtex fallback for .t3x files in mods!
    if (file.find(".t3x") != std::string::npos) {
        std::string rawFile = file.substr(0, file.find_last_of(".")) + ".rawtex";
        std::string rawRel = type + "/" + rawFile;
        std::string rawMod = ModHandler::get().getModPath(rawRel);
        if (!rawMod.empty()) return resolve(rawMod);

        // Automatic .png fallback for .t3x files in mods!
        std::string pngFile = file.substr(0, file.find_last_of(".")) + ".png";
        std::string pngRel = type + "/" + pngFile;
        std::string pngMod = ModHandler::get().getModPath(pngRel);
        if (!pngMod.empty()) return resolve(pngMod);
    }

    std::string resolvedCandidate;

    if (!library.empty()) {
        if (checkAndResolve("romfs:/" + library + "/" + type + "/" + file, resolvedCandidate)) {
            return resolvedCandidate;
        }
    }

    static const std::string defaultLibs[2] = {"shared", "preload"};
    for (const auto& lib : defaultLibs) {
        if (checkAndResolve("romfs:/" + lib + "/" + type + "/" + file, resolvedCandidate)) {
            return resolvedCandidate;
        }
    }
    
    // Automatic .rawtex fallback for .t3x files in romfs!
    if (file.find(".t3x") != std::string::npos) {
        std::string rawFile = file.substr(0, file.find_last_of(".")) + ".rawtex";
        if (!library.empty()) {
            if (checkAndResolve("romfs:/" + library + "/" + type + "/" + rawFile, resolvedCandidate)) {
                return resolvedCandidate;
            }
        }
        for (const auto& lib : defaultLibs) {
            if (checkAndResolve("romfs:/" + lib + "/" + type + "/" + rawFile, resolvedCandidate)) {
                return resolvedCandidate;
            }
        }

        // Automatic .png fallback for .t3x files in romfs!
        std::string pngFile = file.substr(0, file.find_last_of(".")) + ".png";
        if (!library.empty()) {
            if (checkAndResolve("romfs:/" + library + "/" + type + "/" + pngFile, resolvedCandidate)) {
                return resolvedCandidate;
            }
        }
        for (const auto& lib : defaultLibs) {
            if (checkAndResolve("romfs:/" + lib + "/" + type + "/" + pngFile, resolvedCandidate)) {
                return resolvedCandidate;
            }
        }
    }

    if (!library.empty()) {
        return resolve("romfs:/" + library + "/" + type + "/" + file);
    }
    return resolve("romfs:/" + type + "/" + file);
}

std::string Paths::image(const std::string& key, const std::string& library) {
    return getPath(key + ".t3x", "images", library);
}

std::string Paths::xml(const std::string& key, const std::string& library) {
    return getPath(key + ".xml", "images", library);
}

std::string Paths::json(const std::string& key, const std::string& library) {
    return getPath(key + ".json", "images", library);
}

std::string Paths::audio(const std::string& folder, const std::string& filename) {
    std::string normFolder = folder;
    size_t pos = normFolder.find("songs/");
    if (pos != std::string::npos) {
        std::string prefix = normFolder.substr(0, pos + 6);
        std::string song = normFolder.substr(pos + 6);
        std::transform(song.begin(), song.end(), song.begin(), ::tolower);
        std::replace(song.begin(), song.end(), ' ', '-');
        normFolder = prefix + song;
    }

    static const char* const extensions[] = {".ogg", ".adp", ".wav"};
    std::vector<std::string> fileCases;
    fileCases.reserve(2);
    fileCases.push_back(filename);
    
    std::string capped = filename;
    if (!capped.empty() && islower((unsigned char)capped[0])) {
        capped[0] = toupper((unsigned char)capped[0]);
        fileCases.push_back(capped);
    }

    for (const char* ext : extensions) {
        for (const auto& baseName : fileCases) {
            std::string finalName = baseName;
            size_t extPos;
            if ((extPos = finalName.find(".ogg")) != std::string::npos) {
                if (strcmp(ext, ".ogg") != 0) finalName.replace(extPos, 4, ext);
            } else if ((extPos = finalName.find(".adp")) != std::string::npos) {
                if (strcmp(ext, ".adp") != 0) finalName.replace(extPos, 4, ext);
            } else if ((extPos = finalName.find(".wav")) != std::string::npos) {
                if (strcmp(ext, ".wav") != 0) finalName.replace(extPos, 4, ext);
            } else {
                finalName += ext;
            }

            std::string modPath = ModHandler::get().getModPath(normFolder + "/" + finalName);
            if (!modPath.empty()) {
                return resolve(modPath);
            }
        }
    }

    std::string resolvedCandidate;

    for (const char* ext : extensions) {
        for (const auto& baseName : fileCases) {
            std::string finalName = baseName;
            size_t extPos;
            if ((extPos = finalName.find(".ogg")) != std::string::npos) {
                if (strcmp(ext, ".ogg") != 0) finalName.replace(extPos, 4, ext);
            } else if ((extPos = finalName.find(".adp")) != std::string::npos) {
                if (strcmp(ext, ".adp") != 0) finalName.replace(extPos, 4, ext);
            } else if ((extPos = finalName.find(".wav")) != std::string::npos) {
                if (strcmp(ext, ".wav") != 0) finalName.replace(extPos, 4, ext);
            } else {
                finalName += ext;
            }

            std::string romPath = "romfs:/" + normFolder + "/" + finalName;
            if (checkAndResolve(romPath, resolvedCandidate)) return resolvedCandidate;
        }
    }

    return resolve("romfs:/" + normFolder + "/" + filename);
}



std::string Paths::font(const std::string& key) {
    std::string relPath = "fonts/" + key + ".t3x";
    std::string modPath = ModHandler::get().getModPath(relPath);
    if (!modPath.empty()) return resolve(modPath);
    return resolve("romfs:/" + relPath);
}

std::string Paths::txt(const std::string& key, const std::string& library) {
    size_t lastSlash = key.find_last_of('/');
    if (lastSlash != std::string::npos) {
        std::string type = key.substr(0, lastSlash);
        std::string file = key.substr(lastSlash + 1);
        return getPath(file + ".txt", type, library);
    }
    return getPath(key + ".txt", "", library);
}

std::string Paths::weeksDir() {
    return "romfs:/shared/weeks/";
}

std::string Paths::characterJson(const std::string& character) {
    return getPath(character + ".json", "characters", "preload");
}

std::string Paths::characterCache(const std::string& character) {
    std::string base = ModHandler::getWorkingBase();
    if (base.empty()) {
        #ifdef _3DS
        base = "sdmc:/SnakeEngine/";
        #else
        base = "SnakeEngine/";
        #endif
    }
    if (!base.empty() && base.back() != '/') base += "/";

    std::string modDir = ModHandler::get().currentModFolder;
    if (modDir.empty() || modDir == "preload") {
        return base + "cache/preload/characters/" + character + ".charcache";
    }

    return base + "mods/" + modDir + "/cache/characters/" + character + ".charcache";
}


std::string Paths::healthIcon(const std::string& icon) {
    std::string pathWithPrefix = getPath("icons/icon-" + icon + ".t3x", "images", "preload");
    if (fileExists(pathWithPrefix)) {
        return pathWithPrefix;
    }
    return getPath("icons/" + icon + ".t3x", "images", "preload");
}

std::string Paths::weekJson(const std::string& name) {
    return getPath(name + ".json", "weeks");
}

std::string Paths::songJson(const std::string& song, const std::string& difficulty) {
    std::string folder = song;
    std::transform(folder.begin(), folder.end(), folder.begin(), ::tolower);
    std::replace(folder.begin(), folder.end(), ' ', '-');

    std::string diffLower = difficulty;
    std::transform(diffLower.begin(), diffLower.end(), diffLower.begin(), ::tolower);

    // Build candidate chart names in order of preference
    std::vector<std::string> candidates;
    if (diffLower.empty() || diffLower == "normal") {
        candidates.push_back(folder);              // Standard FNF / Psych format: song.json
        candidates.push_back(folder + "-normal");   // Explicit normal suffix in some mods: song-normal.json
        candidates.push_back(folder + "-hard");     // Fallbacks if normal chart missing
        candidates.push_back(folder + "-easy");
    } else {
        candidates.push_back(folder + "-" + diffLower); // e.g. song-hard.json, song-easy.json, song-erect.json
        candidates.push_back(folder);                   // Fallback to standard/normal chart
        candidates.push_back(folder + "-normal");
        candidates.push_back(folder + "-hard");
        candidates.push_back(folder + "-easy");
    }

    auto checkFileExists = [](const std::string& p) -> bool {
        if (p.empty()) return false;
        return Paths::fileExists(p);
    };

    // Helper to find a specific target file in mods, then romfs
    auto findTarget = [&](const std::string& targetFile) -> std::string {
        std::vector<std::string> modVariations = {
            "data/" + folder + "/" + targetFile + ".json",
            "data/" + song + "/" + targetFile + ".json",
            "songs/" + folder + "/" + targetFile + ".json",
            "songs/" + song + "/" + targetFile + ".json",
            folder + "/" + targetFile + ".json",
            song + "/" + targetFile + ".json"
        };

        for (const auto& relPath : modVariations) {
            std::string modPath = ModHandler::get().getModPath(relPath);
            if (!modPath.empty()) {
                std::string resolved = resolve(modPath);
                if (checkFileExists(resolved)) return resolved;
            }
        }

        std::vector<std::string> romfsVariations = {
            "romfs:/preload/data/" + folder + "/" + targetFile + ".json",
            "romfs:/preload/data/" + song + "/" + targetFile + ".json",
            "romfs:/preload/songs/" + folder + "/" + targetFile + ".json",
            "romfs:/data/" + folder + "/" + targetFile + ".json",
            "romfs:/songs/" + folder + "/" + targetFile + ".json"
        };

        for (const auto& romPath : romfsVariations) {
            std::string resolved = resolve(romPath);
            if (checkFileExists(resolved)) return resolved;
        }

        return "";
    };

    // Try candidates in order
    for (const auto& cand : candidates) {
        std::string path = findTarget(cand);
        if (!path.empty()) return path;
    }

    // Default fallback if nothing found on disk
    std::string fallbackFilename = (diffLower.empty() || diffLower == "normal") ? folder : (folder + "-" + diffLower);
    return resolve("romfs:/preload/data/" + folder + "/" + fallbackFilename + ".json");
}

std::string Paths::stageJson(const std::string& stage) {
    std::string path = getPath(stage + ".json", "stages", "preload");
    if (!fileExists(path) && !stage.empty()) {
        std::string alt = stage;
        if (std::islower((unsigned char)alt[0])) alt[0] = (char)std::toupper((unsigned char)alt[0]);
        else alt[0] = (char)std::tolower((unsigned char)alt[0]);
        std::string altPath = getPath(alt + ".json", "stages", "preload");
        if (fileExists(altPath)) return altPath;
    }
    return path;
}

std::string Paths::stageLua(const std::string& stage) {
    std::string path = getPath(stage + ".lua", "stages", "preload");
    if (!fileExists(path) && !stage.empty()) {
        std::string alt = stage;
        if (std::islower((unsigned char)alt[0])) alt[0] = (char)std::toupper((unsigned char)alt[0]);
        else alt[0] = (char)std::tolower((unsigned char)alt[0]);
        std::string altPath = getPath(alt + ".lua", "stages", "preload");
        if (fileExists(altPath)) return altPath;
    }
    return path;
}

std::string Paths::songDataDir(const std::string& song) {
    std::string folder = song;
    std::transform(folder.begin(), folder.end(), folder.begin(), ::tolower);
    std::replace(folder.begin(), folder.end(), ' ', '-');
    return resolve("romfs:/preload/data/" + folder + "/");
}

std::vector<std::string> Paths::globalLuaScripts() {
    std::vector<std::string> results;
    std::vector<std::string> folders;
    
    folders.push_back("romfs:/preload/scripts/");

    std::string base = ModHandler::getWorkingBase();
    if (base.empty()) {
        #ifdef _3DS
        base = "sdmc:/SnakeEngine/";
        #else
        base = "SnakeEngine/";
        #endif
    }
    if (!base.empty() && base.back() != '/') base += "/";

    folders.push_back(base + "mods/scripts/");
    for (const auto& mod : ModHandler::get().getMods()) {
        if (!mod.folder.empty() && ((mod.active && mod.runsGlobally) || mod.folder == ModHandler::get().currentModFolder)) {
            folders.push_back(base + mod.folder + "/scripts/");
        }
    }

    for (const auto& folder : folders) {
        DIR* dp = opendir(folder.c_str());
        if (dp) {
            struct dirent* entry;
            while ((entry = readdir(dp)) != nullptr) {
                std::string name = entry->d_name;
                if (name.size() > 4 && name.substr(name.size() - 4) == ".lua") {
                    results.push_back(folder + name);
                }
            }
            closedir(dp);
        }
    }

    return results;
}

std::vector<std::string> Paths::songLuaScripts(const std::string& song) {
    std::vector<std::string> results;
    std::vector<std::string> folders;
    
    std::string songFolder = song;
    std::transform(songFolder.begin(), songFolder.end(), songFolder.begin(), ::tolower);
    std::replace(songFolder.begin(), songFolder.end(), ' ', '-');

    folders.push_back("romfs:/preload/data/" + songFolder + "/");

    std::string base = ModHandler::getWorkingBase();
    if (base.empty()) {
        #ifdef _3DS
        base = "sdmc:/SnakeEngine/";
        #else
        base = "SnakeEngine/";
        #endif
    }
    if (!base.empty() && base.back() != '/') base += "/";

    folders.push_back(base + "mods/data/" + songFolder + "/");
    for (const auto& mod : ModHandler::get().getMods()) {
        if (!mod.folder.empty() && ((mod.active && mod.runsGlobally) || mod.folder == ModHandler::get().currentModFolder)) {
            folders.push_back(base + mod.folder + "/data/" + songFolder + "/");
        }
    }

    for (const auto& folder : folders) {
        DIR* dp = opendir(folder.c_str());
        if (dp) {
            struct dirent* entry;
            while ((entry = readdir(dp)) != nullptr) {
                std::string name = entry->d_name;
                if (name.size() > 4 && name.substr(name.size() - 4) == ".lua") {
                    results.push_back(folder + name);
                }
            }
            closedir(dp);
        } else {
            std::string direct = folder + songFolder + ".lua";
            if (fileExists(direct)) {
                results.push_back(direct);
            }
        }
    }

    return results;
}

std::vector<std::string> Paths::eventLuaScripts(const std::vector<std::string>& events) {
    std::vector<std::string> results;
    for (const auto& eventName : events) {
        std::string path = getPath(eventName + ".lua", "custom_events", "preload");
        if (fileExists(path)) {
            results.push_back(path);
        }
    }
    return results;
}

std::string Paths::customNoteLuaScript(const std::string& noteType) {
    std::string path = getPath(noteType + ".lua", "custom_notetypes", "preload");
    if (fileExists(path)) return path;
    return "";
}

#undef C2D_SpriteSheetLoad

#include <unordered_set>
static std::unordered_set<void*> mockSheets;

C2D_SpriteSheet Paths_loadSpriteSheet(const char* path) {
    if (!path) return nullptr;

    std::string resolvedPath = Paths::resolve(path);

    struct Mock_Tex3DS_Texture_s {
        u16 numSubTextures;
        u16 width;
        u16 height;
        u8 format;
        u8 mipmapLevels;
        Tex3DS_SubTexture subTextures[1];
    };

    struct Mock_C2D_SpriteSheet_s {
        Mock_Tex3DS_Texture_s* t3x;
        C3D_Tex tex;
    };

    if (resolvedPath.find(".rawtex") != std::string::npos) {
        FILE* f = fopen(resolvedPath.c_str(), "rb");
        if (f) {
            struct RawTexHeader {
                char magic[4];
                uint16_t width;
                uint16_t height;
                uint16_t origW;
                uint16_t origH;
            } header;

            if (fread(&header, sizeof(RawTexHeader), 1, f) == 1 &&
                (strncmp(header.magic, "RWTX", 4) == 0 ||
                 strncmp(header.magic, "RWT4", 4) == 0 ||
                 strncmp(header.magic, "RWT5", 4) == 0)) {
                
                C3D_Tex* texArray = (C3D_Tex*)malloc(sizeof(C3D_Tex));
                if (texArray) {
                    memset(texArray, 0, sizeof(C3D_Tex));
                    
                    GPU_TEXCOLOR format = GPU_RGBA8;
                    if (strncmp(header.magic, "RWT4", 4) == 0) format = GPU_RGBA4;
                    else if (strncmp(header.magic, "RWT5", 4) == 0) format = GPU_RGB565;

                    if (C3D_TexInit(texArray, header.width, header.height, format)) {
                        size_t bpp = 4;
                        if (format == GPU_RGBA4 || format == GPU_RGB565) bpp = 2;
                        size_t dataSize = (size_t)header.width * header.height * bpp;
                        void* data = linearAlloc(dataSize);
                        if (data) {
                            fread(data, dataSize, 1, f);
                            C3D_TexUpload(texArray, data);
                            C3D_TexFlush(texArray);
                            linearFree(data);

                            Mock_C2D_SpriteSheet_s* mock = (Mock_C2D_SpriteSheet_s*)malloc(sizeof(Mock_C2D_SpriteSheet_s));
                            Mock_Tex3DS_Texture_s* t3xMock = (Mock_Tex3DS_Texture_s*)malloc(sizeof(Mock_Tex3DS_Texture_s));
                            if (mock && t3xMock) {
                                t3xMock->numSubTextures = 1;
                                t3xMock->width = header.width;
                                t3xMock->height = header.height;
                                t3xMock->format = format;
                                t3xMock->mipmapLevels = 1;
                                t3xMock->subTextures[0].width = header.origW;
                                t3xMock->subTextures[0].height = header.origH;
                                t3xMock->subTextures[0].left = 0.0f;
                                t3xMock->subTextures[0].top = 1.0f;
                                t3xMock->subTextures[0].right = (float)header.origW / header.width;
                                t3xMock->subTextures[0].bottom = 1.0f - ((float)header.origH / header.height);

                                mock->t3x = t3xMock;
                                mock->tex = *texArray;
                                free(texArray);
                                
                                fclose(f);
                                mockSheets.insert(mock);
                                return (C2D_SpriteSheet)mock;
                            }
                            if (mock) free(mock);
                            if (t3xMock) free(t3xMock);
                        }
                        C3D_TexDelete(texArray);
                    }
                    free(texArray);
                }
            }
            fclose(f);
        }
        return nullptr;
    }

    if (resolvedPath.find(".png") != std::string::npos) {
        C3D_Tex* tex = nullptr;
        Tex3DS_SubTexture* sub = nullptr;
        if (TextureLoader::loadPng(resolvedPath, &tex, &sub)) {
            Mock_C2D_SpriteSheet_s* mock = (Mock_C2D_SpriteSheet_s*)malloc(sizeof(Mock_C2D_SpriteSheet_s));
            Mock_Tex3DS_Texture_s* t3xMock = (Mock_Tex3DS_Texture_s*)malloc(sizeof(Mock_Tex3DS_Texture_s));
            if (mock && t3xMock) {
                t3xMock->numSubTextures = 1;
                t3xMock->width = tex->width;
                t3xMock->height = tex->height;
                t3xMock->format = GPU_RGBA8;
                t3xMock->mipmapLevels = 1;
                t3xMock->subTextures[0] = *sub;

                mock->t3x = t3xMock;
                mock->tex = *tex;
                delete tex;
                delete sub;

                mockSheets.insert(mock);
                return (C2D_SpriteSheet)mock;
            }
            if (mock) free(mock);
            if (t3xMock) free(t3xMock);
            C3D_TexDelete(tex);
            delete tex;
            delete sub;
        }
        return nullptr;
    }

    C2D_SpriteSheet sheet = C2D_SpriteSheetLoad(resolvedPath.c_str());
    if (!sheet) {
        size_t dot = resolvedPath.find_last_of('.');
        if (dot != std::string::npos) {
            std::string rawCandidate = resolvedPath.substr(0, dot) + ".rawtex";
            if (Paths::fileExists(rawCandidate)) {
                return Paths_loadSpriteSheet(rawCandidate.c_str());
            }
            std::string pngCandidate = resolvedPath.substr(0, dot) + ".png";
            if (Paths::fileExists(pngCandidate)) {
                return Paths_loadSpriteSheet(pngCandidate.c_str());
            }
        }
    }
    return sheet;
}

void Paths_freeSpriteSheet(C2D_SpriteSheet sheet) {
    if (!sheet) return;
    if (mockSheets.count(sheet) > 0) {
        mockSheets.erase(sheet);
        struct Mock_Tex3DS_Texture_s {
            u16 numSubTextures;
            u16 width;
            u16 height;
            u8 format;
            u8 mipmapLevels;
            Tex3DS_SubTexture subTextures[1];
        };
        struct Mock_C2D_SpriteSheet_s {
            Mock_Tex3DS_Texture_s* t3x;
            C3D_Tex tex;
        };
        Mock_C2D_SpriteSheet_s* mock = (Mock_C2D_SpriteSheet_s*)sheet;
        if (mock->t3x) {
            free(mock->t3x);
        }
        if (mock->tex.data) {
            linearFree(mock->tex.data);
            mock->tex.data = nullptr;
        }
        C3D_TexDelete(&mock->tex);
        free(mock);
    } else {
        #undef C2D_SpriteSheetFree
        C2D_SpriteSheetFree(sheet);
        #define C2D_SpriteSheetFree(sheet) Paths_freeSpriteSheet(sheet)
    }
}

void Paths_freeAsyncPayload(AsyncTexPayload& payload) {
    if (payload.prebuiltSheet) {
        Paths_freeSpriteSheet(payload.prebuiltSheet);
        payload.prebuiltSheet = nullptr;
    }
    if (payload.buffer) {
        linearFree(payload.buffer);
        payload.buffer = nullptr;
    }
    payload.size = 0;
    payload.kind = AsyncTexPayload::NONE;
}

bool Paths_decodeTextureAsync(const char* path, AsyncTexPayload& out) {
    Paths_freeAsyncPayload(out);
    if (!path || !path[0]) return false;

    std::string resolvedPath = Paths::resolve(path);
    if (resolvedPath.empty()) return false;

    auto tryRawtex = [&](const std::string& p) -> bool {
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) return false;
        struct RawTexHeader {
            char magic[4];
            uint16_t width;
            uint16_t height;
            uint16_t origW;
            uint16_t origH;
        } header;
        bool ok = false;
        if (fread(&header, sizeof(RawTexHeader), 1, f) == 1 &&
            (strncmp(header.magic, "RWTX", 4) == 0 ||
             strncmp(header.magic, "RWT4", 4) == 0 ||
             strncmp(header.magic, "RWT5", 4) == 0)) {
            GPU_TEXCOLOR fmt = GPU_RGBA8;
            if (strncmp(header.magic, "RWT4", 4) == 0) fmt = GPU_RGBA4;
            else if (strncmp(header.magic, "RWT5", 4) == 0) fmt = GPU_RGB565;
            size_t bpp = (fmt == GPU_RGBA4 || fmt == GPU_RGB565) ? 2 : 4;
            size_t dataSize = (size_t)header.width * header.height * bpp;
            void* buf = linearAlloc(dataSize);
            if (buf) {
                if (fread(buf, 1, dataSize, f) == dataSize) {
                    out.kind = AsyncTexPayload::RAW_PIXELS;
                    out.buffer = buf;
                    out.size = dataSize;
                    out.width = header.width;
                    out.height = header.height;
                    out.origW = header.origW;
                    out.origH = header.origH;
                    out.format = fmt;
                    ok = true;
                } else {
                    linearFree(buf);
                }
            }
        }
        fclose(f);
        return ok;
    };

    auto tryPng = [&](const std::string& p) -> bool {
        void* buf = nullptr;
        size_t sz = 0;
        u16 pw = 0, ph = 0, ow = 0, oh = 0;
        if (!TextureLoader::decodePngSwizzled(p, buf, sz, pw, ph, ow, oh)) return false;
        out.kind = AsyncTexPayload::RAW_PIXELS;
        out.buffer = buf;
        out.size = sz;
        out.width = pw;
        out.height = ph;
        out.origW = ow;
        out.origH = oh;
        out.format = GPU_RGBA8;
        return true;
    };

    if (resolvedPath.find(".rawtex") != std::string::npos) {
        return tryRawtex(resolvedPath);
    }
    if (resolvedPath.find(".png") != std::string::npos) {
        return tryPng(resolvedPath);
    }

    FILE* f = fopen(resolvedPath.c_str(), "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0) {
            void* buf = linearAlloc((size_t)sz);
            if (buf) {
                if (fread(buf, 1, (size_t)sz, f) == (size_t)sz) {
                    C2D_SpriteSheet sheet = C2D_SpriteSheetLoadFromMem(buf, (size_t)sz);
                    linearFree(buf);
                    if (sheet) {
                        out.kind = AsyncTexPayload::T3X_SHEET;
                        out.prebuiltSheet = sheet;
                        fclose(f);
                        return true;
                    }
                } else {
                    linearFree(buf);
                }
            }
        }
        fclose(f);
    }

    size_t dot = resolvedPath.find_last_of('.');
    if (dot != std::string::npos) {
        if (tryRawtex(resolvedPath.substr(0, dot) + ".rawtex")) return true;
        if (tryPng(resolvedPath.substr(0, dot) + ".png")) return true;
    }
    return false;
}

C2D_SpriteSheet Paths_uploadTextureAsync(AsyncTexPayload& payload) {
    if (payload.kind == AsyncTexPayload::T3X_SHEET && payload.prebuiltSheet) {
        C2D_SpriteSheet sheet = payload.prebuiltSheet;
        payload.prebuiltSheet = nullptr;
        payload.kind = AsyncTexPayload::NONE;
        return sheet;
    }

    if (payload.kind == AsyncTexPayload::T3X_MEM && payload.buffer && payload.size > 0) {
        C2D_SpriteSheet sheet = C2D_SpriteSheetLoadFromMem(payload.buffer, payload.size);
        Paths_freeAsyncPayload(payload);
        return sheet;
    }

    if (payload.kind == AsyncTexPayload::RAW_PIXELS && payload.buffer && payload.width > 0 && payload.height > 0) {
        struct Mock_Tex3DS_Texture_s {
            u16 numSubTextures;
            u16 width;
            u16 height;
            u8 format;
            u8 mipmapLevels;
            Tex3DS_SubTexture subTextures[1];
        };
        struct Mock_C2D_SpriteSheet_s {
            Mock_Tex3DS_Texture_s* t3x;
            C3D_Tex tex;
        };

        C3D_Tex* texArray = (C3D_Tex*)malloc(sizeof(C3D_Tex));
        if (texArray) {
            memset(texArray, 0, sizeof(C3D_Tex));
            if (C3D_TexInit(texArray, payload.width, payload.height, payload.format)) {
                C3D_TexUpload(texArray, payload.buffer);
                C3D_TexFlush(texArray);
                Paths_freeAsyncPayload(payload);

                Mock_C2D_SpriteSheet_s* mock = (Mock_C2D_SpriteSheet_s*)malloc(sizeof(Mock_C2D_SpriteSheet_s));
                Mock_Tex3DS_Texture_s* t3xMock = (Mock_Tex3DS_Texture_s*)malloc(sizeof(Mock_Tex3DS_Texture_s));
                if (mock && t3xMock) {
                    t3xMock->numSubTextures = 1;
                    t3xMock->width = payload.width;
                    t3xMock->height = payload.height;
                    t3xMock->format = payload.format;
                    t3xMock->mipmapLevels = 1;
                    t3xMock->subTextures[0].width = payload.origW;
                    t3xMock->subTextures[0].height = payload.origH;
                    t3xMock->subTextures[0].left = 0.0f;
                    t3xMock->subTextures[0].top = 1.0f;
                    t3xMock->subTextures[0].right = (float)payload.origW / payload.width;
                    t3xMock->subTextures[0].bottom = 1.0f - ((float)payload.origH / payload.height);

                    mock->t3x = t3xMock;
                    mock->tex = *texArray;
                    free(texArray);
                    mockSheets.insert(mock);
                    return (C2D_SpriteSheet)mock;
                }
                if (mock) free(mock);
                if (t3xMock) free(t3xMock);
                C3D_TexDelete(texArray);
            }
            free(texArray);
        }
    }

    Paths_freeAsyncPayload(payload);
    return nullptr;
}
