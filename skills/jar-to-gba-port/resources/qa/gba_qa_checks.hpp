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
    (runner).check((cond), #cond, __FILE__, __LINE__)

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

    // Exact Java `>> shift` semantics for positive, negative and boundary numbers
    GBA_QA_CHECK(qa, floorDiv16(0) == 0);
    GBA_QA_CHECK(qa, floorDiv16(15) == 0);
    GBA_QA_CHECK(qa, floorDiv16(16) == 1);
    GBA_QA_CHECK(qa, floorDiv16(-1) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-4) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-16) == -1);
    GBA_QA_CHECK(qa, floorDiv16(-17) == -2);
    GBA_QA_CHECK(qa, floorDiv16(INT32_MIN) == -134217728);
    GBA_QA_CHECK(qa, floorDivPow2(-9, 3) == -2);
    GBA_QA_CHECK(qa, floorDivPow2(24, 3) == 3);
    GBA_QA_CHECK(qa, floorDivPow2(-1, 31) == -1);
    GBA_QA_CHECK(qa, floorDivPow2(0x40000000, 30) == 1);

    // FixedQ12 arithmetic without FPU (including negative values, rounding, div-by-zero, wrap-safe ops)
    const FixedQ12 a = FixedQ12::fromRatio(3, 2); // 1.5
    const FixedQ12 b = FixedQ12::fromInt(4);
    GBA_QA_CHECK(qa, (a * b).roundInt() == 6);
    GBA_QA_CHECK(qa, (b / a).roundInt() == 3); // 2.666 -> rounds to 3
    GBA_QA_CHECK(qa, (b / FixedQ12(0)).raw() == 0);
    GBA_QA_CHECK(qa, FixedQ12::fromRatio(5, 0).raw() == 0);
    GBA_QA_CHECK(qa, FixedQ12::fromInt(-5).toInt() == -5);
    const FixedQ12 negHalf = FixedQ12::fromRatio(-5, 2); // -2.5
    GBA_QA_CHECK(qa, negHalf.toInt() == -2);
    GBA_QA_CHECK(qa, negHalf.floorInt() == -3);
    GBA_QA_CHECK(qa, negHalf.roundInt() == -3);
    // Boundary raw values must not trigger signed overflow UB in roundInt / unary negation / add
    const FixedQ12 minRaw = FixedQ12::fromRaw(INT32_MIN);
    GBA_QA_CHECK(qa, minRaw.roundInt() == -524288);
    GBA_QA_CHECK(qa, (-minRaw).raw() == INT32_MIN);
    GBA_QA_CHECK(qa, (FixedQ12::fromRaw(INT32_MAX) + FixedQ12::fromRaw(1)).raw() == INT32_MIN);

    // Interpolation edge cases
    GBA_QA_CHECK(qa, lerpCoordRound(100, 120, FixedQ12::fromRatio(1, 2)) == 110);
    GBA_QA_CHECK(qa, lerpCoordRound(120, 100, FixedQ12::fromRatio(1, 2)) == 110);
    GBA_QA_CHECK(qa, lerpCoordRound(100, 120, FixedQ12(0)) == 100);
    GBA_QA_CHECK(qa, lerpCoordRound(100, 120, FixedQ12::fromRatio(-1, 2)) == 100);
    GBA_QA_CHECK(qa, lerpCoordRound(100, 120, FixedQ12::fromRatio(1, 2), false) == 120);
    GBA_QA_CHECK(qa, lerpCoordRound(0, 200, FixedQ12::fromRatio(1, 2), true, 96) == 200); // snaps beyond threshold
}

inline void verifyByteReaderWriter(QaRunner& qa) {
    using gba_engine::ByteReader;
    using gba_engine::ByteWriterView;
    using gba_engine::FixedU16String;
    using gba_engine::kUnicodeReplacementChar;

    std::array<uint8_t, 128> buf{};
    ByteWriterView w(buf.data(), buf.size());
    w.writeByte(-42);
    w.writeUByte(200);
    w.writeBoolean(true);
    w.writeShort(-1234);
    w.writeInt(0x12345678);
    w.writeLong(-9876543210123LL);

    // Write Vietnamese UTF-16 string + embedded NUL (Modified UTF-8 encodes U+0000 as C0 80)
    const char16_t vnText[] = {
        u'T', u'i', u'\u1EBF', u'n', u'g', u' ', u'V', u'i', u'\u1EC7', u't', u'\0', u'!'
    };
    w.writeUTF(vnText, 12);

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
    GBA_QA_CHECK(qa, decoded.size() == 12);
    GBA_QA_CHECK(qa, decoded[0] == u'T');
    GBA_QA_CHECK(qa, decoded[2] == u'\u1EBF'); // ế
    GBA_QA_CHECK(qa, decoded[8] == u'\u1EC7'); // ệ
    GBA_QA_CHECK(qa, decoded[10] == u'\0');
    GBA_QA_CHECK(qa, decoded[11] == u'!');

    int16_t table[6]{};
    int16_t rows = 0;
    int16_t cols = 0;
    const size_t readCount = r.readFlatShortTable(table, 6, rows, cols);
    GBA_QA_CHECK(qa, rows == 2 && cols == 3 && readCount == 6);
    GBA_QA_CHECK(qa, table[0] == 10 && table[5] == 60);
    GBA_QA_CHECK(qa, r.eof());

    // Null / overflow / corrupt-table defensive checks
    ByteReader nullReader(nullptr, 100);
    GBA_QA_CHECK(qa, nullReader.eof() && nullReader.readInt() == 0 && nullReader.readBytes(nullptr, 4) == 0);
    r.skip(static_cast<size_t>(-1));
    GBA_QA_CHECK(qa, r.eof());

    // Corrupt flat short table claiming 32767 x 32767 shorts on a 6-byte stream must exit immediately
    const uint8_t corruptTbl[6] = {0x7F, 0xFF, 0x7F, 0xFF, 0x00, 0x2A};
    ByteReader cr(corruptTbl, sizeof(corruptTbl));
    int16_t oneElem[1]{};
    const size_t nCorrupt = cr.readFlatShortTable(oneElem, 1, rows, cols);
    GBA_QA_CHECK(qa, nCorrupt == 1 && oneElem[0] == 42 && cr.eof());

    // Malformed Modified UTF-8 (truncated 2-byte, bad continuation, 4-byte lead) -> U+FFFD without OOB
    const uint8_t badModUtf8[] = {0xC3, 0x20, 0xE1, 0x80, 0x21, 0xF0, 0xC3};
    char16_t modOut[16]{};
    const size_t modN = gba_engine::decodeModifiedUtf8(badModUtf8, sizeof(badModUtf8), modOut, 16);
    GBA_QA_CHECK(qa, modN >= 5);
    GBA_QA_CHECK(qa, modOut[0] == kUnicodeReplacementChar && modOut[1] == u' ');
    GBA_QA_CHECK(qa, modOut[modN - 1] == kUnicodeReplacementChar);

    // ByteWriterView overflow & null safety
    ByteWriterView nullWriter(nullptr, 16);
    nullWriter.writeInt(1);
    GBA_QA_CHECK(qa, nullWriter.overflow() && nullWriter.size() == 0);
}

inline void verifyUtf8EdgeCases(QaRunner& qa) {
    using gba_platform::GbaPlatform;
    using gba_engine::GbaBitmapFont;
    using gba_engine::kUnicodeReplacementChar;

    std::array<char16_t, 32> u16{};

    // 1. Overlong 2-byte, 3-byte, 4-byte sequences must be rejected (never decoded to ASCII/BMP)
    const char overlong2Nul[] = {'\xC0', '\x80'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(overlong2Nul, 2, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == kUnicodeReplacementChar && u16[1] == kUnicodeReplacementChar);

    const char overlong2Slash[] = {'\xC0', '\xAF'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(overlong2Slash, 2, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == kUnicodeReplacementChar && u16[1] == kUnicodeReplacementChar);

    const char overlong3[] = {'\xE0', '\x80', '\xAF'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(overlong3, 3, u16.data(), u16.size()) == 3);
    GBA_QA_CHECK(qa, u16[0] == kUnicodeReplacementChar && u16[1] == kUnicodeReplacementChar &&
                     u16[2] == kUnicodeReplacementChar);

    const char overlong4[] = {'\xF0', '\x80', '\x80', '\xAF'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(overlong4, 4, u16.data(), u16.size()) == 4);
    GBA_QA_CHECK(qa, u16[0] == kUnicodeReplacementChar && u16[3] == kUnicodeReplacementChar);

    // 2. UTF-16 surrogate halves encoded in UTF-8 (ED A0 80 .. ED BF BF) must be rejected
    const char surrogateUtf8[] = {'\xED', '\xA0', '\x80', '\xED', '\xBF', '\xBF'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(surrogateUtf8, 6, u16.data(), u16.size()) == 6);
    for (size_t i = 0; i < 6; ++i) {
        GBA_QA_CHECK(qa, u16[i] == kUnicodeReplacementChar);
    }

    // 3. Above U+10FFFF (F4 90 80 80) and invalid lead bytes (F5, FE, FF)
    const char aboveMax[] = {'\xF4', '\x90', '\x80', '\x80', '\xFE', '\xFF'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(aboveMax, 6, u16.data(), u16.size()) == 6);
    for (size_t i = 0; i < 6; ++i) {
        GBA_QA_CHECK(qa, u16[i] == kUnicodeReplacementChar);
    }

    // 4. Truncated sequences emit one U+FFFD (not silently dropped) and recover before valid ASCII
    const char truncTail[] = {'A', '\xE1', '\xBB'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(truncTail, 3, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == u'A' && u16[1] == kUnicodeReplacementChar);

    const char badThenAscii[] = {'\xF0', '\x9F', 'B'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(badThenAscii, 3, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == kUnicodeReplacementChar && u16[1] == u'B');

    // GbaBitmapFont::nextUtf8Codepoint must agree (never swallow 'B' after truncated 4-byte prefix)
    size_t pos = 0;
    GBA_QA_CHECK(qa, GbaBitmapFont::nextUtf8Codepoint(badThenAscii, 3, pos) == kUnicodeReplacementChar);
    GBA_QA_CHECK(qa, GbaBitmapFont::nextUtf8Codepoint(badThenAscii, 3, pos) == u'B');
    GBA_QA_CHECK(qa, pos == 3);

    // 5. Valid 4-byte supplementary codepoint (U+1F600) round-trips UTF-8 <-> UTF-16 surrogate pair
    const char emoji[] = {'\xF0', '\x9F', '\x98', '\x80'};
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(emoji, 4, u16.data(), 1) == 0); // never split surrogate pair
    GBA_QA_CHECK(qa, GbaPlatform::utf8ToU16(emoji, 4, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == 0xD83Du && u16[1] == 0xDE00u);

    char rtUtf8[16]{};
    const size_t rtLen = GbaPlatform::u16ToUtf8(u16.data(), 2, rtUtf8, sizeof(rtUtf8));
    GBA_QA_CHECK(qa, rtLen == 4 && std::memcmp(rtUtf8, emoji, 4) == 0);

    // Lone surrogate in UTF-16 encodes as U+FFFD (EF BF BD), not invalid CESU-8
    const char16_t loneSurrogate[1] = {0xD800u};
    const size_t lsLen = GbaPlatform::u16ToUtf8(loneSurrogate, 1, rtUtf8, sizeof(rtUtf8));
    GBA_QA_CHECK(qa, lsLen == 3 &&
                     static_cast<uint8_t>(rtUtf8[0]) == 0xEFu &&
                     static_cast<uint8_t>(rtUtf8[1]) == 0xBFu &&
                     static_cast<uint8_t>(rtUtf8[2]) == 0xBDu);

    // utf16beToU16 with trailing odd byte must ignore trailing byte safely
    const uint8_t beBytes[5] = {0x00, 0x41, 0x1E, 0xBF, 0xFF};
    GBA_QA_CHECK(qa, GbaPlatform::utf16beToU16(beBytes, 5, u16.data(), u16.size()) == 2);
    GBA_QA_CHECK(qa, u16[0] == u'A' && u16[1] == u'\u1EBF');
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

    // 1. 128x160 across Crop / PanCamera / Fit
    GbaDisplay::initPreset(J2meResolutionPreset::Res128x160, ViewportMode::Crop);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 56 && GbaDisplay::viewport().offsetY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 128 && GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camX == 0 && GbaDisplay::viewport().camY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapX(0) == 56 && GbaDisplay::viewport().mapX(128) == 184);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().isVisible(0, 0, 16, 16));
    GBA_QA_CHECK(qa, !GbaDisplay::viewport().isVisible(-20, 0, 16, 16)); // inside pillarbox, outside J2ME canvas

    GbaDisplay::setMode(ViewportMode::PanCamera);
    GbaDisplay::panCamera(50, 50);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camX == 0 && GbaDisplay::viewport().camY == 0);

    GbaDisplay::setMode(ViewportMode::Fit); // must NOT upscale beyond 1:1
    GBA_QA_CHECK(qa, GbaDisplay::viewport().scale == gba_engine::FixedQ12(1));
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 128 && GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 56 && GbaDisplay::viewport().offsetY == 0);

    // 2. 176x208 across Crop / PanCamera / Fit
    GbaDisplay::initPreset(J2meResolutionPreset::Res176x208, ViewportMode::Crop);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 32 && GbaDisplay::viewport().offsetY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 176 && GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 24);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapY(24) == 0 && GbaDisplay::viewport().mapY(184) == 160);

    GbaDisplay::setMode(ViewportMode::PanCamera);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 32);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().maxCamX() == 0 && GbaDisplay::viewport().maxCamY() == 48);
    GbaDisplay::focusCameraOn(88, 200);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 48);
    GbaDisplay::panCamera(0, -100);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 0);

    GbaDisplay::setMode(ViewportMode::Fit); // 160/208 -> 135x160 centered at X=52
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 135 && GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 52 && GbaDisplay::viewport().offsetY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapY(208) == 160);
    GBA_QA_CHECK(qa, !GbaDisplay::viewport().isVisible(-10, 0, 8, 8));

    // 3. 240x320 across Crop / PanCamera / Fit
    GbaDisplay::initPreset(J2meResolutionPreset::Res240x320, ViewportMode::Crop);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 0 && GbaDisplay::viewport().camY == 80);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapY(80) == 0 && GbaDisplay::viewport().mapY(240) == 160);

    GbaDisplay::setMode(ViewportMode::PanCamera);
    GbaDisplay::focusCameraOn(120, 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camX == 0 && GbaDisplay::viewport().camY == 80);
    GbaDisplay::panCamera(0, 1000);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().camY == 160);

    GbaDisplay::setMode(ViewportMode::Fit); // half scale (120x160) centered at X=60
    GBA_QA_CHECK(qa, GbaDisplay::viewport().viewWidth == 120 && GbaDisplay::viewport().viewHeight == 160);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().offsetX == 60 && GbaDisplay::viewport().offsetY == 0);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapX(0) == 60 && GbaDisplay::viewport().mapX(240) == 180);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().mapY(320) == 160);
    // 1x1 bullet in Fit mode must stay visible (>= 1px), while off-canvas rects stay culled
    const gba_engine::Rect tiny = GbaDisplay::viewport().mapRect(11, 11, 1, 1);
    GBA_QA_CHECK(qa, tiny.w == 1 && tiny.h == 1);
    GBA_QA_CHECK(qa, GbaDisplay::viewport().isVisible(11, 11, 1, 1));
    GBA_QA_CHECK(qa, !GbaDisplay::viewport().isVisible(-10, 10, 8, 8));
    GBA_QA_CHECK(qa, !GbaDisplay::viewport().isVisible(240, 10, 1, 1));

    // CPU budget warning check (85% warn, 100% critical, negative clamped to 0%)
#if !defined(GBA_TARGET)
    GbaDisplay::resetCpuBudgetCounters();
    GbaPlatform::setSimulatedCpuUsageQ12(-100);
    GBA_QA_CHECK(qa, GbaDisplay::updateCpuBudget(85, 100).usagePercent == 0);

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

    // 0. Exact J2ME keycode constant checks
    GBA_QA_CHECK(qa, J2ME_KEY_UP == -1 && J2ME_KEY_DOWN == -2 && J2ME_KEY_LEFT == -3 && J2ME_KEY_RIGHT == -4);
    GBA_QA_CHECK(qa, J2ME_KEY_FIRE == -5 && J2ME_KEY_LSK == -6 && J2ME_KEY_RSK == -7);
    GBA_QA_CHECK(qa, J2ME_KEY_0 == 48 && J2ME_KEY_9 == 57 && J2ME_KEY_STAR == 42 && J2ME_KEY_POUND == 35);

    GbaInput::init();
    GbaInput::quickWheel().setRadialSlot(1, J2ME_KEY_2, "Skill2", true);

    // 1. Standard gameplay D-pad + A/B/Select + shared-key release ordering (B & START both map to RSK)
    RawGbaButtons b{};
    b.right = true;
    b.a = true;
    b.b = true;
    b.start = true;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_FIRE));
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_RSK));
    GBA_QA_CHECK(qa, (GbaInput::j2meKeyMask() & (KEY_RIGHT | KEY_FIRE)) == (KEY_RIGHT | KEY_FIRE));

    // Releasing B while START is still held must keep RSK held
    b.b = false;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(J2ME_KEY_RSK));
    b.start = false;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RSK));

    // 2. While moving RIGHT, hold L to open Radial8 Quick-Wheel -> RIGHT must release cleanly (no stuck state!)
    b.a = false;
    b.l = true;
    b.up = true; // NE diagonal (up + right) -> slot 1 ('2' / "Skill2")
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::justReleasedJ2meKey(J2ME_KEY_RIGHT));
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 1);

    // Diagonal release grace: lifting UP 1 frame before lifting L must still confirm NE (slot 1), not E (slot 2)
    b.up = false;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 1);

    // Confirm on L release while RIGHT is still held -> emits '2', suppresses RIGHT until release!
    b.l = false;
    GbaInput::update(b);
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_2));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));

    // Next frame clears the 1-frame Quick-Wheel pulse; RIGHT stays suppressed while still held
    GbaInput::update(b);
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_2));
    GBA_QA_CHECK(qa, GbaInput::justReleasedJ2meKey(J2ME_KEY_2));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RIGHT));
    GbaInput::update(RawGbaButtons{}); // release RIGHT

    // 3. L+R overlap: open L (Radial8), press R while L held, release L while R still held ->
    //    confirms L's slot, stays CLOSED until R is also released (no surprise switch to Keypad3x4).
    RawGbaButtons lr{};
    lr.l = true;
    lr.down = true; // S -> slot 4 ('5')
    GbaInput::update(lr);
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeTrigger() == WheelTrigger::LeftShoulder);
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 4);

    lr.r = true; // pressing R while L owns wheel keeps LeftShoulder
    GbaInput::update(lr);
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeTrigger() == WheelTrigger::LeftShoulder);

    lr.l = false; // release owner L while R is still held
    lr.down = false;
    GbaInput::update(lr);
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, GbaInput::justPressedJ2meKey(J2ME_KEY_5));
    GBA_QA_CHECK(qa, GbaInput::quickWheel().isWaitingForShoulderRelease());

    // Keep holding R alone: wheel must remain closed until both shoulders released
    GbaInput::update(lr);
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GbaInput::update(RawGbaButtons{}); // release R -> clears wait lock
    GBA_QA_CHECK(qa, !GbaInput::quickWheel().isWaitingForShoulderRelease());

    // 4. B cancel while holding a direction in Radial8 must STICK on subsequent frames (no accidental re-select)
    RawGbaButtons bc{};
    bc.l = true;
    bc.left = true; // W -> slot 6 ('7')
    GbaInput::update(bc);
    GBA_QA_CHECK(qa, GbaInput::quickWheel().activeSlot() == 6);
    bc.b = true;
    GbaInput::update(bc); // cancel with B while still holding LEFT
    GBA_QA_CHECK(qa, GbaInput::quickWheel().isCancelled());
    bc.b = false;
    GbaInput::update(bc); // still holding LEFT -> must STAY cancelled
    GBA_QA_CHECK(qa, GbaInput::quickWheel().isCancelled());
    bc.l = false;
    bc.left = false;
    GbaInput::update(bc); // release L -> nothing confirmed
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_7));

    // 5. Hold R to open 3x4 Keypad Grid (starts at '5' = index 4), move Down twice + Left once -> '*'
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

    // Release A, then test disabled slot does not confirm
    rPad.a = false;
    GbaInput::update(rPad);
    GbaInput::quickWheel().setKeypadSlot(4, J2ME_KEY_5, "5", false);
    rPad.r = true;
    rPad.a = true;
    GbaInput::update(rPad);
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_5));
    GbaInput::update(RawGbaButtons{});
    GbaInput::quickWheel().setKeypadSlot(4, J2ME_KEY_5, "5", true);

    // Test B cancel on R keypad ('#')
    rPad = RawGbaButtons{};
    rPad.r = true;
    GbaInput::update(rPad);
    rPad.down = true;
    rPad.right = true;
    GbaInput::update(rPad); // moves to '9'
    rPad.down = false;
    rPad.right = false;
    rPad.b = true;
    GbaInput::update(rPad); // cancel with B
    rPad.r = false;
    rPad.b = false;
    GbaInput::update(rPad);
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_9));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(J2ME_KEY_RSK));

    // Verify event queue captured clean press/release pairs
    GbaKeyEvent ev{};
    bool sawStarPress = false;
    bool sawStarRelease = false;
    while (GbaInput::popKeyEvent(ev)) {
        if (ev.j2meKeyCode == J2ME_KEY_STAR && ev.pressed) {
            sawStarPress = true;
        }
        if (ev.j2meKeyCode == J2ME_KEY_STAR && !ev.pressed) {
            sawStarRelease = true;
        }
    }
    GBA_QA_CHECK(qa, sawStarPress && sawStarRelease);

    // State transition with buttons held (A + L + RIGHT) must suppress edges, repeat, and Quick-Wheel
    RawGbaButtons held{};
    held.a = true;
    held.l = true;
    held.right = true;
    GbaInput::update(held);
    GbaInput::resetAllState();
    GbaInput::poll();
    GBA_QA_CHECK(qa, !GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, GbaInput::queuedEventCount() == 0);
    GBA_QA_CHECK(qa, !GbaInput::justPressedButton(GbaButton::A));
    GBA_QA_CHECK(qa, !GbaInput::isButtonRepeated(GbaButton::A));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(gba_engine::J2ME_KEY_FIRE));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(gba_engine::J2ME_KEY_RIGHT));

    // Releasing L while keeping RIGHT held, then pressing+releasing L must not emit Radial8 East
    RawGbaButtons holdRight{};
    holdRight.right = true;
    GbaInput::update(holdRight);
    RawGbaButtons holdRightAndL{};
    holdRightAndL.right = true;
    holdRightAndL.l = true;
    GbaInput::update(holdRightAndL);
    GbaInput::update(holdRight);
    GBA_QA_CHECK(qa, GbaInput::queuedEventCount() == 0);

    // Releasing then re-pressing A must emit a clean new press
    GbaInput::update(RawGbaButtons{});
    RawGbaButtons pressA{};
    pressA.a = true;
    GbaInput::update(pressA);
    GBA_QA_CHECK(qa, GbaInput::justPressedButton(GbaButton::A));
    GBA_QA_CHECK(qa, GbaInput::isJ2meKeyHeld(gba_engine::J2ME_KEY_FIRE));
    // Re-init with a button held must clear stale host g_lastRaw/g_currBtn
    GbaInput::init();
    GbaInput::poll();
    GBA_QA_CHECK(qa, !GbaInput::isButtonHeld(GbaButton::A));
    GBA_QA_CHECK(qa, !GbaInput::isJ2meKeyHeld(gba_engine::J2ME_KEY_FIRE));
    GbaInput::update(RawGbaButtons{});
}

inline void verifySramSaveAndCorruption(QaRunner& qa) {
    using gba_platform::GbaSave;

    GbaSave::init();
    GbaSave::eraseAll();
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));
    GBA_QA_CHECK(qa, !GbaSave::hasRecord(1));

    // Known standard test vectors: CRC32-IEEE("123456789") = 0xCBF43926, CRC16-CCITT-FALSE = 0x29B1
    const uint8_t crcVec[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    GBA_QA_CHECK(qa, GbaSave::crc32Ieee(crcVec, 9) == 0xCBF43926u);
    GBA_QA_CHECK(qa, GbaSave::crc16Ccitt(crcVec, 9) == 0x29B1u);
    GBA_QA_CHECK(qa, GbaSave::crc32Ieee(crcVec, 0) == 0u);
    GBA_QA_CHECK(qa, GbaSave::crc16Ccitt(crcVec, 0) == 0xFFFFu);

    // Streaming multi-chunk CRCs must match one-shot CRCs identically
    const uint32_t stream32 = GbaSave::crc32Finish(
        GbaSave::crc32Update(GbaSave::crc32Update(GbaSave::crc32Begin(), crcVec, 4), crcVec + 4, 5));
    const uint16_t stream16 = GbaSave::crc16Update(GbaSave::crc16Update(0xFFFFu, crcVec, 4), crcVec + 4, 5);
    GBA_QA_CHECK(qa, stream32 == 0xCBF43926u && stream16 == 0x29B1u);
    GBA_QA_CHECK(qa, GbaSave::crc32Ieee(crcVec + 4, 5, GbaSave::crc32Ieee(crcVec, 4)) == 0xCBF43926u);

    std::array<uint8_t, 64> payload{};
    for (size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<uint8_t>((i * 17u) ^ 0x5Au);
    }

    GBA_QA_CHECK(qa, GbaSave::saveRecord(1, payload.data(), payload.size()));
    GBA_QA_CHECK(qa, GbaSave::hasRecord(1));
    GBA_QA_CHECK(qa, !GbaSave::hasRecord(2));
    // Reject out-of-range recordId / slot / oversized payload
    GBA_QA_CHECK(qa, !GbaSave::saveRecord(0, payload.data(), payload.size()));
    GBA_QA_CHECK(qa, !GbaSave::saveRecord(5, payload.data(), payload.size()));
    GBA_QA_CHECK(qa, !GbaSave::saveSlot(0, payload.data(), GbaSave::kMaxPayloadSize + 1));

    // Zero-length payload round-trip + custom format version check on slot 1 (record 2)
    GBA_QA_CHECK(qa, GbaSave::saveSlot(1, nullptr, 0, 2));
    size_t zeroLen = 99;
    GBA_QA_CHECK(qa, !GbaSave::loadSlot(1, nullptr, 0, zeroLen, 1)); // wrong version rejected
    GBA_QA_CHECK(qa, GbaSave::loadSlot(1, nullptr, 0, zeroLen, 2) && zeroLen == 0);

    std::array<uint8_t, 64> loaded{};
    size_t loadedLen = 0;
    GBA_QA_CHECK(qa, GbaSave::loadRecord(1, loaded.data(), loaded.size(), loadedLen));
    GBA_QA_CHECK(qa, loadedLen == payload.size());
    GBA_QA_CHECK(qa, std::memcmp(payload.data(), loaded.data(), payload.size()) == 0);

    // Corrupt a payload byte AND a header metadata byte in SRAM -> CRC16/CRC32 catches both cleanly
#if !defined(GBA_TARGET)
    loaded.fill(0xAAu);
    const uint8_t orig = GbaSave::debugReadByte(GbaSave::kHeaderSize + 10);
    GbaSave::debugInjectCorruptByte(GbaSave::kHeaderSize + 10, static_cast<uint8_t>(orig ^ 0xFFu));
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));
    GBA_QA_CHECK(qa, !GbaSave::loadRecord(1, loaded.data(), loaded.size(), loadedLen));
    GBA_QA_CHECK(qa, loaded[0] == 0xAAu); // caller buffer untouched on failed load

    // Restore payload byte, corrupt payloadSize header byte (offset 8) -> caught by CRC over metadata
    GbaSave::debugInjectCorruptByte(GbaSave::kHeaderSize + 10, orig);
    GBA_QA_CHECK(qa, GbaSave::verifySlot(0));
    const uint8_t origSizeByte = GbaSave::debugReadByte(8);
    GbaSave::debugInjectCorruptByte(8, static_cast<uint8_t>(origSizeByte ^ 0x01u));
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));

    // eraseSlot invalidates slot 1 without touching slot 0 (re-saved cleanly)
    GBA_QA_CHECK(qa, GbaSave::saveRecord(1, payload.data(), payload.size()));
    GBA_QA_CHECK(qa, GbaSave::eraseSlot(1));
    GBA_QA_CHECK(qa, GbaSave::hasRecord(1) && !GbaSave::verifySlot(1, 2));
#endif
}

inline void verifyVietnameseBitmapFont(QaRunner& qa) {
    using namespace gba_engine;

    GbaBitmapFont::init(12);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == GbaBitmapFont::kBuiltInGlyphCount);
    GBA_QA_CHECK(qa, GbaBitmapFont::lineHeight() == 12);
    GBA_QA_CHECK(qa, GbaBitmapFont::tileWidth() == 8 && GbaBitmapFont::tileHeight() == 16);

    // Verify full Vietnamese codepoint coverage (ASCII + Latin-1 + Ext-A/B + 1EA0..1EF9)
    const char16_t sampleVn[] = u"Xin ch\u00E0o Vi\u1EC7t Nam! \u0102\u00C2\u0110\u00CA\u00D4\u01A0\u01AF \u1EA0\u1EBF\u1EE9\u1EF9";
    for (size_t i = 0; sampleVn[i] != u'\0'; ++i) {
        const GlyphLookupResult res = GbaBitmapFont::lookupGlyph(sampleVn[i]);
        GBA_QA_CHECK(qa, res.exactMatch);
        GBA_QA_CHECK(qa, res.advanceWidth >= 3 && res.advanceWidth <= 7);
    }

    // Verify drawChar uses tileWidth x tileHeight (8x16), NOT lineHeight (12)
    GbaGraphics fontGfx;
    fontGfx.beginFrame(240, 160);
    GbaBitmapFont::drawChar(fontGfx, nullptr, u'A', 10, 20, 2);
    GBA_QA_CHECK(qa, fontGfx.spritesUsed() == 1);
    GBA_QA_CHECK(qa, fontGfx.recordedSprites()[0].width == 8 && fontGfx.recordedSprites()[0].height == 16);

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

    // Leading spaces followed by an overlong token must still wrap within maxWidth
    const char16_t leadOverlong[] = u"   ABCDEFGHIJKLMNOP";
    const size_t leadLines = GbaBitmapFont::wrapLines(leadOverlong, 19, 30, lines.data(), lines.size());
    GBA_QA_CHECK(qa, leadLines >= 3);
    for (size_t i = 0; i < leadLines; ++i) {
        GBA_QA_CHECK(qa, lines[i].pixelWidth <= 30);
    }

    // Verify registerGlyphTable compatibility with FontGlyph + custom tile size + uppercase folding
    static constexpr FontGlyph kCompactTable[3] = {
        { u'?', 0u, 6u, 5u },
        { u'\u0111', 1u, 6u, 6u }, // 'đ'
        { u'\u1EBF', 2u, 6u, 6u }  // 'ế'
    };
    GbaBitmapFont::registerGlyphTable(kCompactTable, 3, 10, 8, 8);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == 3);
    GBA_QA_CHECK(qa, GbaBitmapFont::lineHeight() == 10);
    GBA_QA_CHECK(qa, GbaBitmapFont::tileWidth() == 8 && GbaBitmapFont::tileHeight() == 8);
    // Uppercase 'Đ' (0x0110) and 'Ế' (0x1EBE) must fold to 'đ' / 'ế' when omitted in compact table
    const GlyphLookupResult fbD = GbaBitmapFont::lookupGlyph(u'\u0110');
    GBA_QA_CHECK(qa, !fbD.exactMatch && fbD.tileIndex == 1);
    const GlyphLookupResult fbE = GbaBitmapFont::lookupGlyph(u'\u1EBE');
    GBA_QA_CHECK(qa, !fbE.exactMatch && fbE.tileIndex == 2);

    // Restore built-in table (also resets tile size back to 8x16)
    GbaBitmapFont::init(12);
    GBA_QA_CHECK(qa, GbaBitmapFont::glyphCount() == GbaBitmapFont::kBuiltInGlyphCount);
    GBA_QA_CHECK(qa, GbaBitmapFont::tileHeight() == 16);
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
    GBA_QA_CHECK(qa, gfx.recordedSprites()[0].rotationCw == 0);

    // 90-degree J2ME transform swaps anchor box dimensions (16x8 -> 8x16) and records rotationCw
    GBA_QA_CHECK(qa, gfx.drawSprite(nullptr, 20, 20, 16, 8, LEFT | TOP, TRANS_MIRROR_ROT90, 1, 0));
    GBA_QA_CHECK(qa, gfx.recordedSprites()[1].width == 8 && gfx.recordedSprites()[1].height == 16);
    GBA_QA_CHECK(qa, gfx.recordedSprites()[1].hFlip && !gfx.recordedSprites()[1].vFlip);
    GBA_QA_CHECK(qa, gfx.recordedSprites()[1].rotationCw == 90);

    // Sprite completely outside clip should be culled without consuming OAM
    GBA_QA_CHECK(qa, !gfx.drawSprite(nullptr, 150, 150, 16, 16, LEFT | TOP));
    GBA_QA_CHECK(qa, gfx.spritesUsed() == 2);

    // Exhaust 128 OAM limit and ensure overflow is cleanly rejected and tracked
    for (int i = 2; i < GbaGraphics::kMaxOamSprites; ++i) {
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
    using gba_platform::GbaAudioBank;
    using gba_platform::GbaMusicRef;
    using gba_platform::GbaSoundRef;

    static const int kDummyMusic = 0;
    static const int kDummySfx = 0;
    static const GbaMusicRef kBgm[3] = {&kDummyMusic, nullptr, &kDummyMusic};
    static const GbaSoundRef kSfx[6] = {&kDummySfx, nullptr, &kDummySfx, &kDummySfx, &kDummySfx, &kDummySfx};
    static const GbaAudioBank kBank{kBgm, 3, kSfx, 6};

    // Unregistered bank must reject playback without fabricating active state
    GBA_QA_CHECK(qa, GbaAudio::init(nullptr));
    GbaAudio::playBgm(0, -1);
    GBA_QA_CHECK(qa, !GbaAudio::isPlaying() && GbaAudio::currentTrack() == -1);
    GbaAudio::playSfx(0);
    GBA_QA_CHECK(qa, GbaAudio::lastSfxPlayed() == -1);

    GBA_QA_CHECK(qa, GbaAudio::init(&kBank));
    GbaAudio::setVolumeLevel(4);
    GBA_QA_CHECK(qa, GbaAudio::getVolumeLevel() == 4);
    GbaAudio::playBgm(2, -1);
    GBA_QA_CHECK(qa, GbaAudio::isPlaying() && !GbaAudio::isPaused() && GbaAudio::currentTrack() == 2);
    // Out-of-range and null entries must NOT overwrite active playback state
    GbaAudio::playBgm(99, -1);
    GbaAudio::playBgm(1, -1);
    GBA_QA_CHECK(qa, GbaAudio::isPlaying() && GbaAudio::currentTrack() == 2);
    GbaAudio::pauseAll();
    GBA_QA_CHECK(qa, GbaAudio::isPaused());
    GbaAudio::resumeAll();
    GBA_QA_CHECK(qa, !GbaAudio::isPaused());
    GbaAudio::playSfx(5);
    GBA_QA_CHECK(qa, GbaAudio::lastSfxPlayed() == 5);
    GbaAudio::playSfx(99);
    GbaAudio::playSfx(1);
    GBA_QA_CHECK(qa, GbaAudio::lastSfxPlayed() == 5);
    GbaAudio::stopBgm();
    GBA_QA_CHECK(qa, !GbaAudio::isPlaying() && GbaAudio::currentTrack() == -1);
    GbaAudio::shutdown();
}

} // namespace gba_qa
