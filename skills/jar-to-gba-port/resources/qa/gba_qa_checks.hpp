#pragma once

#include "gba_engine/GbaBitmapFont.hpp"
#include "gba_engine/GbaGraphics.hpp"
#include "gba_engine/GbaQuickWheel.hpp"
#include "gba_engine/GbaTypes.hpp"
#include "gba_platform/GbaAudio.hpp"
#include "gba_platform/GbaDisplay.hpp"
#include "gba_platform/GbaInput.hpp"
#include "gba_platform/GbaPlatform.hpp"
#include "gba_platform/GbaSave.hpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace gba_qa {

struct QaRunner {
    int passed = 0;
    int failed = 0;

    void check(bool cond, const char* desc, const char* file, int line) {
        if (cond) {
            ++passed;
        } else {
            ++failed;
            std::fprintf(stderr, "[QA FAIL] %s:%d: %s\n", file, line, desc);
        }
    }
};

#define GBA_QA_CHECK(runner, cond) \
    (runner).check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

inline bool checkMemoryBudget(uint32_t iwramBytes, uint32_t ewramBytes, uint32_t romBytes) {
    return iwramBytes <= gba_limits::kIwramBytes &&
           ewramBytes <= gba_limits::kEwramBytes &&
           romBytes <= gba_limits::kRomBytes;
}

inline bool checkPpuBudget(int oamSprites, uint32_t objVramBytes, uint32_t bgVramBytes) {
    return oamSprites <= gba_limits::kMaxOamSprites &&
           objVramBytes <= gba_limits::kObjVramBytes &&
           bgVramBytes <= gba_limits::kBgVramBytes;
}

inline void verifyFloorDivAndFixedMath(QaRunner& qa) {
    using gba_engine::FixedQ12;
    using gba_engine::floorDiv16;
    using gba_engine::floorDivPow2;
    using gba_engine::lerpCoordRound;

    // Exact Java `>> 4` semantics for positive and negative numbers
    GBA_QA_CHECK(qa, floorDiv16(0) == 0);
    GBA_QA_CHECK(qa, floorDiv16(15) == 0);
    GBA_QA_CHECK(qa, floorDiv16(16) == 1);
    GBA_QA_CHECK(qa, floorDiv16(-1) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-4) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-16) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-17) == -2);
    GBA_QA_CHECK(qa, floorDivPow2(-9, 3) == -2);
    GBA_QA_CHECK(qa, floorDivPow2(24, 3) == 3);

    // FixedQ12 arithmetic without FPU
    const FixedQ12 a = FixedQ12::fromRatio(3, 2); // 1.5
    const FixedQ12 b = FixedQ12::fromInt(4);
    GBA_QA_CHECK(qa, (a * b).roundInt() == 6);
    GBA_QA_CHECK(qa, (b / a).roundInt() == 3); // 2.666 -> rounds to 3
    GBA_QA_CHECK(qa, (FixedQ12::fromRatio(-5, 2)).floorInt() == -3);
    GBA_QA_CHECK(qa, lerpCoordRound(100, 120, FixedQ12::fromRatio(1, 2)) == 110);
    GBA_QA_CHECK(qa, lerpCoordRound(0, 200, FixedQ12::fromRatio(1, 2), true, 96) == 200); // snaps beyond threshold
}

inline void verifyByteReaderWriter(QaRunner& qa) {
    using gba_engine::ByteReader;
    using gba_engine::ByteWriterView;
    using gba_engine::FixedU16String;

    std::array<uint8_t, 128> buf{};
    ByteWriterView w(buf.data(), buf.size());
    w.writeByte(-42);
    w.writeUByte(200);
    w.writeBoolean(true);
    w.writeShort(-1234);
    w.writeInt(0x12345678);
    w.writeLong(-9876543210123LL);

    // Write Vietnamese UTF-16 string as Java Modified UTF-8
    const char16_t vnText[] = u"Ti\u1EBFng Vi\u1EC7t"; // "Tiếng Việt"
    w.writeUTF(vnText, 10);

    // Write 2x3 flat short table (matches J2ME a.e.a layout)
    w.writeShort(2);
    w.writeShort(3);
    for (int16_t v = 10; v <= 60; v += 10) {
        w.writeShort(v);
    }

    GBA_QA_CHECK(qa, !w.overflow());
    GBA_QA_CHECK(qa, w.size() > 0);

    ByteReader r(buf.data(), w.size());
    GBA_QA_CHECK(qa, r.readByte() == -42);
    GBA_QA_CHECK(qa, r.readUByte() == 200);
    GBA_QA_CHECK(qa, r.readBoolean() == true);
    GBA_QA_CHECK(qa, r.readShort() == -1234);
    GBA_QA_CHECK(qa, r.readInt() == 0x12345678);
    GBA_QA_CHECK(qa, r.readLong() == -9876543210123LL);

    const FixedU16String<32> decoded = r.readUTF<32>();
    GBA_QA_CHECK(qa, decoded.size() == 10);
    GBA_QA_CHECK(qa, decoded[0] == u'T');
    GBA_QA_CHECK(qa, decoded[2] == u'\u1EBF'); // ế
    GBA_QA_CHECK(qa, decoded[8] == u'\u1EC7'); // ệ

    int16_t table[6]{};
    int16_t rows = 0;
    int16_t cols = 0;
    const size_t readCount = r.readFlatShortTable(table, 6, rows, cols);
    GBA_QA_CHECK(qa, rows == 2 && cols == 3 && readCount == 6);
    GBA_QA_CHECK(qa, table[0] == 10 && table[5] == 60);
    GBA_QA_CHECK(qa, r.eof());
}

inline void verifyStaticPoolAndQueue(QaRunner& qa) {
    struct Actor {
        int id = 0;
        int hp = 0;
    };

    gba_engine::StaticPool<Actor, 4> pool;
    GBA_QA_CHECK(qa, pool.empty());
    GBA_QA_CHECK(qa, pool.capacity() == 4);

    Actor* a0 = pool.alloc();
    Actor* a1 = pool.alloc();
    Actor* a2 = pool.alloc();
    Actor* a3 = pool.alloc();
    Actor* a4 = pool.alloc();
    GBA_QA_CHECK(qa, a0 != nullptr && a1 != nullptr && a2 != nullptr && a3 != nullptr);
    GBA_QA_CHECK(qa, a4 == nullptr);
    GBA_QA_CHECK(qa, pool.full());
    GBA_QA_CHECK(qa, pool.activeCount() == 4);
    GBA_QA_CHECK(qa, pool.peakCount() == 4);

    a1->id = 42;
    a1->hp = 99;
    GBA_QA_CHECK(qa, pool.free(a1));
    GBA_QA_CHECK(qa, !pool.free(a1)); // double-free rejected cleanly
    GBA_QA_CHECK(qa, pool.activeCount() == 3);

    Actor* reused = pool.alloc();
    GBA_QA_CHECK(qa, reused == a1);
    GBA_QA_CHECK(qa, reused->id == 0 && reused->hp == 0); // zero-initialized on reuse

    int visitedSum = 0;
    reused->id = 7;
    pool.forEachActive([&](size_t, const Actor& act) { visitedSum += act.id; });
    GBA_QA_CHECK(qa, visitedSum == 7);

    gba_engine::StaticQueue<int, 3> q;
    GBA_QA_CHECK(qa, q.push(10));
    GBA_QA_CHECK(qa, q.push(20));
    GBA_QA_CHECK(qa, q.push(30));
    GBA_QA_CHECK(qa, !q.push(40));
    int out = 0;
    GBA_QA_CHECK(qa, q.pop(out) && out == 10);
    GBA_QA_CHECK(qa, q.push(40));
    GBA_QA_CHECK(qa, q.pop(out) && out == 20);
    GBA_QA_CHECK(qa, q.pop(out) && out == 30);
    GBA_QA_CHECK(qa, q.pop(out) && out == 40);
    GBA_QA_CHECK(qa, q.empty());
}

inline void verifyDisplayModesAndCpuBudget(QaRunner& qa) {
    using namespace gba_platform;

    // 128x160 Crop -> centered horizontally on 240x160
    GbaDisplay::initPreset(J2meResolutionPreset::Res128x160, ViewportMode::Crop);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 56);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapX(0) == 56);

    // 176x208 PanCamera -> centered X (32px), vertical pan [0..48]
    GbaDisplay::initPreset(J2meResolutionPreset::Res176x208, ViewportMode::PanCamera);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 32);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().maxCamY() == 48);
    GbaDisplay::focusCameraOn(88, 200);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 48);

    // 240x320 PanCamera -> clamped [0..160] Y
    GbaDisplay::initPreset(J2meResolutionPreset::Res240x320, ViewportMode::PanCamera);
    GbaDisplay::focusCameraOn(120, 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camX == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 80);

    // 240x320 Fit -> half scale (120x160) centered at X=60
    GbaDisplay::setMode(ViewportMode::Fit);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 120);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 60);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapX(240) == 180);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapY(320) == 160);

    // CPU budget warning check (85% warn, 100% critical)
#if !defined(GBA_TARGET)
    GbaDisplay::resetCpuBudgetCounters();
    GbaPlatform::setSimulatedCpuUsageQ12((gba_engine::FixedQ12::kOne * 50) / 100);
    CpuBudgetStatus s1 = GbaDisplay::updateCpuBudget(85, 100);
    GBA_QA_CHECK(qa, s1.usagePercent == 50 && !s1.warn && !s1.critical);

    GbaPlatform::setSimulatedCpuUsageQ12((gba_engine::FixedQ12::kOne * 90) / 100);
    CpuBudgetStatus s2 = GbaDisplay::updateCpuBudget(85, 100);
    GBA_QA_CHECK(qa, s2.usagePercent == 90 && s2.warn && !s2.critical && s2.warnFrames == 1);

    GbaPlatform::setSimulatedCpuUsageQ12((gba_engine::FixedQ12::kOne * 106) / 100);
    CpuBudgetStatus s3 = GbaDisplay::updateCpuBudget(85, 100);
    GBA_QA_CHECK(qa, s3.usagePercent == 106 && s3.warn && s3.critical && s3.dropFrames == 1);
#endif
}

inline void verifyInputAndQuickWheel(QaRunner& qa) {
    using namespace gba_platform;
    using namespace gba_engine;

    GbaInput::init();
    GbaInput::quickWheel().setRadialSlot(1, J2ME_KEY_2, "Skill2", true);

    // 1. Standard gameplay D-pad + A/B/Select
    RawGbaButtons b{};
    b.right = true;
    b.a = true;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_FIRE));
    GBA_QA_CHECK(qa, (GbaInput::j2meKeyMask() & (KEY_RIGHT | KEY_FIRE)) == (KEY_RIGHT | KEY_FIRE));

    // 2. While moving RIGHT, hold L to open Radial8 Quick-Wheel -> RIGHT must release cleanly (no stuck state!)
    b.a = false;
    b.l = true;
    b.up = true; // NE diagonal (up + right) -> slot 1 ('2' / "Skill2")
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::justReleasedJ2meKey(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 1);

    // Confirm on L release -> emits J2ME_KEY_2 ('2') cleanly
    b.l = false;
    b.up = false;
    b.right = false;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_2));

    // Next idle frame clears the 1-frame Quick-Wheel pulse
    GbaInput::update(RawGbaButtons{});
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_2));
    GBA_QA_CHECK(qa, GbaInput::justReleasedJ2meKey(J2ME_KEY_2));

    // 3. Hold R to open 3x4 Keypad Grid (starts at '5' = index 4), move Down twice + Left once -> '*'
    GbaInput::clearEventQueue();
    RawGbaButtons rPad{};
    rPad.r = true;
    GbaInput::update(rPad); // opens at slot 4 ('5')
    GBA_QA_CHECK(qa, GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 4);

    rPad.down = true;
    GbaInput::update(rPad); // row 2 ('8')
    rPad.down = false;
    GbaInput::update(rPad);
    rPad.down = true;
    GbaInput::update(rPad); // row 3 ('0')
    rPad.down = false;
    rPad.left = true;
    GbaInput::update(rPad); // col 0 row 3 ('*')
    rPad.left = false;
    rPad.a = true;
    GbaInput::update(rPad); // confirm '*' via A
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_STAR));

    // Release R while still holding A -> A must be suppressed until released (no ghost FIRE!)
    rPad.r = false;
    GbaInput::update(rPad);
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_FIRE));

    // Release A, then test B cancel on R keypad ('#')
    rPad.a = false;
    GbaInput::update(rPad);
    rPad.r = true;
    GbaInput::update(rPad);
    rPad.down = true;
    rPad.right = true;
    GbaInput::update(rPad); // moves to '#'
    rPad.down = false;
    rPad.right = false;
    rPad.b = true;
    GbaInput::update(rPad); // cancel with B
    rPad.r = false;
    rPad.b = false;
    GbaInput::update(rPad);
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_POUND));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RSK));

    // Verify event queue captured clean press/release pairs
    GbaKeyEvent ev{};
    bool sawStarPress = false;
    while (GbaInput::popKeyEvent(ev)) {
        if (ev.j2meKeyCode == J2ME_KEY_STAR && ev.pressed) {
            sawStarPress = true;
        }
    }
    GBA_QA_CHECK(qa, sawStarPress);
}

inline void verifySramSaveAndCorruption(QaRunner& qa) {
    using gba_platform::GbaSave;

    GbaSave::init();
    GbaSave::eraseAll();
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));
    GBA_QA_CHECK(qa, !GbaSave::hasRecord(1));

    // Known test vector for CRC32-IEEE: "123456789" -> 0xCBF43926
    const uint8_t crcVec[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    GBA_QA_CHECK(qa, GbaSave::crc32Ieee(crcVec, 9) == 0xCBF43926u);
    GBA_QA_CHECK(qa, GbaSave::crc16Ccitt(crcVec, 9) == 0x29B1u);

    std::array<uint8_t, 64> payload{};
    for (size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<uint8_t>((i * 17u) ^ 0x5Au);
    }

    GBA_QA_CHECK(qa, GbaSave::saveRecord(1, payload.data(), payload.size()));
    GBA_QA_CHECK(qa, GbaSave::hasRecord(1));

    std::array<uint8_t, 64> loaded{};
    size_t loadedLen = 0;
    GBA_QA_CHECK(qa, GbaSave::loadRecord(1, loaded.data(), loaded.size(), loadedLen));
    GBA_QA_CHECK(qa, loadedLen == payload.size());
    GBA_QA_CHECK(qa, std::memcmp(payload.data(), loaded.data(), payload.size()) == 0);

    // Corrupt a payload byte in SRAM and verify CRC16/CRC32 catches it
#if !defined(GBA_TARGET)
    const uint8_t orig = GbaSave::debugReadByte(GbaSave::kHeaderSize + 10);
    GbaSave::debugInjectCorruptByte(GbaSave::kHeaderSize + 10, static_cast<uint8_t>(orig ^ 0xFFu));
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));
    GBA_QA_CHECK(qa, !GbaSave::loadRecord(1, loaded.data(), loaded.size(), loadedLen));
#endif
}

inline void verifyVietnameseBitmapFont(QaRunner& qa) {
    using namespace gba_engine;

    GbaBitmapFont::init(12);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == GbaBitmapFont::kBuiltInGlyphCount);
    GBA_QA_CHECK(qa, GbaBitmapFont::lineHeight() == 12);

    // Verify full Vietnamese codepoint coverage (ASCII + Latin-1 + Ext-A/B + 1EA0..1EF9)
    const char16_t sampleVn[] = u"Xin ch\u00E0o Vi\u1EC7t Nam! \u0102\u00C2\u0110\u00CA\u00D4\u01A0\u01AF \u1EA0\u1EBF\u1EE9\u1EF9";
    for (size_t i = 0; sampleVn[i] != u'\0'; ++i) {
        const GlyphLookupResult res = GbaBitmapFont::lookupGlyph(sampleVn[i]);
        GBA_QA_CHECK(qa, res.exactMatch);
        GBA_QA_CHECK(qa, res.advanceWidth >= 3 && res.advanceWidth <= 7);
    }

    // Verify UTF-8 Vietnamese string measurement and 240x160 dialog word wrapping
    const char* utf8Vn = "Ch\xC3\xA0o m\xE1\xBB\xABng b\xE1\xBA\xA1n \xC4\x91\xE1\xBA\xBFn v\xE1\xBB\x9Bi th\xE1\xBA\xBF gi\xE1\xBB\x9Bi J2ME tr\xC3\xAAn GBA 240x160!";
    const int pxWidth = GbaBitmapFont::stringWidthUtf8(utf8Vn);
    GBA_QA_CHECK(qa, pxWidth > 160);

    std::array<char16_t, 128> u16{};
    const size_t u16Len = gba_platform::GbaPlatform::utf8ToU16(utf8Vn, u16.data(), u16.size());
    GBA_QA_CHECK(qa, u16Len > 20);

    std::array<FontLineSlice, 8> lines{};
    const size_t lineCount = GbaBitmapFont::wrapLines(u16.data(), u16Len, 200, lines.data(), lines.size());
    GBA_QA_CHECK(qa, lineCount >= 2);
    for (size_t i = 0; i < lineCount; ++i) {
        GBA_QA_CHECK(qa, lines[i].pixelWidth <= 200);
        GBA_QA_CHECK(qa, lines[i].length > 0);
    }

    // Verify registerGlyphTable compatibility with gen_vn_font_gba.py GbaGlyphEntry & FontGlyph
    struct MockGenGlyph {
        uint16_t codepoint;
        uint16_t tileIndex;
        uint8_t advanceX;
        uint8_t width;
    };
    static constexpr MockGenGlyph kCompactTable[3] = {
        { 0x003Fu, 0u, 6u, 5u }, // '?'
        { 0x0111u, 1u, 6u, 6u }, // 'đ'
        { 0x1EBFu, 2u, 6u, 6u }  // 'ế'
    };
    GbaBitmapFont::registerGlyphTable(kCompactTable, 3, 10);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == 3);
    GBA_QA_CHECK(qa, GbaBitmapFont::lineHeight() == 10);
    // Uppercase 'Đ' (0x0110) and 'Ế' (0x1EBE) must fold to 'đ' / 'ế' when omitted in compact table
    const GlyphLookupResult fbD = GbaBitmapFont::lookupGlyph(u'\u0110');
    GBA_QA_CHECK(qa, !fbD.exactMatch && fbD.tileIndex == 1);
    const GlyphLookupResult fbE = GbaBitmapFont::lookupGlyph(u'\u1EBE');
    GBA_QA_CHECK(qa, !fbE.exactMatch && fbE.tileIndex == 2);

    // Restore built-in table
    GbaBitmapFont::init(12);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == GbaBitmapFont::kBuiltInGlyphCount);
}

inline void verifyGbaGraphicsAndOamBudget(QaRunner& qa) {
    using namespace gba_engine;

    GbaGraphics gfx;
    gfx.beginFrame(240, 160);
    gfx.setColor(0xFF8040u);
    GBA_QA_CHECK(qa, gfx.getColorBgr555() == rgb888ToBgr555(0xFF8040u));

    // Anchor + translate + clip test
    gfx.translate(10, 20);
    gfx.setClip(0, 0, 100, 100);
    GBA_QA_CHECK(qa, gfx.drawSprite(nullptr, 50, 50, 16, 16, HCENTER | VCENTER, TRANS_MIRROR, 3, 1));
    GBA_QA_CHECK(qa, gfx.spritesUsed() == 1);
    GBA_QA_CHECK(qa, gfx.recordedSprites()[0].screenX == (10 + 50 - 8));
    GBA_QA_CHECK(qa, gfx.recordedSprites()[0].screenY == (20 + 50 - 8));
    GBA_QA_CHECK(qa, gfx.recordedSprites()[0].hFlip && !gfx.recordedSprites()[0].vFlip);

    // Sprite completely outside clip should be culled without consuming OAM
    GBA_QA_CHECK(qa, !gfx.drawSprite(nullptr, 150, 150, 16, 16, LEFT | TOP));
    GBA_QA_CHECK(qa, gfx.spritesUsed() == 1);

    // Exhaust 128 OAM limit and ensure overflow is cleanly rejected and tracked
    for (int i = 1; i < GbaGraphics::kMaxOamSprites; ++i) {
        GBA_QA_CHECK(qa, gfx.drawSprite(nullptr, 10, 10, 8, 8, LEFT | TOP));
    }
    GBA_QA_CHECK(qa, !gfx.drawSprite(nullptr, 10, 10, 8, 8, LEFT | TOP));
    GBA_QA_CHECK(qa, gfx.spritesUsed() == 128);
    GBA_QA_CHECK(qa, gfx.isOamBudgetExceeded());
    gfx.endFrame();
    GBA_QA_CHECK(qa, gfx.spritesPeak() == 128);
}

inline void verifyAudioState(QaRunner& qa) {
    using gba_platform::GbaAudio;
    GBA_QA_CHECK(qa, GbaAudio::init());
    GbaAudio::setVolumeLevel(4);
    GBA_QA_CHECK(qa, GbaAudio::getVolumeLevel() == 4);
    GbaAudio::playBgm(2, -1);
    GBA_QA_CHECK(qa, GbaAudio::isPlaying() && !GbaAudio::isPaused() && GbaAudio::currentTrack() == 2);
    GbaAudio::pauseAll();
    GBA_QA_CHECK(qa, GbaAudio::isPaused());
    GbaAudio::resumeAll();
    GBA_QA_CHECK(qa, !GbaAudio::isPaused());
    GbaAudio::playSfx(5);
    GBA_QA_CHECK(qa, GbaAudio::lastSfxPlayed() == 5);
    GbaAudio::stopBgm();
    GBA_QA_CHECK(qa, !GbaAudio::isPlaying() && GbaAudio::currentTrack() == -1);
    GbaAudio::shutdown();
}

} // namespace gba_qa
