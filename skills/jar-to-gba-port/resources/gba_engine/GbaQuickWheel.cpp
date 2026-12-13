#include "gba_engine/GbaQuickWheel.hpp"

namespace gba_engine {

namespace {

constexpr int32_t kDefaultRadialKeys[GbaQuickWheel::kRadialSlots] = {
    J2ME_KEY_1, J2ME_KEY_2, J2ME_KEY_3, J2ME_KEY_4,
    J2ME_KEY_5, J2ME_KEY_6, J2ME_KEY_7, J2ME_KEY_8
};

constexpr const char* kDefaultRadialLabels[GbaQuickWheel::kRadialSlots] = {
    "1", "2", "3", "4", "5", "6", "7", "8"
};

constexpr int32_t kDefaultKeypadKeys[GbaQuickWheel::kKeypadSlots] = {
    J2ME_KEY_1, J2ME_KEY_2, J2ME_KEY_3,
    J2ME_KEY_4, J2ME_KEY_5, J2ME_KEY_6,
    J2ME_KEY_7, J2ME_KEY_8, J2ME_KEY_9,
    J2ME_KEY_STAR, J2ME_KEY_0, J2ME_KEY_POUND
};

constexpr const char* kDefaultKeypadLabels[GbaQuickWheel::kKeypadSlots] = {
    "1", "2", "3",
    "4", "5", "6",
    "7", "8", "9",
    "*", "0", "#"
};

const WheelSlot kEmptySlot{};

} // namespace

void GbaQuickWheel::copyLabel(std::array<char, 12>& dst, const char* src) {
    dst.fill('\0');
    if (!src) {
        return;
    }
    size_t i = 0;
    while (i + 1 < dst.size() && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
}

void GbaQuickWheel::init() {
    leftMode_ = WheelLayoutMode::Radial8;
    rightMode_ = WheelLayoutMode::Keypad3x4;
    confirmOnRelease_ = true;

    for (int i = 0; i < kRadialSlots; ++i) {
        radialSlots_[i].j2meKeyCode = kDefaultRadialKeys[i];
        copyLabel(radialSlots_[i].label, kDefaultRadialLabels[i]);
        radialSlots_[i].enabled = true;
    }
    for (int i = 0; i < kKeypadSlots; ++i) {
        keypadSlots_[i].j2meKeyCode = kDefaultKeypadKeys[i];
        copyLabel(keypadSlots_[i].label, kDefaultKeypadLabels[i]);
        keypadSlots_[i].enabled = true;
    }
    reset();
}

void GbaQuickWheel::reset() {
    activeTrigger_ = WheelTrigger::None;
    activeSlot_ = -1;
    hasSelected_ = false;
    confirmedThisOpen_ = false;
    cancelled_ = false;
    waitShouldersReleased_ = false;
    prevDirMask_ = 0;
    dirStableFrames_ = 0;
}

void GbaQuickWheel::setLeftMode(WheelLayoutMode mode) {
    leftMode_ = mode;
}

void GbaQuickWheel::setRightMode(WheelLayoutMode mode) {
    rightMode_ = mode;
}

void GbaQuickWheel::setConfirmOnRelease(bool enabled) {
    confirmOnRelease_ = enabled;
}

void GbaQuickWheel::setRadialSlot(int index, int32_t j2meKeyCode, const char* label, bool enabled) {
    if (index < 0 || index >= kRadialSlots) {
        return;
    }
    radialSlots_[index].j2meKeyCode = j2meKeyCode;
    copyLabel(radialSlots_[index].label, label);
    radialSlots_[index].enabled = enabled;
}

void GbaQuickWheel::setKeypadSlot(int index, int32_t j2meKeyCode, const char* label, bool enabled) {
    if (index < 0 || index >= kKeypadSlots) {
        return;
    }
    keypadSlots_[index].j2meKeyCode = j2meKeyCode;
    copyLabel(keypadSlots_[index].label, label);
    keypadSlots_[index].enabled = enabled;
}

WheelLayoutMode GbaQuickWheel::activeLayout() const {
    if (activeTrigger_ == WheelTrigger::LeftShoulder) {
        return leftMode_;
    }
    if (activeTrigger_ == WheelTrigger::RightShoulder) {
        return rightMode_;
    }
    return leftMode_;
}

int GbaQuickWheel::resolveRadialDirection(bool up, bool down, bool left, bool right) const {
    const int dx = (right ? 1 : 0) - (left ? 1 : 0);
    const int dy = (down ? 1 : 0) - (up ? 1 : 0);
    if (dx == 0 && dy == 0) {
        return -1;
    }
    // Clockwise from Up = 0: 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW
    if (dx == 0 && dy < 0) return 0;
    if (dx > 0 && dy < 0) return 1;
    if (dx > 0 && dy == 0) return 2;
    if (dx > 0 && dy > 0) return 3;
    if (dx == 0 && dy > 0) return 4;
    if (dx < 0 && dy > 0) return 5;
    if (dx < 0 && dy == 0) return 6;
    return 7; // dx < 0 && dy < 0
}

WheelOutput GbaQuickWheel::update(const WheelInputFrame& in) {
    WheelOutput out{};
    const bool anyShoulder = in.lHeld || in.rHeld;

    if (activeTrigger_ != WheelTrigger::None) {
        // The shoulder that opened the wheel owns it; releasing it closes (and confirms) the wheel.
        const bool ownerHeld = (activeTrigger_ == WheelTrigger::LeftShoulder) ? in.lHeld : in.rHeld;
        if (!ownerHeld) {
            if (confirmOnRelease_ && !cancelled_ && !confirmedThisOpen_ && hasSelected_) {
                const WheelSlot& slot = getActiveSlotInfo(activeSlot_);
                if (slot.enabled && slot.j2meKeyCode != J2ME_KEY_NONE) {
                    out.confirmed = true;
                    out.confirmedKeyCode = slot.j2meKeyCode;
                }
            }
            out.justClosed = true;
            out.activeSlot = activeSlot_;
            reset();
            // Other shoulder still down: do not open its layout until both shoulders are released.
            waitShouldersReleased_ = anyShoulder;
            return out;
        }
    } else {
        if (waitShouldersReleased_) {
            if (!anyShoulder) {
                waitShouldersReleased_ = false;
            }
            return out;
        }
        WheelTrigger desired = WheelTrigger::None;
        if (in.lHeld && in.rHeld) {
            desired = WheelTrigger::RightShoulder; // simultaneous press -> full keypad
        } else if (in.lHeld) {
            desired = WheelTrigger::LeftShoulder;
        } else if (in.rHeld) {
            desired = WheelTrigger::RightShoulder;
        }
        if (desired == WheelTrigger::None) {
            return out;
        }
        activeTrigger_ = desired;
        hasSelected_ = false;
        confirmedThisOpen_ = false;
        cancelled_ = false;
        prevDirMask_ = 0; // directions already held count as a fresh press on the opening frame
        dirStableFrames_ = 0;
        activeSlot_ = (activeLayout() == WheelLayoutMode::Keypad3x4) ? 4 : -1;
        out.justOpened = true;
    }

    out.isOpen = true;

    // Direction press/release tracking (shared by cancel handling and Radial8 selection).
    const uint8_t dirMask = static_cast<uint8_t>((in.upHeld ? 1u : 0u) | (in.downHeld ? 2u : 0u) |
                                                 (in.leftHeld ? 4u : 0u) | (in.rightHeld ? 8u : 0u));
    const bool newDirPress = (dirMask & static_cast<uint8_t>(~prevDirMask_)) != 0;
    if (dirMask == prevDirMask_) {
        if (dirStableFrames_ < 255u) {
            ++dirStableFrames_;
        }
    } else {
        dirStableFrames_ = 0;
    }
    prevDirMask_ = dirMask;

    if (in.bJustPressed) {
        cancelled_ = true;
        hasSelected_ = false;
        out.activeSlot = activeSlot_;
        return out;
    }

    const WheelLayoutMode layout = activeLayout();
    if (layout == WheelLayoutMode::Radial8) {
        const int dir = resolveRadialDirection(in.upHeld, in.downHeld, in.leftHeld, in.rightHeld);
        if (dir >= 0) {
            if (newDirPress) {
                activeSlot_ = dir;
                hasSelected_ = true;
                cancelled_ = false;
            } else if (!cancelled_ && dir != activeSlot_ && dirStableFrames_ >= kDiagonalReleaseGraceFrames) {
                // Partial release held long enough (e.g. NE -> E on purpose): follow it.
                activeSlot_ = dir;
                hasSelected_ = true;
            }
        }
    } else {
        // 3x4 J2ME phone keypad navigation
        if (activeSlot_ < 0 || activeSlot_ >= kKeypadSlots) {
            activeSlot_ = 4; // '5'
        }
        int col = activeSlot_ % 3;
        int row = activeSlot_ / 3;
        bool moved = false;
        if (in.leftStep) {
            col = (col + 2) % 3;
            moved = true;
        } else if (in.rightStep) {
            col = (col + 1) % 3;
            moved = true;
        }
        if (in.upStep) {
            row = (row + 3) % 4;
            moved = true;
        } else if (in.downStep) {
            row = (row + 1) % 4;
            moved = true;
        }
        if (moved) {
            activeSlot_ = row * 3 + col;
            hasSelected_ = true;
            cancelled_ = false;
        }
    }

    if (in.aJustPressed && activeSlot_ >= 0) {
        const WheelSlot& slot = getActiveSlotInfo(activeSlot_);
        if (slot.enabled && slot.j2meKeyCode != J2ME_KEY_NONE) {
            out.confirmed = true;
            out.confirmedKeyCode = slot.j2meKeyCode;
            confirmedThisOpen_ = true;
            cancelled_ = false;
        }
    }

    out.activeSlot = activeSlot_;
    return out;
}

const WheelSlot& GbaQuickWheel::getActiveSlotInfo(int index) const {
    if (activeLayout() == WheelLayoutMode::Radial8) {
        if (index >= 0 && index < kRadialSlots) {
            return radialSlots_[index];
        }
        return kEmptySlot;
    }
    if (index >= 0 && index < kKeypadSlots) {
        return keypadSlots_[index];
    }
    return kEmptySlot;
}

int GbaQuickWheel::activeSlotCount() const {
    return (activeLayout() == WheelLayoutMode::Radial8) ? kRadialSlots : kKeypadSlots;
}

void GbaQuickWheel::getSlotScreenPos(int index, int& outX, int& outY) const {
    if (activeLayout() == WheelLayoutMode::Radial8) {
        // 8-direction ring centered at (120, 80) with radius ~44px
        static constexpr int kDx[8] = {  0,  31, 44,  31,  0, -31, -44, -31 };
        static constexpr int kDy[8] = {-44, -31,  0,  31, 44,  31,   0, -31 };
        if (index >= 0 && index < kRadialSlots) {
            outX = 120 + kDx[index];
            outY = 80 + kDy[index];
        } else {
            outX = 120;
            outY = 80;
        }
        return;
    }

    // 3x4 keypad grid centered in lower-right / center-screen (240x160)
    if (index >= 0 && index < kKeypadSlots) {
        const int col = index % 3;
        const int row = index / 3;
        outX = 88 + col * 32;
        outY = 36 + row * 26;
    } else {
        outX = 120;
        outY = 80;
    }
}

} // namespace gba_engine
