#include "gba_engine/GbaGraphics.hpp"

namespace gba_engine {

void GbaGraphics::beginFrame(int width, int height) {
    width_ = width > 0 ? width : gba_limits::kScreenWidth;
    height_ = height > 0 ? height : gba_limits::kScreenHeight;
    tx_ = 0;
    ty_ = 0;
    resetClip();
    drawCount_ = 0;
    droppedOam_ = 0;

#if defined(GBA_TARGET)
    oamPool_.clear();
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

void GbaGraphics::transformToFlips(int transform, bool& outHFlip, bool& outVFlip) {
    outHFlip = false;
    outVFlip = false;
    switch (transform) {
        case TRANS_MIRROR:
            outHFlip = true;
            break;
        case TRANS_MIRROR_ROT180:
            outVFlip = true;
            break;
        case TRANS_ROT180:
            outHFlip = true;
            outVFlip = true;
            break;
        case TRANS_MIRROR_ROT90:
        case TRANS_MIRROR_ROT270:
            outHFlip = true;
            break;
        default:
            break;
    }
}

bool GbaGraphics::drawSprite(GbaSpriteRef item, int x, int y, int w, int h, int anchor,
                             int transform, uint16_t tileIndex, uint8_t zOrder) {
    int dx = x + tx_;
    int dy = y + ty_;
    applyAnchor(dx, dy, w, h, anchor);

    const Rect spriteRect{dx, dy, w, h};
    if (!spriteRect.intersects(clip_)) {
        return false;
    }

    if (drawCount_ >= kMaxOamSprites) {
        ++droppedOam_;
        return false;
    }

    bool hFlip = false;
    bool vFlip = false;
    transformToFlips(transform, hFlip, vFlip);

    SpriteDrawRecord& rec = records_[drawCount_++];
    rec.screenX = static_cast<int16_t>(dx);
    rec.screenY = static_cast<int16_t>(dy);
    rec.width = static_cast<int16_t>(w);
    rec.height = static_cast<int16_t>(h);
    rec.tileIndex = tileIndex;
    rec.zOrder = zOrder;
    rec.hFlip = hFlip;
    rec.vFlip = vFlip;
    rec.clippedOut = false;

#if defined(GBA_TARGET)
    if (item && !oamPool_.full()) {
        // Butano sprite coordinates are relative to screen center (0,0) = (120, 80)
        const int centerX = dx + (w / 2) - (width_ / 2);
        const int centerY = dy + (h / 2) - (height_ / 2);
        bn::sprite_ptr spr = item->create_sprite(centerX, centerY, static_cast<int>(tileIndex));
        spr.set_horizontal_flip(hFlip);
        spr.set_vertical_flip(vFlip);
        spr.set_z_order(static_cast<int>(zOrder));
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
    bgLayers_[layer] = item->create_bg(-scrollX, -scrollY);
    bgLayers_[layer]->set_priority(3 - layer);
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
