#include "gba_platform/GbaDisplay.hpp"
#include "gba_platform/GbaPlatform.hpp"

#if defined(GBA_TARGET)
#include "bn_bg_palettes.h"
#include "bn_color.h"
#include "bn_core.h"
#endif

namespace gba_platform {

namespace {

ViewportTransform g_vp{};
CpuBudgetStatus g_cpu{};

int clampInt(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void recomputeViewport() {
    const int sw = g_vp.srcWidth > 0 ? g_vp.srcWidth : GbaDisplay::kScreenWidth;
    const int sh = g_vp.srcHeight > 0 ? g_vp.srcHeight : GbaDisplay::kScreenHeight;

    if (g_vp.mode == ViewportMode::Fit) {
        // Aspect-preserving fixed-point scale to fit srcWidth x srcHeight inside 240 x 160
        const gba_engine::FixedQ12 sx = gba_engine::FixedQ12::fromRatio(GbaDisplay::kScreenWidth, sw);
        const gba_engine::FixedQ12 sy = gba_engine::FixedQ12::fromRatio(GbaDisplay::kScreenHeight, sh);
        gba_engine::FixedQ12 s = (sx < sy) ? sx : sy;
        if (s > gba_engine::FixedQ12(1)) {
            // Do not upscale small J2ME canvases beyond 1:1 in Fit mode; center cleanly.
            s = gba_engine::FixedQ12(1);
        }
        g_vp.scale = s;
        g_vp.camX = 0;
        g_vp.camY = 0;
        g_vp.viewWidth = static_cast<int16_t>((gba_engine::FixedQ12::fromInt(sw) * s).roundInt());
        g_vp.viewHeight = static_cast<int16_t>((gba_engine::FixedQ12::fromInt(sh) * s).roundInt());
        g_vp.offsetX = static_cast<int16_t>((GbaDisplay::kScreenWidth - g_vp.viewWidth) / 2);
        g_vp.offsetY = static_cast<int16_t>((GbaDisplay::kScreenHeight - g_vp.viewHeight) / 2);
        return;
    }

    // 1:1 pixel mapping (Crop or PanCamera)
    g_vp.scale = gba_engine::FixedQ12(1);
    g_vp.viewWidth = static_cast<int16_t>(sw < GbaDisplay::kScreenWidth ? sw : GbaDisplay::kScreenWidth);
    g_vp.viewHeight = static_cast<int16_t>(sh < GbaDisplay::kScreenHeight ? sh : GbaDisplay::kScreenHeight);
    g_vp.offsetX = static_cast<int16_t>(sw < GbaDisplay::kScreenWidth ? (GbaDisplay::kScreenWidth - sw) / 2 : 0);
    g_vp.offsetY = static_cast<int16_t>(sh < GbaDisplay::kScreenHeight ? (GbaDisplay::kScreenHeight - sh) / 2 : 0);

    if (g_vp.mode == ViewportMode::Crop) {
        g_vp.camX = static_cast<int16_t>(g_vp.maxCamX() / 2);
        g_vp.camY = static_cast<int16_t>(g_vp.maxCamY() / 2);
    } else {
        g_vp.camX = static_cast<int16_t>(clampInt(g_vp.camX, 0, g_vp.maxCamX()));
        g_vp.camY = static_cast<int16_t>(clampInt(g_vp.camY, 0, g_vp.maxCamY()));
    }
}

} // namespace

int ViewportTransform::mapX(int srcX) const {
    if (mode == ViewportMode::Fit) {
        return offsetX + (gba_engine::FixedQ12::fromInt(srcX) * scale).roundInt();
    }
    return offsetX + (srcX - camX);
}

int ViewportTransform::mapY(int srcY) const {
    if (mode == ViewportMode::Fit) {
        return offsetY + (gba_engine::FixedQ12::fromInt(srcY) * scale).roundInt();
    }
    return offsetY + (srcY - camY);
}

gba_engine::Rect ViewportTransform::mapRect(int srcX, int srcY, int srcW, int srcH) const {
    const int x0 = mapX(srcX);
    const int y0 = mapY(srcY);
    if (mode == ViewportMode::Fit) {
        const int x1 = mapX(srcX + srcW);
        const int y1 = mapY(srcY + srcH);
        return gba_engine::Rect{x0, y0, x1 - x0, y1 - y0};
    }
    return gba_engine::Rect{x0, y0, srcW, srcH};
}

bool ViewportTransform::isVisible(int srcX, int srcY, int srcW, int srcH) const {
    const gba_engine::Rect mapped = mapRect(srcX, srcY, srcW, srcH);
    const gba_engine::Rect screen{0, 0, GbaDisplay::kScreenWidth, GbaDisplay::kScreenHeight};
    return mapped.intersects(screen);
}

void GbaDisplay::init(int srcWidth, int srcHeight, ViewportMode mode) {
#if defined(GBA_TARGET)
    bn::bg_palettes::set_transparent_color(bn::color(0, 0, 0));
#endif
    g_vp.srcWidth = static_cast<int16_t>(srcWidth > 0 ? srcWidth : kScreenWidth);
    g_vp.srcHeight = static_cast<int16_t>(srcHeight > 0 ? srcHeight : kScreenHeight);
    g_vp.mode = mode;
    g_vp.camX = 0;
    g_vp.camY = 0;
    recomputeViewport();
    resetCpuBudgetCounters();
}

void GbaDisplay::initPreset(J2meResolutionPreset preset, ViewportMode mode) {
    switch (preset) {
        case J2meResolutionPreset::Res128x160: init(128, 160, mode); break;
        case J2meResolutionPreset::Res176x208: init(176, 208, mode); break;
        case J2meResolutionPreset::Res240x320: init(240, 320, mode); break;
        case J2meResolutionPreset::Res240x160:
        default:
            init(240, 160, mode);
            break;
    }
}

void GbaDisplay::setSourceResolution(int srcWidth, int srcHeight) {
    g_vp.srcWidth = static_cast<int16_t>(srcWidth > 0 ? srcWidth : kScreenWidth);
    g_vp.srcHeight = static_cast<int16_t>(srcHeight > 0 ? srcHeight : kScreenHeight);
    recomputeViewport();
}

void GbaDisplay::setMode(ViewportMode mode) {
    g_vp.mode = mode;
    recomputeViewport();
}

ViewportMode GbaDisplay::cycleMode() {
    const uint8_t next = static_cast<uint8_t>((static_cast<uint8_t>(g_vp.mode) + 1) % 3);
    setMode(static_cast<ViewportMode>(next));
    return g_vp.mode;
}

void GbaDisplay::setCamera(int camX, int camY) {
    if (g_vp.mode != ViewportMode::PanCamera) {
        return;
    }
    g_vp.camX = static_cast<int16_t>(clampInt(camX, 0, g_vp.maxCamX()));
    g_vp.camY = static_cast<int16_t>(clampInt(camY, 0, g_vp.maxCamY()));
}

void GbaDisplay::panCamera(int dx, int dy) {
    setCamera(static_cast<int>(g_vp.camX) + dx, static_cast<int>(g_vp.camY) + dy);
}

void GbaDisplay::focusCameraOn(int targetSrcX, int targetSrcY) {
    setCamera(targetSrcX - (kScreenWidth / 2), targetSrcY - (kScreenHeight / 2));
}

const ViewportTransform& GbaDisplay::viewport() {
    return g_vp;
}

const char* GbaDisplay::modeName(ViewportMode mode) {
    switch (mode) {
        case ViewportMode::Crop:      return "Crop";
        case ViewportMode::PanCamera: return "PanCamera";
        case ViewportMode::Fit:       return "Fit";
        default:                      return "Unknown";
    }
}

CpuBudgetStatus GbaDisplay::updateCpuBudget(int warnThresholdPct, int criticalThresholdPct) {
    const int32_t q12 = GbaPlatform::lastCpuUsageQ12();
    const int pct = static_cast<int>((static_cast<int64_t>(q12) * 100 + (gba_engine::FixedQ12::kOne >> 1)) /
                                     gba_engine::FixedQ12::kOne);
    g_cpu.lastUsageQ12 = q12;
    g_cpu.usagePercent = pct;
    g_cpu.warn = (pct >= warnThresholdPct);
    g_cpu.critical = (pct >= criticalThresholdPct);
    if (g_cpu.warn) {
        ++g_cpu.warnFrames;
    }
    if (g_cpu.critical) {
        ++g_cpu.dropFrames;
    }
    return g_cpu;
}

const CpuBudgetStatus& GbaDisplay::lastCpuBudget() {
    return g_cpu;
}

void GbaDisplay::resetCpuBudgetCounters() {
    g_cpu = CpuBudgetStatus{};
}

} // namespace gba_platform
