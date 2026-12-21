#include "CppAnimate.hpp"
#include "../backend/Paths.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

CppAnimate::~CppAnimate() {
    if (smSheet) C2D_SpriteSheetFree(smSheet);
}

void CppAnimate::loadSheet(const std::string& path) {
    sheet = SpritesheetCache::get().load(path);
}

void CppAnimate::addAnim(const std::string& name, const std::string& prefix,
                          float fps, bool loop,
                          float offX, float offY,
                          const std::vector<int>& indices) {
    if (!sheet) return;

    AnimData anim;
    anim.prefix = prefix;
    anim.fps    = fps;
    anim.loop   = loop;
    anim.offX   = offX;
    anim.offY   = offY;

    // Collect all frames matching the prefix, in order
    std::vector<int> matched;
    matched.reserve(sheet->frames.size());
    for (int i = 0; i < (int)sheet->frames.size(); i++) {
        if (sheet->frames[i].name.find(prefix) == 0) {
            matched.push_back(i);
        }
    }

    if (indices.empty()) {
        anim.frameIndices = std::move(matched);
    } else {
        anim.frameIndices.reserve(indices.size());
        for (int idx : indices) {
            if (idx >= 0 && idx < (int)matched.size()) {
                anim.frameIndices.push_back(matched[idx]);
            }
        }
    }

    anims[name] = std::move(anim);
}

const CppAnimate::AnimData* CppAnimate::getCurAnimData() const {
    if (curAnim.empty()) return nullptr;
    auto it = anims.find(curAnim);
    if (it != anims.end()) return &it->second;
    return nullptr;
}

void CppAnimate::stop() {
    paused = true;
}

void CppAnimate::pause() {
    paused = true;
}

void CppAnimate::resume() {
    paused = false;
}


// HERE I COME SAN FRANCISCO
const Frame* CppAnimate::currentFrame() const {
    if (!sheet) return nullptr;
    const AnimData* animData = getCurAnimData();
    if (!animData || animData->frameIndices.empty()) return nullptr;
    if (curFrameIdx < 0 || curFrameIdx >= (int)animData->frameIndices.size()) return nullptr;
    int frameIdx = animData->frameIndices[curFrameIdx];
    if (frameIdx < 0 || frameIdx >= (int)sheet->frames.size()) return nullptr;
    return &sheet->frames[frameIdx];
}

void CppAnimate::drawCentered(float cx, float cy, float depth, float sx, float sy, C2D_ImageTint* tint) {
    if (!visible) return;
    if (isSpritemapMode) {
        if (!smTex) return;
        GPU_TEXTURE_FILTER_PARAM filt = antialiasing ? GPU_LINEAR : GPU_NEAREST;
        C3D_TexSetFilter(smTex, filt, filt);
        std::string symName;
        auto it = smAnims.find(curAnim);
        if (it != smAnims.end()) {
            symName = it->second.symbolName;
        } else {
            auto sit = smData.symbols.find(curAnim);
            if (sit == smData.symbols.end()) return;
            symName = curAnim;
        }

        float finalScaleX = spritemapScale * scaleX * sx;
        float finalScaleY = spritemapScale * scaleY * sy;

        float vcx = hasVisualCenter ? visualCenterX : (smData.hasVisualBounds ? smData.centerX : smData.canvasW * 0.5f);
        float vcy = hasVisualCenter ? visualCenterY : (smData.hasVisualBounds ? smData.centerY : smData.canvasH * 0.5f);

        float rad = angle * (3.14159265f / 180.0f);
        float cosA = cosf(rad);
        float sinA = sinf(rad);

        float flipScaleX = finalScaleX * (flipX ? -1.0f : 1.0f);
        float flipScaleY = finalScaleY * (flipY ? -1.0f : 1.0f);

        AffineMatrix rootMX;
        rootMX.a  = flipScaleX * cosA;
        rootMX.b  = flipScaleX * sinA;
        rootMX.c  = flipScaleY * (-sinA);
        rootMX.d  = flipScaleY * cosA;
        rootMX.tx = -vcx * rootMX.a - vcy * rootMX.c + cx + extraOffsetX;
        rootMX.ty = -vcx * rootMX.b - vcy * rootMX.d + cy + extraOffsetY;

        int drawFrame = smLogicalFrame;
        if (it != smAnims.end() && smLogicalFrame >= 0 && smLogicalFrame < (int)it->second.indices.size()) {
            drawFrame = it->second.indices[smLogicalFrame];
        }
        drawSymbol(symName, drawFrame, rootMX, depth, 0, tint, alpha);
        return;
    }
    const Frame* f = currentFrame();
    if (!f || !f->tex) return;

    float finalSX = sx * scaleX;
    float finalSY = sy * scaleY;

    const AnimData* animData = getCurAnimData();
    float offX = animData ? animData->offX : 0.0f;
    float offY = animData ? animData->offY : 0.0f;

    float w = ignoreFrameOffsets ? (f->rotated ? (float)f->h : (float)f->w) : frameLogicalW(*f);
    float h = ignoreFrameOffsets ? (f->rotated ? (float)f->w : (float)f->h) : frameLogicalH(*f);

    float drawX = cx - w * finalSX * 0.5f + offX + extraOffsetX;
    float drawY = cy - h * finalSY * 0.5f + offY + extraOffsetY;

    draw(drawX, drawY, depth, sx, sy, tint);
}

bool CppAnimate::hasAnim(const std::string& name) const {
    if (isSpritemapMode) {
        return smAnims.find(name) != smAnims.end() || smData.symbols.find(name) != smData.symbols.end();
    }
    return anims.find(name) != anims.end();
}

float CppAnimate::width() const {
    if (isSpritemapMode) {
        return smData.canvasW * spritemapScale * scaleX;
    }
    const Frame* f = currentFrame();
    if (!f) return 0.0f;
    float w = ignoreFrameOffsets ? (f->rotated ? (float)f->h : (float)f->w) : frameLogicalW(*f);
    return w * scaleX;
}

float CppAnimate::height() const {
    if (isSpritemapMode) {
        return smData.canvasH * spritemapScale * scaleY;
    }
    const Frame* f = currentFrame();
    if (!f) return 0.0f;
    float h = ignoreFrameOffsets ? (f->rotated ? (float)f->w : (float)f->h) : frameLogicalH(*f);
    return h * scaleY;
}

// ─────────────────────────────────────────────────────────────────────────────
// Spritemap (Adobe Animate) mode implementation
// ─────────────────────────────────────────────────────────────────────────────

bool CppAnimate::loadSpritemap(const std::string& t3xPath,
                                const std::string& atlasJsonPath,
                                const std::string& animJsonPath) {
    if (!SpritemapParser::parse(atlasJsonPath, animJsonPath, smData)) {
        return false;
    }

    smSheet = C2D_SpriteSheetLoad(t3xPath.c_str());
    if (!smSheet) {
        return false;
    }

    C2D_Image mainImg = C2D_SpriteSheetGetImage(smSheet, 0);
    smTex = mainImg.tex;
    smSubtex = mainImg.subtex;
    if (!smTex) { 
        C2D_SpriteSheetFree(smSheet); smSheet = nullptr; smSubtex = nullptr; return false; 
    }

    // Build a subtexture covering the entire texture
    smFullSub.width  = (u16)smTex->width;
    smFullSub.height = (u16)smTex->height;
    smFullSub.left   = 0.0f;
    smFullSub.top    = 1.0f;
    smFullSub.right  = 1.0f;
    smFullSub.bottom = 0.0f;

    // Precompute piece base UVs once at load time
    const Tex3DS_SubTexture* baseSub = smSubtex ? smSubtex : &smFullSub;
    float baseRw = baseSub->right - baseSub->left;
    float baseRh = baseSub->bottom - baseSub->top;
    float baseRefW = (float)baseSub->width;
    float baseRefH = (float)baseSub->height;

    for (auto& pair : smData.atlas) {
        SpritemapPiece& p = pair.second;
        p.uvLeft   = baseSub->left + ((float)p.x * baseRw / baseRefW);
        p.uvTop    = baseSub->top  + ((float)p.y * baseRh / baseRefH);
        p.uvRight  = baseSub->left + ((float)(p.x + p.w) * baseRw / baseRefW);
        p.uvBottom = baseSub->top  + ((float)(p.y + p.h) * baseRh / baseRefH);
        p.hasUv    = true;
    }

    isSpritemapMode = true;

    // Auto-scale: fit the canvas into the 3DS top screen (400 x 240)
    float scX = 400.0f / smData.canvasW;
    float scY = 240.0f / smData.canvasH;
    spritemapScale = (scX < scY) ? scX : scY;

    return true;
}

void CppAnimate::addSpritemapAnim(const std::string& name,
                                   const std::string& symbolName,
                                   const std::vector<int>& indices,
                                   float fps, bool loop) {
    SmAnimData d;
    d.symbolName = symbolName;
    d.indices = indices;

    bool foundAnim = false;
    for (const auto& a : smData.animations) {
        if (a.name == symbolName) {
            d.symbolName = a.symbolName; // use root symbol
            if (d.indices.empty()) {
                d.indices.reserve(a.duration);
                for (int i = 0; i < a.duration; i++) {
                    d.indices.push_back(a.startFrame + i);
                }
            } else {
                for (size_t i = 0; i < d.indices.size(); i++) {
                    d.indices[i] = a.startFrame + d.indices[i];
                }
            }
            foundAnim = true;
            break;
        }
    }
    if (!foundAnim && d.indices.empty()) {
        auto sit = smData.symbols.find(symbolName);
        int dur = (sit != smData.symbols.end()) ? sit->second.duration() : 1;
        d.indices.reserve(dur);
        for (int i = 0; i < dur; i++) {
            d.indices.push_back(i);
        }
    }

    d.fps  = (fps > 0.0f) ? fps : (float)smData.frameRate;
    d.loop = loop;
    smAnims[name] = std::move(d);
}

std::vector<std::string> CppAnimate::getSpritemapAnimNames() const {
    std::vector<std::string> names;
    names.reserve(smData.animations.size());
    for (const auto& anim : smData.animations) {
        names.push_back(anim.name);
    }
    return names;
}

static int resolveStartFrame(int totalFrames, bool reversed, int startFrame) {
    if (totalFrames <= 0) return 0;
    if (reversed && startFrame <= 0) return totalFrames - 1;
    if (startFrame < 0) return 0;
    if (startFrame >= totalFrames) return totalFrames - 1;
    return startFrame;
}

void CppAnimate::play(const std::string& name, bool forceRestart, int startFrame, bool reversed) {
    if (isSpritemapMode) {
        auto it = smAnims.find(name);
        std::string symName;
        float fps = (float)smData.frameRate;
        bool loop = true;
        int duration = 1;
        if (it != smAnims.end()) {
            symName    = it->second.symbolName;
            fps        = it->second.fps;
            loop       = it->second.loop;
            duration   = (int)it->second.indices.size();
        } else {
            auto sit = smData.symbols.find(name);
            if (sit == smData.symbols.end()) return;
            symName = name;
            duration = sit->second.duration();
        }
        if (curAnim == name && !forceRestart && !animFinished) return;
        curAnim        = name;
        smFPS          = fps;
        smLoop         = loop;
        animFinished   = false;
        paused         = false;
        this->reversed = reversed;
        smFrameTimer   = 0.0f;
        smLogicalFrame = resolveStartFrame(duration, reversed, startFrame);
        smTotalFrames  = duration;
        return;
    }
    
    // Original Sparrow path
    if (!hasAnim(name)) return;
    if (curAnim == name && !forceRestart && !animFinished) return;
    curAnim        = name;
    const AnimData* animData = getCurAnimData();
    animFinished   = false;
    paused         = false;
    this->reversed = reversed;
    int totalFrames = animData ? (int)animData->frameIndices.size() : 0;
    curFrameIdx    = resolveStartFrame(totalFrames, reversed, startFrame);
    frameTimer     = 0.0f;
}

void CppAnimate::setLoop(const std::string& name, bool loop) {
    auto smIt = smAnims.find(name);
    if (smIt != smAnims.end()) smIt->second.loop = loop;

    auto aIt = anims.find(name);
    if (aIt != anims.end()) aIt->second.loop = loop;

    if (curAnim == name) smLoop = loop;
}

void CppAnimate::update(float dt) {
    if (isSpritemapMode) {
        if (paused || animFinished || smTotalFrames <= 0) return;
        float frameDur = (smFPS > 0.0f) ? (1.0f / smFPS) : (1.0f / 24.0f);
        smFrameTimer += dt;
        while (smFrameTimer >= frameDur) {
            smFrameTimer -= frameDur;
            if (reversed) {
                smLogicalFrame--;
                if (smLogicalFrame < 0) {
                    if (smLoop) {
                        smLogicalFrame = smTotalFrames - 1;
                    } else {
                        smLogicalFrame = 0;
                        animFinished   = true;
                        if (onAnimFinished) onAnimFinished(curAnim);
                        break;
                    }
                }
            } else {
                smLogicalFrame++;
                if (smLogicalFrame >= smTotalFrames) {
                    if (smLoop) {
                        smLogicalFrame = 0;
                    } else {
                        smLogicalFrame = smTotalFrames - 1;
                        animFinished   = true;
                        if (onAnimFinished) onAnimFinished(curAnim);
                        break;
                    }
                }
            }
            if (onFrameChange) onFrameChange(curAnim, smLogicalFrame);
        }
        return;
    }
    
    // Original XML path
    const AnimData* animData = getCurAnimData();
    if (!animData || paused || animFinished) return;
    if (animData->frameIndices.empty()) return;

    float frameDuration = (animData->fps > 0.0f) ? (1.0f / animData->fps) : (1.0f / 24.0f);
    int totalFrames = (int)animData->frameIndices.size();
    frameTimer += dt;
    while (frameTimer >= frameDuration) {
        frameTimer -= frameDuration;
        if (reversed) {
            curFrameIdx--;
            if (curFrameIdx < 0) {
                if (animData->loop) {
                    curFrameIdx = totalFrames - 1;
                } else {
                    curFrameIdx  = 0;
                    animFinished = true;
                    if (onAnimFinished) onAnimFinished(curAnim);
                    break;
                }
            }
        } else {
            curFrameIdx++;
            if (curFrameIdx >= totalFrames) {
                if (animData->loop) {
                    curFrameIdx = 0;
                } else {
                    curFrameIdx  = totalFrames - 1;
                    animFinished = true;
                    if (onAnimFinished) onAnimFinished(curAnim);
                    break;
                }
            }
        }
        if (onFrameChange) onFrameChange(curAnim, curFrameIdx);
    }
}

void CppAnimate::draw(float x, float y, float depth, float sx, float sy, C2D_ImageTint* tint) {
    if (!visible) return;

    if (isSpritemapMode) {
        if (!smTex) return;
        GPU_TEXTURE_FILTER_PARAM filt = antialiasing ? GPU_LINEAR : GPU_NEAREST;
        C3D_TexSetFilter(smTex, filt, filt);
        std::string symName;
        auto it = smAnims.find(curAnim);
        if (it != smAnims.end()) {
            symName = it->second.symbolName;
        } else {
            auto sit = smData.symbols.find(curAnim);
            if (sit == smData.symbols.end()) return;
            symName = curAnim;
        }
        
        // Root matrix: canvas-center → (x, y), with overall scale
        float finalScaleX = spritemapScale * scaleX * sx;
        float finalScaleY = spritemapScale * scaleY * sy;
        float canvasCX   = smData.canvasW * 0.5f;
        float canvasCY   = smData.canvasH * 0.5f;
        float rad = angle * (3.14159265f / 180.0f);
        float cosA = cosf(rad);
        float sinA = sinf(rad);

        float flipScaleX = finalScaleX * (flipX ? -1.0f : 1.0f);
        float flipScaleY = finalScaleY * (flipY ? -1.0f : 1.0f);

        AffineMatrix rootMX;
        rootMX.a  = flipScaleX * cosA;
        rootMX.b  = flipScaleX * sinA;
        rootMX.c  = flipScaleY * (-sinA);
        rootMX.d  = flipScaleY * cosA;
        rootMX.tx = -canvasCX * rootMX.a - canvasCY * rootMX.c + x + extraOffsetX;
        rootMX.ty = -canvasCX * rootMX.b - canvasCY * rootMX.d + y + extraOffsetY;
        
        int drawFrame = smLogicalFrame;
        if (it != smAnims.end() && smLogicalFrame >= 0 && smLogicalFrame < (int)it->second.indices.size()) {
            drawFrame = it->second.indices[smLogicalFrame];
        }
        drawSymbol(symName, drawFrame, rootMX, depth, 0, tint, alpha);
        return;
    }

    // Original XML path
    const Frame* f = currentFrame();
    if (!f || !f->tex) return;
    const AnimData* animData = getCurAnimData();
    float finalX = x + (animData ? animData->offX : 0.0f) + extraOffsetX;
    float finalY = y + (animData ? animData->offY : 0.0f) + extraOffsetY;
    float finalSX = sx * scaleX * (flipX ? -1.0f : 1.0f);
    float finalSY = sy * scaleY * (flipY ? -1.0f : 1.0f);
    if (ignoreFrameOffsets) {
        finalX += (float)f->frameX * finalSX;
        finalY += (float)f->frameY * finalSY;
    }
    C2D_ImageTint alphaTint;
    C2D_ImageTint* usedTint = tint;
    if (alpha < 1.0f && !tint) {
        C2D_AlphaImageTint(&alphaTint, alpha);
        usedTint = &alphaTint;
    }
    C3D_TexSetFilter(f->tex, antialiasing ? GPU_LINEAR : GPU_NEAREST, antialiasing ? GPU_LINEAR : GPU_NEAREST);
    drawFrameAt(*f, finalX, finalY, depth, usedTint, finalSX, finalSY);
}

// ── Affine matrix helpers ─────────────────────────────────────────────────────

AffineMatrix CppAnimate::compose(const AffineMatrix& p, const AffineMatrix& c) {
    AffineMatrix r;
    r.a  = c.a * p.a  + c.b * p.c;
    r.b  = c.a * p.b  + c.b * p.d;
    r.c  = c.c * p.a  + c.d * p.c;
    r.d  = c.c * p.b  + c.d * p.d;
    r.tx = c.tx * p.a + c.ty * p.c + p.tx;
    r.ty = c.tx * p.b + c.ty * p.d + p.ty;
    return r;
}

AffineMatrix CppAnimate::applyPivot(const AffineMatrix& mx, const Pivot& trp) {
    return mx;
}

// ── Recursive symbol draw ─────────────────────────────────────────────────────

void CppAnimate::drawSymbol(const std::string& symbolName,
                             int logicalFrame,
                             const AffineMatrix& parentMX,
                             float depth,
                             int recursionDepth,
                             const C2D_ImageTint* tint,
                             float parentAlpha) const {
    if (recursionDepth > 8) return;
    if (parentAlpha <= 0.001f) return;
    auto sit = smData.symbols.find(symbolName);
    if (sit == smData.symbols.end()) return;
    const SpritemapSymbol& sym = sit->second;
    int totalDur = sym.duration();
    if (totalDur <= 0) return;
    int frame = logicalFrame % totalDur;

    auto renderKeyframe = [&](const SpritemapKeyframe* currentKf) {
        for (const auto& elem : currentKf->elements) {
            if (elem.isAtlasSprite) {
                float finalAlpha = parentAlpha * elem.asi.alpha;
                if (finalAlpha <= 0.001f) continue;
                AffineMatrix composed = compose(parentMX, elem.asi.mx);
                drawPiece(elem.asi.pieceName, composed, depth, tint, finalAlpha);
            } else {
                const SymbolInstance& si = elem.si;
                float childAlpha = parentAlpha * si.alpha;
                if (childAlpha <= 0.001f) continue;

                auto childIt = smData.symbols.find(si.symbolName);
                if (childIt == smData.symbols.end()) continue;
                int childTotal = childIt->second.duration();
                if (childTotal <= 0) continue;

                int elapsed = logicalFrame - currentKf->index;
                if (elapsed < 0) elapsed = 0;

                int childFrame;
                if (si.loopType == "SF") {
                    childFrame = si.firstFrame;
                } else if (si.loopType == "PO") {
                    childFrame = si.firstFrame + elapsed;
                    if (childFrame >= childTotal) childFrame = childTotal - 1;
                } else {
                    childFrame = (si.firstFrame + elapsed) % childTotal;
                }

                AffineMatrix childMX  = applyPivot(si.mx, si.trp);
                AffineMatrix composed = compose(parentMX, childMX);
                drawSymbol(si.symbolName, childFrame, composed, depth, recursionDepth + 1, tint, childAlpha);
            }
        }
    };

    for (int li = (int)sym.layers.size() - 1; li >= 0; li--) {
        const auto& layer = sym.layers[li];
        if (layer.layerType == "Clp") {
            continue;
        }

        const SpritemapKeyframe* kf = sym.getKeyframe(li, frame);
        if (!kf) continue;

        if (!layer.clippedBy.empty()) {
            int maskIdx = -1;
            for (int i = 0; i < (int)sym.layers.size(); i++) {
                if (sym.layers[i].name == layer.clippedBy) {
                    maskIdx = i;
                    break;
                }
            }

            const SpritemapKeyframe* maskKf = (maskIdx >= 0) ? sym.getKeyframe(maskIdx, frame) : nullptr;
            if (maskKf && !maskKf->elements.empty()) {
                C2D_Flush();
                C3D_StencilTest(true, GPU_ALWAYS, 1, 0xFF, 0xFF);
                C3D_StencilOp(GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE);
                C3D_DepthTest(true, GPU_ALWAYS, (GPU_WRITEMASK)0);

                renderKeyframe(maskKf);

                C2D_Flush();
                C3D_StencilTest(true, GPU_EQUAL, 1, 0xFF, 0x00);
                C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_KEEP);
                C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);

                renderKeyframe(kf);

                C2D_Flush();
                C3D_StencilTest(true, GPU_ALWAYS, 0, 0xFF, 0xFF);
                C3D_StencilOp(GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE);
                C3D_DepthTest(true, GPU_ALWAYS, (GPU_WRITEMASK)0);

                renderKeyframe(maskKf);

                C2D_Flush();
                C3D_StencilTest(false, GPU_ALWAYS, 0, 0xFF, 0xFF);
                C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
                continue;
            } else {
                continue;
            }
        }

        renderKeyframe(kf);
    }
}

// ── Draw one atlas piece with an affine matrix ────────────────────────────────

void CppAnimate::drawPiece(const std::string& pieceName,
                            const AffineMatrix& mx,
                            float depth,
                            const C2D_ImageTint* tint,
                            float pieceAlpha) const {
    if (pieceAlpha <= 0.001f) return;
    if (!smTex) return;
    auto pit = smData.atlas.find(pieceName);
    if (pit == smData.atlas.end()) return;
    const SpritemapPiece& piece = pit->second;

    Tex3DS_SubTexture uv;
    uv.width  = (u16)piece.w;
    uv.height = (u16)piece.h;
    if (piece.hasUv) {
        uv.left   = piece.uvLeft;
        uv.top    = piece.uvTop;
        uv.right  = piece.uvRight;
        uv.bottom = piece.uvBottom;
    } else {
        static Tex3DS_SubTexture defaultSubtex;
        defaultSubtex.width = (u16)smTex->width;
        defaultSubtex.height = (u16)smTex->height;
        defaultSubtex.left = 0.0f;
        defaultSubtex.top = 0.0f;
        defaultSubtex.right = 1.0f;
        defaultSubtex.bottom = 1.0f;

        const Tex3DS_SubTexture* sub = smSubtex ? smSubtex : &defaultSubtex;
        float rw = sub->right - sub->left;
        float rh = sub->bottom - sub->top;
        float refW = (float)sub->width;
        float refH = (float)sub->height;

        uv.left   = sub->left + ((float)piece.x * rw / refW);
        uv.top    = sub->top  + ((float)piece.y * rh / refH);
        uv.right  = sub->left + ((float)(piece.x + piece.w) * rw / refW);
        uv.bottom = sub->top  + ((float)(piece.y + piece.h) * rh / refH);
    }

    float A = mx.a;
    float B = mx.b;
    float C = mx.c;
    float D = mx.d;

    if (piece.rotated) {
        A = -mx.c;
        B = -mx.d;
        C = mx.a;
        D = mx.b;
    }

    float scaleYf = sqrtf(C * C + D * D) * spritemapTextureScale;
    float angle   = atan2f(-C, D);
    float cosA    = cosf(angle);
    float sinA    = sinf(angle);
    float rawScaleX = (A * cosA + B * sinA) * spritemapTextureScale;
    float scaleXf = rawScaleX;

    // Bypass Citro2D negative scale bugs by swapping texture coordinates
    if (scaleXf < 0.0f) {
        scaleXf = -scaleXf;
        std::swap(uv.left, uv.right);
    }
    if (scaleYf < 0.0f) {
        scaleYf = -scaleYf;
        std::swap(uv.top, uv.bottom);
    }

    C2D_Image img = { smTex, &uv };

    // Local unrotated dimensions
    float localW = (piece.rotated ? (float)piece.h : (float)piece.w) * spritemapTextureScale;
    float localH = (piece.rotated ? (float)piece.w : (float)piece.h) * spritemapTextureScale;

    float cx = mx.a * (localW * 0.5f) + mx.c * (localH * 0.5f) + mx.tx;
    float cy = mx.b * (localW * 0.5f) + mx.d * (localH * 0.5f) + mx.ty;

    C2D_ImageTint alphaTint;
    const C2D_ImageTint* usedTint = tint;
    if (!usedTint) {
        if (pieceAlpha < 0.999f) {
            C2D_AlphaImageTint(&alphaTint, pieceAlpha);
            usedTint = &alphaTint;
        }
    } else {
        if (pieceAlpha < 0.999f) {
            alphaTint = *usedTint;
            for (int i = 0; i < 4; i++) {
                u32 col = alphaTint.corners[i].color;
                u8 a = (u8)((col >> 24) & 0xFF);
                u8 newA = (u8)(a * pieceAlpha);
                alphaTint.corners[i].color = (col & 0x00FFFFFF) | ((u32)newA << 24);
            }
            usedTint = &alphaTint;
        }
    }

    float shearY = 0.0f;
    float divisor = rawScaleX;
    if (divisor != 0.0f) {
        shearY = (-A * sinA + B * cosA) / divisor;
    }

    C3D_Mtx originalMtx;
    bool hasShear = (fabsf(shearY) > 0.001f);
    if (hasShear) {
        C2D_ViewSave(&originalMtx);
        C2D_ViewTranslate(cx, cy);
        C2D_ViewRotate(angle);
        C2D_ViewShear(0.0f, shearY);
        C2D_ViewRotate(-angle);
        C2D_ViewTranslate(-cx, -cy);
    }

    C2D_DrawImageAtRotated(img, cx, cy, depth, angle,
                           usedTint, scaleXf, scaleYf);

    if (hasShear) {
        C2D_ViewRestore(&originalMtx);
    }
}
