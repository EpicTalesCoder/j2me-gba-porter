#pragma once

#include "gba_engine/GbaTypes.hpp"
#include "gba_platform/GbaDisplay.hpp"
#include <array>
#include <cstdint>

#if defined(GBA_TARGET)
#include "bn_optional.h"
#include "bn_regular_bg_item.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sprite_affine_mat_ptr.h"
#include "bn_sprite_item.h"
#include "bn_sprite_ptr.h"
#include "bn_vector.h"
#endif

namespace gba_engine {

/// Converts J2ME 0xRRGGBB into GBA 15-bit BGR555 color.
inline constexpr uint16_t rgb888ToBgr555(uint32_t rgb) {
    const uint16_t r = static_cast<uint16_t>((rgb >> 19) & 0x1Fu);
    const uint16_t g = static_cast<uint16_t>((rgb >> 11) & 0x1Fu);
    const uint16_t b = static_cast<uint16_t>((rgb >> 3) & 0x1Fu);
    return static_cast<uint16_t>((b << 10) | (g << 5) | r);
}

struct SpriteDrawRecord {
    int16_t screenX = 0;
    int16_t screenY = 0;
    int16_t width = 0;
    int16_t height = 0;
    uint16_t tileIndex = 0;
    uint8_t zOrder = 0;
    bool hFlip = false;
    bool vFlip = false;
    bool clippedOut = false;
    uint16_t rotationCw = 0; // 0, 90 or 270 (clockwise, J2ME convention); 180 is expressed as hFlip+vFlip
};

#if defined(GBA_TARGET)
using GbaSpriteRef = const bn::sprite_item*;
using GbaBgRef = const bn::regular_bg_item*;
#else
using GbaSpriteRef = const void*;
using GbaBgRef = const void*;
#endif

/// J2ME-Graphics-like 2D submitter on top of Butano sprites/regular BGs.
/// Coordinate space: GBA SCREEN pixels (0..239 x 0..159), i.e. J2ME canvas coordinates must already be mapped
/// through GbaDisplay::viewport().mapX/mapY (PanCamera/Crop/Fit) before calling drawSprite.
/// Sprites are placed by the TOP-LEFT of the image (prepare_gba_assets.py pads images into the next legal
/// sprite shape with the image at the shape's top-left; flips are compensated for that padding).
class GbaGraphics {
public:
    static constexpr int kMaxOamSprites = gba_limits::kMaxOamSprites;
    static constexpr int kMaxBgLayers = 4;

    void beginFrame(int width = gba_limits::kScreenWidth, int height = gba_limits::kScreenHeight);
    void endFrame();

    void translate(int dx, int dy) { tx_ += dx; ty_ += dy; }
    int getTranslateX() const { return tx_; }
    int getTranslateY() const { return ty_; }

    int width() const { return width_; }
    int height() const { return height_; }

    void setColor(uint32_t rgb);
    void setColor(int r, int g, int b);
    uint32_t getColor() const { return colorRgb_; }
    uint16_t getColorBgr555() const { return colorBgr555_; }

    void setClip(int x, int y, int w, int h);
    void clipRect(int x, int y, int w, int h);
    void resetClip();
    int getClipX() const { return clip_.x - tx_; }
    int getClipY() const { return clip_.y - ty_; }
    int getClipWidth() const { return clip_.w; }
    int getClipHeight() const { return clip_.h; }
    const Rect& screenClipRect() const { return clip_; }

    void applyAnchor(int& x, int& y, int w, int h, int anchor) const;

    /// Decomposes a J2ME Sprite/drawRegion transform (0..7) into "mirror first, then rotate clockwise".
    /// TRANS_ROT180 / TRANS_MIRROR_ROT180 become pure flips (no affine matrix needed); the 90/270 transforms
    /// need an affine sprite (Butano has only 32 affine matrices) or pre-rotated frames.
    static void decomposeTransform(int transform, bool& outHFlip, bool& outVFlip, int& outRotationCw);
    /// Flip part only (rotation part dropped). Exact for transforms 0..3; for 4..7 use decomposeTransform.
    static void transformToFlips(int transform, bool& outHFlip, bool& outVFlip);
    /// True for TRANS_ROT90/ROT270/MIRROR_ROT90/MIRROR_ROT270 (J2ME swaps width/height for anchoring).
    static constexpr bool transformSwapsAxes(int transform) { return transform >= TRANS_MIRROR_ROT270; }

    /// Submits a sprite into the current frame's OAM pool (respecting clip, anchor, and 128-OAM limit).
    /// (x, y, anchor) follow J2ME drawRegion semantics: for 90/270 transforms the anchor box is h x w.
    /// Returns false if clipped out or if OAM budget (128 sprites) is exhausted.
    bool drawSprite(GbaSpriteRef item, int x, int y, int w, int h, int anchor,
                    int transform = TRANS_NONE, uint16_t tileIndex = 0, uint8_t zOrder = 0);

    bool setRegularBg(int layer, GbaBgRef item, int scrollX = 0, int scrollY = 0);
    void clearRegularBg(int layer);

    // OAM & VRAM budget telemetry
    int spritesUsed() const { return static_cast<int>(drawCount_); }
    int spritesPeak() const { return static_cast<int>(peakSprites_); }
    int spritesDroppedOam() const { return static_cast<int>(droppedOam_); }
    /// 90/270-rotated sprites drawn unrotated because all 32 Butano affine matrices were in use.
    int spritesDroppedAffine() const { return static_cast<int>(droppedAffine_); }
    bool isOamBudgetExceeded() const { return droppedOam_ > 0; }
    const SpriteDrawRecord* recordedSprites() const { return records_.data(); }

private:
    int width_ = gba_limits::kScreenWidth;
    int height_ = gba_limits::kScreenHeight;
    int tx_ = 0;
    int ty_ = 0;
    uint32_t colorRgb_ = 0x000000u;
    uint16_t colorBgr555_ = 0;
    Rect clip_{0, 0, gba_limits::kScreenWidth, gba_limits::kScreenHeight};

    std::array<SpriteDrawRecord, kMaxOamSprites> records_{};
    uint16_t drawCount_ = 0;
    uint16_t peakSprites_ = 0;
    uint16_t droppedOam_ = 0;
    uint16_t droppedAffine_ = 0;

#if defined(GBA_TARGET)
    bn::vector<bn::sprite_ptr, kMaxOamSprites> oamPool_;
    bn::optional<bn::regular_bg_ptr> bgLayers_[kMaxBgLayers];
    bn::optional<bn::sprite_affine_mat_ptr> affineMats_[4];
#endif
};

} // namespace gba_engine
