#pragma once

#include "gba_engine/GbaTypes.hpp"
#include <array>
#include <cstdint>

namespace gba_engine {

enum class WheelTrigger : uint8_t {
    None = 0,
    LeftShoulder = 1,   // L held -> Skill / Radial-8 Quick-Wheel (default '1'..'8')
    RightShoulder = 2   // R held -> Full 12-key J2ME Keypad Grid ('1'..'9','*','0','#')
};

enum class WheelLayoutMode : uint8_t {
    Radial8 = 0,
    Keypad3x4 = 1
};

struct WheelSlot {
    int32_t j2meKeyCode = J2ME_KEY_NONE;
    std::array<char, 12> label{};
    bool enabled = true;
};

struct WheelInputFrame {
    bool lHeld = false;
    bool rHeld = false;
    bool upHeld = false;
    bool downHeld = false;
    bool leftHeld = false;
    bool rightHeld = false;
    bool upStep = false;    // press-edge or auto-repeat tick
    bool downStep = false;
    bool leftStep = false;
    bool rightStep = false;
    bool aJustPressed = false;
    bool bJustPressed = false;
};

struct WheelOutput {
    bool isOpen = false;
    bool justOpened = false;
    bool justClosed = false;
    bool confirmed = false;
    int32_t confirmedKeyCode = J2ME_KEY_NONE;
    int activeSlot = -1;
};

class GbaQuickWheel {
public:
    static constexpr int kRadialSlots = 8;
    static constexpr int kKeypadSlots = 12;

    void init();
    void reset();

    void setLeftMode(WheelLayoutMode mode);
    void setRightMode(WheelLayoutMode mode);
    void setConfirmOnRelease(bool enabled);

    void setRadialSlot(int index, int32_t j2meKeyCode, const char* label, bool enabled = true);
    void setKeypadSlot(int index, int32_t j2meKeyCode, const char* label, bool enabled = true);

    WheelOutput update(const WheelInputFrame& in);

    bool isOpen() const { return activeTrigger_ != WheelTrigger::None; }
    WheelTrigger activeTrigger() const { return activeTrigger_; }
    WheelLayoutMode activeLayout() const;
    int activeSlot() const { return activeSlot_; }
    bool isCancelled() const { return cancelled_; }

    const WheelSlot& getActiveSlotInfo(int index) const;
    int activeSlotCount() const;

    /// Computes screen position (center) on 240x160 GBA display for drawing HUD wheel/grid items.
    void getSlotScreenPos(int index, int& outX, int& outY) const;

private:
    std::array<WheelSlot, kRadialSlots> radialSlots_{};
    std::array<WheelSlot, kKeypadSlots> keypadSlots_{};
    WheelLayoutMode leftMode_ = WheelLayoutMode::Radial8;
    WheelLayoutMode rightMode_ = WheelLayoutMode::Keypad3x4;
    WheelTrigger activeTrigger_ = WheelTrigger::None;
    int activeSlot_ = 4; // Center ('5') for 3x4 keypad, -1 when un-aimed in Radial8
    bool hasSelected_ = false;
    bool confirmedThisOpen_ = false;
    bool cancelled_ = false;
    bool confirmOnRelease_ = true;

    static void copyLabel(std::array<char, 12>& dst, const char* src);
    int resolveRadialDirection(bool up, bool down, bool left, bool right) const;
};

} // namespace gba_engine
