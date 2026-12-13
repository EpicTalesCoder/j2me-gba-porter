#pragma once

#include "gba_engine/GbaTypes.hpp"
#include <cstdint>

namespace gba_platform {

enum class ViewportMode : uint8_t {
    Crop = 0,       // 1:1 center-crop onto 240x160 (centered with letterbox/pillarbox if smaller)
    PanCamera = 1,  // 1:1 240x160 scrolling window inside larger J2ME canvas (e.g. 176x208, 240x320)
    Fit = 2         // Aspect-preserving fixed-point scale to fit inside 240x160
};

enum class J2meResolutionPreset : uint8_t {
    Res128x160 = 0,
    Res176x208 = 1,
    Res240x320 = 2,
    Res240x160 = 3
};

struct ViewportTransform {
    ViewportMode mode = ViewportMode::PanCamera;
    int16_t srcWidth = 240;
    int16_t srcHeight = 320;
    int16_t camX = 0;
    int16_t camY = 0;
    int16_t offsetX = 0; // GBA screen destination X offset (centering)
    int16_t offsetY = 0; // GBA screen destination Y offset (centering)
    int16_t viewWidth = 240;
    int16_t viewHeight = 160;
    gba_engine::FixedQ12 scale = gba_engine::FixedQ12(1);

    int maxCamX() const {
        return srcWidth > gba_limits::kScreenWidth ? (srcWidth - gba_limits::kScreenWidth) : 0;
    }

    int maxCamY() const {
        return srcHeight > gba_limits::kScreenHeight ? (srcHeight - gba_limits::kScreenHeight) : 0;
    }

    gba_engine::Rect viewportRect() const {
        return gba_engine::Rect{offsetX, offsetY, viewWidth, viewHeight};
    }

    int mapX(int srcX) const;
    int mapY(int srcY) const;
    gba_engine::Rect mapRect(int srcX, int srcY, int srcW, int srcH) const;
    bool isVisible(int srcX, int srcY, int srcW, int srcH) const;
};

struct CpuBudgetStatus {
    int32_t lastUsageQ12 = 0;
    int usagePercent = 0;
    bool warn = false;      // >= warnThresholdPct (default 85%)
    bool critical = false;  // >= criticalThresholdPct (default 100%)
    uint32_t warnFrames = 0;
    uint32_t dropFrames = 0;
};

class GbaDisplay {
public:
    static constexpr int kScreenWidth = gba_limits::kScreenWidth;
    static constexpr int kScreenHeight = gba_limits::kScreenHeight;

    static void init(int srcWidth = 240, int srcHeight = 320, ViewportMode mode = ViewportMode::PanCamera);
    static void initPreset(J2meResolutionPreset preset, ViewportMode mode = ViewportMode::PanCamera);

    static void setSourceResolution(int srcWidth, int srcHeight);
    static void setMode(ViewportMode mode);
    static ViewportMode cycleMode();

    static void setCamera(int camX, int camY);
    static void panCamera(int dx, int dy);
    static void focusCameraOn(int targetSrcX, int targetSrcY);

    static const ViewportTransform& viewport();
    static const char* modeName(ViewportMode mode);

    // CPU budget monitoring wrapping bn::core::last_cpu_usage()
    static CpuBudgetStatus updateCpuBudget(int warnThresholdPct = 85, int criticalThresholdPct = 100);
    static const CpuBudgetStatus& lastCpuBudget();
    static void resetCpuBudgetCounters();
};

} // namespace gba_platform
