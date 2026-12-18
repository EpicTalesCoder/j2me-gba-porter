#include "gba_platform/GbaInput.hpp"

#include <array>

#if defined(GBA_TARGET)
#include "bn_keypad.h"
#endif

namespace gba_platform {

namespace {

constexpr size_t kBtnCount = static_cast<size_t>(GbaButton::COUNT);
constexpr size_t kJ2meSlotCount = 19; // 7 nav/soft (-1..-7) + 12 phone keys ('0'..'9','*','#')

constexpr int32_t kJ2meSlotCodes[kJ2meSlotCount] = {
    gba_engine::J2ME_KEY_UP,
    gba_engine::J2ME_KEY_DOWN,
    gba_engine::J2ME_KEY_LEFT,
    gba_engine::J2ME_KEY_RIGHT,
    gba_engine::J2ME_KEY_FIRE,
    gba_engine::J2ME_KEY_LSK,
    gba_engine::J2ME_KEY_RSK,
    gba_engine::J2ME_KEY_0,
    gba_engine::J2ME_KEY_1,
    gba_engine::J2ME_KEY_2,
    gba_engine::J2ME_KEY_3,
    gba_engine::J2ME_KEY_4,
    gba_engine::J2ME_KEY_5,
    gba_engine::J2ME_KEY_6,
    gba_engine::J2ME_KEY_7,
    gba_engine::J2ME_KEY_8,
    gba_engine::J2ME_KEY_9,
    gba_engine::J2ME_KEY_STAR,
    gba_engine::J2ME_KEY_POUND
};

constexpr int32_t kJ2meSlotMasks[kJ2meSlotCount] = {
    gba_engine::KEY_UP,
    gba_engine::KEY_DOWN,
    gba_engine::KEY_LEFT,
    gba_engine::KEY_RIGHT,
    gba_engine::KEY_FIRE,
    gba_engine::KEY_LSK,
    gba_engine::KEY_RSK,
    gba_engine::KEY_0,
    gba_engine::KEY_1,
    gba_engine::KEY_2,
    gba_engine::KEY_3,
    gba_engine::KEY_4,
    gba_engine::KEY_5,
    gba_engine::KEY_6,
    gba_engine::KEY_7,
    gba_engine::KEY_8,
    gba_engine::KEY_9,
    gba_engine::KEY_STAR,
    gba_engine::KEY_POUND
};

GbaKeyConfig g_cfg{};
gba_engine::GbaQuickWheel g_wheel{};
gba_engine::WheelOutput g_lastWheelOut{};
gba_engine::StaticQueue<GbaKeyEvent, GbaInput::kEventQueueCapacity> g_events{};

std::array<bool, kBtnCount> g_prevBtn{};
std::array<bool, kBtnCount> g_currBtn{};
std::array<bool, kBtnCount> g_repBtn{};
std::array<uint8_t, kBtnCount> g_repTimer{};
std::array<bool, kBtnCount> g_suppressUntilRelease{};

std::array<bool, kJ2meSlotCount> g_prevJ2me{};
std::array<bool, kJ2meSlotCount> g_currJ2me{};
RawGbaButtons g_lastRaw{};

int j2meCodeToSlot(int32_t keyCode) {
    for (size_t i = 0; i < kJ2meSlotCount; ++i) {
        if (kJ2meSlotCodes[i] == keyCode) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void pushKeyEvent(int32_t code, bool pressed) {
    if (code == gba_engine::J2ME_KEY_NONE) {
        return;
    }
    g_events.push(GbaKeyEvent{code, pressed});
}

void setCurrButtonArray(const RawGbaButtons& raw) {
    g_currBtn[static_cast<size_t>(GbaButton::UP)] = raw.up;
    g_currBtn[static_cast<size_t>(GbaButton::DOWN)] = raw.down;
    g_currBtn[static_cast<size_t>(GbaButton::LEFT)] = raw.left;
    g_currBtn[static_cast<size_t>(GbaButton::RIGHT)] = raw.right;
    g_currBtn[static_cast<size_t>(GbaButton::A)] = raw.a;
    g_currBtn[static_cast<size_t>(GbaButton::B)] = raw.b;
    g_currBtn[static_cast<size_t>(GbaButton::L)] = raw.l;
    g_currBtn[static_cast<size_t>(GbaButton::R)] = raw.r;
    g_currBtn[static_cast<size_t>(GbaButton::START)] = raw.start;
    g_currBtn[static_cast<size_t>(GbaButton::SELECT)] = raw.select;
}

void mapGameplayButton(GbaButton btn, int32_t j2meCode) {
    const size_t bi = static_cast<size_t>(btn);
    if (!g_currBtn[bi] || g_suppressUntilRelease[bi]) {
        return;
    }
    const int slot = j2meCodeToSlot(j2meCode);
    if (slot >= 0) {
        g_currJ2me[static_cast<size_t>(slot)] = true;
    }
}

} // namespace

void GbaInput::init(const GbaKeyConfig& cfg) {
    g_cfg = cfg;
    g_lastRaw = RawGbaButtons{};
    g_currBtn.fill(false);
    g_wheel.init();
    resetAllState();
}

void GbaInput::resetAllState() {
    // Keep physically held buttons suppressed until released so state transitions never leak edges.
    for (size_t i = 0; i < kBtnCount; ++i) {
        const bool held = g_currBtn[i];
        g_prevBtn[i] = held;
        g_suppressUntilRelease[i] = held;
        g_repTimer[i] = held ? g_cfg.repeatDelayFrames : 0;
    }
    g_repBtn.fill(false);
    g_prevJ2me.fill(false);
    g_currJ2me.fill(false);
    g_lastWheelOut = gba_engine::WheelOutput{};
    g_wheel.reset();
    g_events.clear();
}

void GbaInput::setConfig(const GbaKeyConfig& cfg) {
    g_cfg = cfg;
}

const GbaKeyConfig& GbaInput::config() {
    return g_cfg;
}

void GbaInput::poll() {
#if defined(GBA_TARGET)
    RawGbaButtons raw{};
    raw.up = bn::keypad::up_held();
    raw.down = bn::keypad::down_held();
    raw.left = bn::keypad::left_held();
    raw.right = bn::keypad::right_held();
    raw.a = bn::keypad::a_held();
    raw.b = bn::keypad::b_held();
    raw.l = bn::keypad::l_held();
    raw.r = bn::keypad::r_held();
    raw.start = bn::keypad::start_held();
    raw.select = bn::keypad::select_held();
    update(raw);
#else
    update(g_lastRaw);
#endif
}

void GbaInput::update(const RawGbaButtons& raw) {
    g_lastRaw = raw;
    g_prevBtn = g_currBtn;
    g_prevJ2me = g_currJ2me;
    g_currJ2me.fill(false);

    setCurrButtonArray(raw);

    // Update physical auto-repeat & clear release suppression once button is released
    for (size_t i = 0; i < kBtnCount; ++i) {
        g_repBtn[i] = false;
        if (!g_currBtn[i]) {
            g_repTimer[i] = 0;
            g_suppressUntilRelease[i] = false;
        } else if (g_suppressUntilRelease[i]) {
            g_repTimer[i] = g_cfg.repeatDelayFrames;
        } else if (!g_prevBtn[i]) {
            g_repBtn[i] = true;
            g_repTimer[i] = g_cfg.repeatDelayFrames;
        } else {
            if (g_repTimer[i] > 0) {
                --g_repTimer[i];
            }
            if (g_repTimer[i] == 0) {
                g_repBtn[i] = true;
                g_repTimer[i] = g_cfg.repeatRateFrames > 0 ? g_cfg.repeatRateFrames : 1;
            }
        }
    }

    // Drive L/R Quick-Wheel state machine
    gba_engine::WheelInputFrame wIn{};
    wIn.lHeld = raw.l && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::L)];
    wIn.rHeld = raw.r && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::R)];
    wIn.upHeld = raw.up && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::UP)];
    wIn.downHeld = raw.down && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::DOWN)];
    wIn.leftHeld = raw.left && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::LEFT)];
    wIn.rightHeld = raw.right && !g_suppressUntilRelease[static_cast<size_t>(GbaButton::RIGHT)];
    wIn.upStep = g_repBtn[static_cast<size_t>(GbaButton::UP)];
    wIn.downStep = g_repBtn[static_cast<size_t>(GbaButton::DOWN)];
    wIn.leftStep = g_repBtn[static_cast<size_t>(GbaButton::LEFT)];
    wIn.rightStep = g_repBtn[static_cast<size_t>(GbaButton::RIGHT)];
    wIn.aJustPressed = justPressedButton(GbaButton::A);
    wIn.bJustPressed = justPressedButton(GbaButton::B);

    const gba_engine::WheelOutput wOut = g_wheel.update(wIn);
    g_lastWheelOut = wOut;

    if (wOut.justClosed) {
        // Prevent any D-pad / A / B still held from Quick-Wheel interaction from bleeding into gameplay
        for (size_t i = 0; i <= static_cast<size_t>(GbaButton::B); ++i) {
            if (g_currBtn[i]) {
                g_suppressUntilRelease[i] = true;
            }
        }
    }

    // Emit any Quick-Wheel confirmed keycode (either via A while open, or shoulder release) for 1 clean frame.
    if (wOut.confirmed) {
        const int slot = j2meCodeToSlot(wOut.confirmedKeyCode);
        if (slot >= 0) {
            g_currJ2me[static_cast<size_t>(slot)] = true;
        }
    }

    if (!wOut.isOpen) {
        // Map standard GBA buttons -> J2ME gameplay keycodes (cleared while Quick-Wheel owns D-pad + A/B)
        mapGameplayButton(GbaButton::UP, gba_engine::J2ME_KEY_UP);
        mapGameplayButton(GbaButton::DOWN, gba_engine::J2ME_KEY_DOWN);
        mapGameplayButton(GbaButton::LEFT, gba_engine::J2ME_KEY_LEFT);
        mapGameplayButton(GbaButton::RIGHT, gba_engine::J2ME_KEY_RIGHT);
        mapGameplayButton(GbaButton::A, g_cfg.aKey);
        mapGameplayButton(GbaButton::B, g_cfg.bKey);
        mapGameplayButton(GbaButton::SELECT, g_cfg.selectKey);
        mapGameplayButton(GbaButton::START, g_cfg.startKey);
    }

    // Emit clean press/release transition events into fixed queue (releases first, then presses)
    for (size_t i = 0; i < kJ2meSlotCount; ++i) {
        if (g_prevJ2me[i] && !g_currJ2me[i]) {
            pushKeyEvent(kJ2meSlotCodes[i], false);
        }
    }
    for (size_t i = 0; i < kJ2meSlotCount; ++i) {
        if (!g_prevJ2me[i] && g_currJ2me[i]) {
            pushKeyEvent(kJ2meSlotCodes[i], true);
        }
    }
}

bool GbaInput::isButtonHeld(GbaButton btn) {
    const size_t i = static_cast<size_t>(btn);
    return i < kBtnCount ? g_currBtn[i] : false;
}

bool GbaInput::justPressedButton(GbaButton btn) {
    const size_t i = static_cast<size_t>(btn);
    return i < kBtnCount ? (g_currBtn[i] && !g_prevBtn[i]) : false;
}

bool GbaInput::justReleasedButton(GbaButton btn) {
    const size_t i = static_cast<size_t>(btn);
    return i < kBtnCount ? (!g_currBtn[i] && g_prevBtn[i]) : false;
}

bool GbaInput::isButtonRepeated(GbaButton btn) {
    const size_t i = static_cast<size_t>(btn);
    return i < kBtnCount ? g_repBtn[i] : false;
}

bool GbaInput::isJ2meKeyHeld(int32_t keyCode) {
    const int slot = j2meCodeToSlot(keyCode);
    return slot >= 0 ? g_currJ2me[static_cast<size_t>(slot)] : false;
}

bool GbaInput::justPressedJ2meKey(int32_t keyCode) {
    const int slot = j2meCodeToSlot(keyCode);
    return slot >= 0 ? (g_currJ2me[static_cast<size_t>(slot)] && !g_prevJ2me[static_cast<size_t>(slot)]) : false;
}

bool GbaInput::justReleasedJ2meKey(int32_t keyCode) {
    const int slot = j2meCodeToSlot(keyCode);
    return slot >= 0 ? (!g_currJ2me[static_cast<size_t>(slot)] && g_prevJ2me[static_cast<size_t>(slot)]) : false;
}

int32_t GbaInput::j2meKeyMask() {
    int32_t mask = 0;
    for (size_t i = 0; i < kJ2meSlotCount; ++i) {
        if (g_currJ2me[i]) {
            mask |= kJ2meSlotMasks[i];
        }
    }
    return mask;
}

bool GbaInput::popKeyEvent(GbaKeyEvent& out) {
    return g_events.pop(out);
}

void GbaInput::clearEventQueue() {
    g_events.clear();
}

size_t GbaInput::queuedEventCount() {
    return g_events.size();
}

gba_engine::GbaQuickWheel& GbaInput::quickWheel() {
    return g_wheel;
}

bool GbaInput::isQuickWheelOpen() {
    return g_wheel.isOpen();
}

const gba_engine::WheelOutput& GbaInput::lastWheelOutput() {
    return g_lastWheelOut;
}

const char* GbaInput::j2meKeyLabel(int32_t keyCode) {
    switch (keyCode) {
        case gba_engine::J2ME_KEY_UP:    return "UP";
        case gba_engine::J2ME_KEY_DOWN:  return "DOWN";
        case gba_engine::J2ME_KEY_LEFT:  return "LEFT";
        case gba_engine::J2ME_KEY_RIGHT: return "RIGHT";
        case gba_engine::J2ME_KEY_FIRE:  return "FIRE";
        case gba_engine::J2ME_KEY_LSK:   return "LSK";
        case gba_engine::J2ME_KEY_RSK:   return "RSK";
        case gba_engine::J2ME_KEY_0:     return "0";
        case gba_engine::J2ME_KEY_1:     return "1";
        case gba_engine::J2ME_KEY_2:     return "2";
        case gba_engine::J2ME_KEY_3:     return "3";
        case gba_engine::J2ME_KEY_4:     return "4";
        case gba_engine::J2ME_KEY_5:     return "5";
        case gba_engine::J2ME_KEY_6:     return "6";
        case gba_engine::J2ME_KEY_7:     return "7";
        case gba_engine::J2ME_KEY_8:     return "8";
        case gba_engine::J2ME_KEY_9:     return "9";
        case gba_engine::J2ME_KEY_STAR:  return "*";
        case gba_engine::J2ME_KEY_POUND: return "#";
        default:                         return "?";
    }
}

} // namespace gba_platform
