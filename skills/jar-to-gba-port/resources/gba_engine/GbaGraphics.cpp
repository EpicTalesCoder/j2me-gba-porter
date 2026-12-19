#include "gba_engine/GbaGraphics.hpp"

#if defined(GBA_TARGET)
#include "bn_affine_mat_attributes.h"
#include "bn_sprite_affine_mat_ptr.h"
#include "bn_sprite_affine_mats.h"
#include "bn_sprite_shape_size.h"
#endif

namespace gba_engine {

void GbaGraphics::beginFrame(int width, int height) {
    width_ = width > 0 ? width : gba_limits::kScreenWidth;
    height_ = height > 0 ? height : gba_limits::kScreenHeight;
    tx_ = 0;
    ty_ = 0;
    resetClip();
    drawCount_ = 0;
    droppedOam_ = 0;
    droppedAffine_ = 0;

#if defined(GBA_TARGET)
    // Destroys last frame's sprite_ptr handles (frees their OAM entries / affine mats); tiles of the same
    // sprite_item + graphics index are cached by Butano and re-used when recreated this frame.
    oamPool_.clear();
    for (bn::optional<bn::sprite_affine_mat_ptr>& mat : affineMats_) {
        mat.reset();
    }
#endif
}

void GbaGraphics::endFrame() {
    if (drawCount_ > peakSprites_) {
        peakSprites_ = drawCount_;
    }
}

void GbaGraphics::setColor(uint32_t rgb) {
    colorRgb_ = rgb & 0x00FFFFFFu;
    colorBgr555_ = rgb888ToBgr555(colorRgb_);
}

void GbaGraphics::setColor(int r, int g, int b) {
    const uint32_t rr = static_cast<uint32_t>(r < 0 ? 0 : (r > 255 ? 255 : r));
    const uint32_t gg = static_cast<uint32_t>(g < 0 ? 0 : (g > 255 ? 255 : g));
    const uint32_t bb = static_cast<uint32_t>(b < 0 ? 0 : (b > 255 ? 255 : b));
    setColor((rr << 16) | (gg << 8) | bb);
}

void GbaGraphics::setClip(int x, int y, int w, int h) {
    const Rect requested{x + tx_, y + ty_, w < 0 ? 0 : w, h < 0 ? 0 : h};
    const Rect screen{0, 0, width_, height_};
    clip_ = requested.intersected(screen);
}

void GbaGraphics::clipRect(int x, int y, int w, int h) {
    const Rect requested{x + tx_, y + ty_, w < 0 ? 0 : w, h < 0 ? 0 : h};
    clip_ = clip_.intersected(requested);
}

void GbaGraphics::resetClip() {
    clip_ = Rect{0, 0, width_, height_};
}

void GbaGraphics::applyAnchor(int& x, int& y, int w, int h, int anchor) const {
    if (anchor & HCENTER) {
        x -= w / 2;
    } else if (anchor & RIGHT) {
        x -= w;
    }
    if (anchor & VCENTER) {
        y -= h / 2;
    } else if (anchor & (BOTTOM | BASELINE)) {
        y -= h;
    }
}

void GbaGraphics::decomposeTransform(int transform, bool& outHFlip, bool& outVFlip, int& outRotationCw) {
    // J2ME javax.microedition.lcdui.game.Sprite: mirror (about the vertical axis) is applied first,
    // then a clockwise rotation.
    outHFlip = false;
    outVFlip = false;
    outRotationCw = 0;
    switch (transform) {
        case TRANS_MIRROR_ROT180: // mirror + 180 == vertical flip
            outVFlip = true;
            break;
        case TRANS_MIRROR:
            outHFlip = true;
            break;
        case TRANS_ROT180:
            outHFlip = true;
            outVFlip = true;
            break;
        case TRANS_MIRROR_ROT270:
            outHFlip = true;
            outRotationCw = 270;
            break;
        case TRANS_ROT90:
            outRotationCw = 90;
            break;
        case TRANS_ROT270:
            outRotationCw = 270;
            break;
        case TRANS_MIRROR_ROT90:
            outHFlip = true;
            outRotationCw = 90;
            break;
        case TRANS_NONE:
        default:
            break;
    }
}

void GbaGraphics::transformToFlips(int transform, bool& outHFlip, bool& outVFlip) {
    int rot = 0;
    decomposeTransform(transform, outHFlip, outVFlip, rot);
}

bool GbaGraphics::drawSprite(GbaSpriteRef item, int x, int y, int w, int h, int anchor,
                             int transform, uint16_t tileIndex, uint8_t zOrder) {
    bool hFlip = false;
    bool vFlip = false;
    int rotationCw = 0;
    decomposeTransform(transform, hFlip, vFlip, rotationCw);

    // J2ME drawRegion anchors the TRANSFORMED region: 90/270 rotations swap width and height.
    const bool swapAxes = rotationCw == 90 || rotationCw == 270;
    const int boxW = swapAxes ? h : w;
    const int boxH = swapAxes ? w : h;

    int dx = x + tx_;
    int dy = y + ty_;
    applyAnchor(dx, dy, boxW, boxH, anchor);

    const Rect spriteRect{dx, dy, boxW, boxH};
    if (!spriteRect.intersects(clip_)) {
        return false;
    }

    if (drawCount_ >= kMaxOamSprites) {
        ++droppedOam_;
        return false;
    }

    SpriteDrawRecord& rec = records_[drawCount_++];
    rec.screenX = static_cast<int16_t>(dx);
    rec.screenY = static_cast<int16_t>(dy);
    rec.width = static_cast<int16_t>(boxW);
    rec.height = static_cast<int16_t>(boxH);
    rec.tileIndex = tileIndex;
    rec.zOrder = zOrder;
    rec.hFlip = hFlip;
    rec.vFlip = vFlip;
    rec.clippedOut = false;
    rec.rotationCw = static_cast<uint16_t>(rotationCw);

#if defined(GBA_TARGET)
    if (item && !oamPool_.full()) {
        bn::sprite_ptr spr = item->create_sprite(0, 0, static_cast<int>(tileIndex));
        const bn::sprite_shape_size shape = spr.shape_size();
        spr.set_z_order(static_cast<int>(zOrder));

        bool rotated = false;
        if (rotationCw != 0) {
            // decomposeTransform only produces rotationCw in {90, 270} with vFlip == false (4 combos).
            const size_t matIdx = static_cast<size_t>((rotationCw == 270 ? 1 : 0) | (hFlip ? 2 : 0));
            if (!affineMats_[matIdx] && bn::sprite_affine_mats::available_count() > 0) {
                // Affine path: flips must live in the affine matrix (OAM flip bits are reused in affine mode).
                // Butano angles are counter-clockwise, J2ME rotations are clockwise.
                bn::affine_mat_attributes attributes;
                attributes.set_rotation_angle(360 - rotationCw);
                attributes.set_horizontal_flip(hFlip);
                attributes.set_vertical_flip(vFlip);
                affineMats_[matIdx] = bn::sprite_affine_mat_ptr::create(attributes);
            }
            if (affineMats_[matIdx]) {
                spr.set_affine_mat(*affineMats_[matIdx]);
                // Rotation is about the sprite (shape) center; keep it at the center of the anchor box.
                // Assumes the image fills its sprite shape (pre-rotate padded art instead).
                spr.set_position(dx + (boxW / 2) - (gba_limits::kScreenWidth / 2),
                                 dy + (boxH / 2) - (gba_limits::kScreenHeight / 2));
                rotated = true;
            } else {
                ++droppedAffine_; // out of affine matrices: draw unrotated rather than BN_ERROR
            }
        }
        if (!rotated) {
            spr.set_horizontal_flip(hFlip);
            spr.set_vertical_flip(vFlip);
            // The image sits at the top-left of a possibly larger legal shape (e.g. 24x20 in 32x32);
            // a flip mirrors the whole shape, so shift by the padding to keep the image at (dx, dy).
            const int padX = shape.width() > w ? shape.width() - w : 0;
            const int padY = shape.height() > h ? shape.height() - h : 0;
            spr.set_top_left_position(dx - (hFlip ? padX : 0), dy - (vFlip ? padY : 0));
        }
        oamPool_.push_back(bn::move(spr));
    }
#else
    (void)item;
#endif
    return true;
}

bool GbaGraphics::setRegularBg(int layer, GbaBgRef item, int scrollX, int scrollY) {
    if (layer < 0 || layer >= kMaxBgLayers) {
        return false;
    }
#if defined(GBA_TARGET)
    if (!item) {
        bgLayers_[layer].reset();
        return false;
    }
    // Release the previous background first so swapping two large BGs fits inside 64 KB BG VRAM.
    bgLayers_[layer].reset();
    // Regular BG maps are >= 256x256 with the J2ME image padded at the top-left, so place the map's top-left
    // corner (not its center, which is what create_bg(x, y) positions) at (-scrollX, -scrollY).
    bn::regular_bg_ptr bg = item->create_bg(0, 0);
    bg.set_top_left_position(-scrollX, -scrollY);
    bg.set_priority(3 - layer);
    bgLayers_[layer] = bn::move(bg);
#else
    (void)item;
    (void)scrollX;
    (void)scrollY;
#endif
    return true;
}

void GbaGraphics::clearRegularBg(int layer) {
    if (layer < 0 || layer >= kMaxBgLayers) {
        return;
    }
#if defined(GBA_TARGET)
    bgLayers_[layer].reset();
#endif
}

} // namespace gba_engine
