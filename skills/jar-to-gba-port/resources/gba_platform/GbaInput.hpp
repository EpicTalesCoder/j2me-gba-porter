#pragma once

#include "gba_engine/GbaQuickWheel.hpp"
#include "gba_engine/GbaTypes.hpp"
#include <cstdint>

namespace gba_platform {

enum class GbaButton : uint8_t {
    UP = 0,
    DOWN,
    LEFT,
    RIGHT,
    A,
    B,
    L,
    R,
    START,
    SELECT,
    COUNT
};

struct RawGbaButtons {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool a = false;
    bool b = false;
    bool l = false;
    bool r = false;
    bool start = false;
    bool select = false;
};

struct GbaKeyConfig {
    int32_t aKey = gba_engine::J2ME_KEY_FIRE;      // -5
    int32_t bKey = gba_engine::J2ME_KEY_RSK;       // -7
    int32_t selectKey = gba_engine::J2ME_KEY_LSK;  // -6
    int32_t startKey = gba_engine::J2ME_KEY_RSK;   // -7 (or configurable e.g. '0')
    uint8_t repeatDelayFrames = 14;                // ~233ms at 60fps
    uint8_t repeatRateFrames = 5;                  // ~83ms at 60fps
};

struct GbaKeyEvent {
    int32_t j2meKeyCode = gba_engine::J2ME_KEY_NONE;
    bool pressed = false;
};

class GbaInput {
public:
    static constexpr size_t kEventQueueCapacity = 32;

    static void init(const GbaKeyConfig& cfg = GbaKeyConfig{});
    static void resetAllState();
    static void setConfig(const GbaKeyConfig& cfg);
    static const GbaKeyConfig& config();

    /// Polls Butano hardware keypad on GBA_TARGET; on host, polls last injected RawGbaButtons.
    static void poll();
    /// Updates input & Quick-Wheel state machine deterministically from raw GBA button state.
    static void update(const RawGbaButtons& raw);

    // Physical GBA button state
    static bool isButtonHeld(GbaButton btn);
    static bool justPressedButton(GbaButton btn);
    static bool justReleasedButton(GbaButton btn);
    static bool isButtonRepeated(GbaButton btn);

    // Virtual J2ME keycode state (-1..-7, '0'..'9', '*', '#')
    static bool isJ2meKeyHeld(int32_t keyCode);
    static bool justPressedJ2meKey(int32_t keyCode);
    static bool justReleasedJ2meKey(int32_t keyCode);
    static int32_t j2meKeyMask();

    static bool popKeyEvent(GbaKeyEvent& out);
    static void clearEventQueue();
    static size_t queuedEventCount();

    static gba_engine::GbaQuickWheel& quickWheel();
    static bool isQuickWheelOpen();
    static const gba_engine::WheelOutput& lastWheelOutput();

    static const char* j2meKeyLabel(int32_t keyCode);
};

} // namespace gba_platform
