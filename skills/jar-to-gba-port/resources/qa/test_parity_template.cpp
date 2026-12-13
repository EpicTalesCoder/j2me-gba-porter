// Dual-Target Host C++20 1:1 Gameplay Parity QA Template (-DHOST_QA_TEST)
//
// Copy this file to `<project_dir>/qa/test_parity.cpp` and replace the sample
// constants, binary map blobs, state table, formulas, and save struct with the
// REAL values and headers from your ported game + PORT_AUDIT_MANIFEST.json.
//
// Compile & run on host (zero warnings, ASan + UBSan):
//   ./scripts/build_and_verify_gba.sh --host-tests <project_dir> qa/test_parity.cpp
// Or standalone:
//   g++ -std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Werror -Wpedantic -Wshadow
//       -fsanitize=address,undefined -DHOST_QA_TEST -Iresources -Isrc
//       qa/test_parity.cpp resources/gba_engine/*.cpp resources/gba_platform/*.cpp -o /tmp/test_parity && /tmp/test_parity

#include "qa/gba_qa_checks.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// ============================================================================
// 1. Playable Character Roster Parity (Rule R2)
// Replace with your game's real roster header & PORT_AUDIT_MANIFEST.json count.
// ============================================================================

constexpr int kExpectedCharacterCount = 2; // Must match playable_characters.exact_count in PORT_AUDIT_MANIFEST.json
constexpr int kPlayableCharacterCount = 2; // Mirror of game's real C++ count symbol

struct PlayableCharacterDef {
    int id = 0;
    const char* name = "";
    int16_t baseHp = 0;
    int16_t baseMp = 0;
    int16_t baseAtk = 0;
    int16_t baseDef = 0;
    int16_t moveSpeed = 0;
    uint16_t spriteSheetId = 0;
    uint16_t portraitId = 0;
};

constexpr std::array<PlayableCharacterDef, static_cast<size_t>(kPlayableCharacterCount)> kCharacterRoster = {{
    {0, "HeroA", 120, 40, 18, 12, 3, 10u, 100u},
    {1, "HeroB", 95, 75, 14, 9, 4, 11u, 101u},
}};

int stepCharacterCursor(int currentIdx, int delta) {
    if (kPlayableCharacterCount <= 0) {
        return 0;
    }
    int next = (currentIdx + delta) % kPlayableCharacterCount;
    if (next < 0) {
        next += kPlayableCharacterCount;
    }
    return next;
}

bool isValidCharacterId(int id) {
    return id >= 0 && id < kPlayableCharacterCount;
}

void testPlayableCharacterParity(gba_qa::QaRunner& qa) {
    static_assert(kPlayableCharacterCount == kExpectedCharacterCount,
                  "Playable character count must match PORT_AUDIT_MANIFEST.json exactly");
    GBA_QA_CHECK(qa, kPlayableCharacterCount == kExpectedCharacterCount);
    GBA_QA_CHECK(qa, static_cast<int>(kCharacterRoster.size()) == kExpectedCharacterCount);

    for (int i = 0; i < kExpectedCharacterCount; ++i) {
        const PlayableCharacterDef& c = kCharacterRoster[static_cast<size_t>(i)];
        GBA_QA_CHECK(qa, c.id == i);
        GBA_QA_CHECK(qa, c.name != nullptr && gba_engine::cstrLen(c.name) > 0);
        GBA_QA_CHECK(qa, c.baseHp > 0 && c.baseAtk > 0 && c.baseDef >= 0 && c.moveSpeed > 0);
        for (int j = i + 1; j < kExpectedCharacterCount; ++j) {
            GBA_QA_CHECK(qa, !gba_engine::cstrEquals(c.name, kCharacterRoster[static_cast<size_t>(j)].name));
            GBA_QA_CHECK(qa, c.id != kCharacterRoster[static_cast<size_t>(j)].id);
        }
    }

    // Starting stats golden assertions matching decompiled Java character constructor constants
    GBA_QA_CHECK(qa, kCharacterRoster[0].baseHp == 120 && kCharacterRoster[0].baseAtk == 18);
    GBA_QA_CHECK(qa, kCharacterRoster[1].baseHp == 95 && kCharacterRoster[1].baseMp == 75);

    // Cursor wrap bounds: strictly 0 .. kExpectedCharacterCount - 1 (never exposes an extra slot!)
    int cursor = 0;
    cursor = stepCharacterCursor(cursor, +1);
    GBA_QA_CHECK(qa, cursor == 1);
    cursor = stepCharacterCursor(cursor, +1);
    GBA_QA_CHECK(qa, cursor == 0); // wraps cleanly back to 0 when count == 2
    cursor = stepCharacterCursor(cursor, -1);
    GBA_QA_CHECK(qa, cursor == kExpectedCharacterCount - 1);
    cursor = stepCharacterCursor(cursor, -1);
    GBA_QA_CHECK(qa, cursor == 0);

    // Reject out-of-range / invented character IDs
    GBA_QA_CHECK(qa, isValidCharacterId(0));
    GBA_QA_CHECK(qa, isValidCharacterId(kExpectedCharacterCount - 1));
    GBA_QA_CHECK(qa, !isValidCharacterId(-1));
    GBA_QA_CHECK(qa, !isValidCharacterId(kExpectedCharacterCount));
    GBA_QA_CHECK(qa, !isValidCharacterId(99));
}

// ============================================================================
// 2. Binary Map / Level Parser Parity (Rule R3)
// Replace sample ROM blobs & ParsedMap with your real map loader + ROM assets.
// ============================================================================

constexpr int kExpectedMapCount = 2;
constexpr int kMaxMapWidth = 16;
constexpr int kMaxMapHeight = 16;
constexpr int kMaxMapTiles = kMaxMapWidth * kMaxMapHeight;
constexpr uint8_t kMaxValidTileId = 64u;
constexpr uint8_t kAllowedCollisionMask = 0x0Fu; // bits 0..3 only

struct MapSpawn {
    uint8_t entityType = 0;
    uint8_t tileX = 0;
    uint8_t tileY = 0;
};

struct MapWarp {
    uint8_t srcTileX = 0;
    uint8_t srcTileY = 0;
    uint8_t targetMapId = 0;
    uint8_t dstTileX = 0;
    uint8_t dstTileY = 0;
};

struct ParsedMap {
    int16_t width = 0;
    int16_t height = 0;
    uint8_t bgmId = 0;
    std::array<uint8_t, kMaxMapTiles> tiles{};
    std::array<uint8_t, kMaxMapTiles> collision{};
    std::array<MapSpawn, 8> spawns{};
    uint8_t spawnCount = 0;
    std::array<MapWarp, 8> warps{};
    uint8_t warpCount = 0;
};

struct ExpectedMapSpec {
    const char* assetPath;
    int16_t expectedWidth;
    int16_t expectedHeight;
    uint8_t expectedSpawns;
    uint8_t expectedWarps;
};

// Big-endian binary format mirroring Java DataInputStream map file:
//   int16 width, int16 height, uint8 bgmId,
//   uint8 tiles[width*height], uint8 collision[width*height],
//   uint8 spawnCount, MapSpawn[spawnCount],
//   uint8 warpCount,  MapWarp[warpCount]
constexpr uint8_t kMap0Bytes[] = {
    0x00, 0x04, 0x00, 0x03, // width=4, height=3
    0x01,                   // bgmId=1
    // 12 tile IDs (row-major)
    1, 1, 1, 1,
    1, 2, 2, 1,
    1, 2, 3, 1,
    // 12 collision flags (0=walkable, 1=solid, 2=warp)
    1, 1, 1, 1,
    1, 0, 0, 1,
    1, 0, 2, 1,
    // 1 spawn at (1, 1)
    0x01,
    0x05, 0x01, 0x01,
    // 1 warp at (2, 2) -> map 1 (1, 1)
    0x01,
    0x02, 0x02, 0x01, 0x01, 0x01
};

constexpr uint8_t kMap1Bytes[] = {
    0x00, 0x03, 0x00, 0x03, // width=3, height=3
    0x02,                   // bgmId=2
    // 9 tile IDs
    4, 4, 4,
    4, 5, 4,
    4, 4, 4,
    // 9 collision flags
    1, 1, 1,
    1, 0, 1,
    1, 1, 1,
    // 1 spawn at (1, 1)
    0x01,
    0x06, 0x01, 0x01,
    // 1 return warp at (1, 1) -> map 0 (1, 2)
    0x01,
    0x01, 0x01, 0x00, 0x01, 0x02
};

constexpr std::array<gba_platform::RomAssetEntry, kExpectedMapCount> kMapRomAssets = {{
    {"/data/map0.bin", kMap0Bytes, sizeof(kMap0Bytes)},
    {"/data/map1.bin", kMap1Bytes, sizeof(kMap1Bytes)},
}};

constexpr std::array<ExpectedMapSpec, kExpectedMapCount> kExpectedMaps = {{
    {"data/map0.bin", 4, 3, 1u, 1u},
    {"data/map1.bin", 3, 3, 1u, 1u},
}};

bool parseBinaryMap(const uint8_t* raw, size_t rawSize, ParsedMap& out, size_t& unreadTrailingBytes) {
    out = ParsedMap{};
    unreadTrailingBytes = rawSize;
    if (!raw || rawSize < 7) {
        return false;
    }

    gba_engine::ByteReader r(raw, rawSize);
    out.width = r.readShort();
    out.height = r.readShort();
    out.bgmId = r.readUByte();
    if (out.width <= 0 || out.height <= 0 || out.width > kMaxMapWidth || out.height > kMaxMapHeight) {
        return false;
    }

    const size_t tileCount = static_cast<size_t>(out.width) * static_cast<size_t>(out.height);
    if (r.remaining() < tileCount * 2 + 2) {
        return false;
    }
    for (size_t i = 0; i < tileCount; ++i) {
        out.tiles[i] = r.readUByte();
    }
    for (size_t i = 0; i < tileCount; ++i) {
        out.collision[i] = r.readUByte();
    }

    out.spawnCount = r.readUByte();
    if (out.spawnCount > out.spawns.size() || r.remaining() < static_cast<size_t>(out.spawnCount) * 3 + 1) {
        return false;
    }
    for (uint8_t i = 0; i < out.spawnCount; ++i) {
        out.spawns[i].entityType = r.readUByte();
        out.spawns[i].tileX = r.readUByte();
        out.spawns[i].tileY = r.readUByte();
    }

    out.warpCount = r.readUByte();
    if (out.warpCount > out.warps.size() || r.remaining() < static_cast<size_t>(out.warpCount) * 5) {
        return false;
    }
    for (uint8_t i = 0; i < out.warpCount; ++i) {
        out.warps[i].srcTileX = r.readUByte();
        out.warps[i].srcTileY = r.readUByte();
        out.warps[i].targetMapId = r.readUByte();
        out.warps[i].dstTileX = r.readUByte();
        out.warps[i].dstTileY = r.readUByte();
    }

    unreadTrailingBytes = r.remaining();
    return r.eof();
}

void testAllMapsParity(gba_qa::QaRunner& qa) {
    gba_platform::GbaPlatform::registerRomAssetTable(kMapRomAssets.data(), kMapRomAssets.size());

    std::array<ParsedMap, kExpectedMapCount> parsedMaps{};
    for (int mapId = 0; mapId < kExpectedMapCount; ++mapId) {
        const ExpectedMapSpec& spec = kExpectedMaps[static_cast<size_t>(mapId)];
        const uint8_t* ptr = nullptr;
        size_t size = 0;
        GBA_QA_CHECK(qa, gba_platform::GbaPlatform::findRomAsset(spec.assetPath, ptr, size));
        GBA_QA_CHECK(qa, ptr != nullptr && size > 0);

        size_t trailing = 999u;
        ParsedMap& map = parsedMaps[static_cast<size_t>(mapId)];
        GBA_QA_CHECK(qa, parseBinaryMap(ptr, size, map, trailing));
        GBA_QA_CHECK(qa, trailing == 0u); // Zero unread trailing garbage bytes
        GBA_QA_CHECK(qa, map.width == spec.expectedWidth && map.height == spec.expectedHeight);
        GBA_QA_CHECK(qa, map.spawnCount == spec.expectedSpawns);
        GBA_QA_CHECK(qa, map.warpCount == spec.expectedWarps);

        const size_t tileCount = static_cast<size_t>(map.width) * static_cast<size_t>(map.height);
        for (size_t i = 0; i < tileCount; ++i) {
            GBA_QA_CHECK(qa, map.tiles[i] < kMaxValidTileId);
            GBA_QA_CHECK(qa, (map.collision[i] & static_cast<uint8_t>(~kAllowedCollisionMask)) == 0u);
        }

        // Verify every spawn is inside map bounds and not stuck inside a solid wall
        for (uint8_t s = 0; s < map.spawnCount; ++s) {
            const MapSpawn& sp = map.spawns[s];
            GBA_QA_CHECK(qa, static_cast<int>(sp.tileX) < map.width && static_cast<int>(sp.tileY) < map.height);
            const size_t idx = static_cast<size_t>(sp.tileY) * static_cast<size_t>(map.width) + sp.tileX;
            GBA_QA_CHECK(qa, (map.collision[idx] & 0x01u) == 0u);
        }
    }

    // Second pass: verify every warp source & destination coordinate resolves to a valid target map
    for (int mapId = 0; mapId < kExpectedMapCount; ++mapId) {
        const ParsedMap& src = parsedMaps[static_cast<size_t>(mapId)];
        for (uint8_t w = 0; w < src.warpCount; ++w) {
            const MapWarp& warp = src.warps[w];
            GBA_QA_CHECK(qa, static_cast<int>(warp.srcTileX) < src.width &&
                             static_cast<int>(warp.srcTileY) < src.height);
            GBA_QA_CHECK(qa, static_cast<int>(warp.targetMapId) < kExpectedMapCount);
            if (static_cast<int>(warp.targetMapId) < kExpectedMapCount) {
                const ParsedMap& dst = parsedMaps[warp.targetMapId];
                GBA_QA_CHECK(qa, static_cast<int>(warp.dstTileX) < dst.width &&
                                 static_cast<int>(warp.dstTileY) < dst.height);
            }
        }
    }

    // Negative camera scroll tile division parity (Java `x >> 4` vs C++ floorDiv16)
    GBA_QA_CHECK(qa, gba_engine::floorDiv16(-1) == -1);
    GBA_QA_CHECK(qa, gba_engine::floorDiv16(-16) == -1);
    GBA_QA_CHECK(qa, gba_engine::floorDiv16(-17) == -2);
}

// ============================================================================
// 3. Game State Machine Parity (Rule R4)
// Replace GameState and isLegalTransition() with your game's real state enum.
// ============================================================================

enum class GameState : uint8_t {
    Title = 0,
    CharSelect,
    Gameplay,
    Pause,
    Dialog,
    Battle,
    GameOver,
    Count
};

bool isLegalTransition(GameState from, GameState to) {
    switch (from) {
        case GameState::Title:
            return to == GameState::CharSelect || to == GameState::Gameplay;
        case GameState::CharSelect:
            return to == GameState::Title || to == GameState::Gameplay;
        case GameState::Gameplay:
            return to == GameState::Pause || to == GameState::Dialog ||
                   to == GameState::Battle || to == GameState::GameOver ||
                   to == GameState::Title;
        case GameState::Pause:
            return to == GameState::Gameplay || to == GameState::Title;
        case GameState::Dialog:
            return to == GameState::Gameplay || to == GameState::Battle;
        case GameState::Battle:
            return to == GameState::Gameplay || to == GameState::GameOver;
        case GameState::GameOver:
            return to == GameState::Title;
        case GameState::Count:
        default:
            return false;
    }
}

struct StateMachineHarness {
    GameState current = GameState::Title;
    bool interpValid = true;
    int exitCount = 0;
    int enterCount = 0;
    int stateTimer = 0;

    bool transitionTo(GameState next) {
        if (!isLegalTransition(current, next)) {
            return false;
        }
        // onExit(current): release state-local overlays/timers
        ++exitCount;

        // Mandatory GBA hygiene on every state switch: flush stale keys, close Quick-Wheel, snap camera
        gba_platform::GbaInput::clearEventQueue();
        gba_platform::GbaInput::quickWheel().reset();
        interpValid = false;
        stateTimer = 0;

        current = next;
        // onEnter(next)
        ++enterCount;
        return true;
    }
};

void testStateMachineParity(gba_qa::QaRunner& qa) {
    gba_platform::GbaInput::init();
    StateMachineHarness sm{};

    // Inject active input + open Quick-Wheel to confirm transitionTo() cleans them up
    gba_platform::RawGbaButtons held{};
    held.a = true;
    held.l = true;
    held.right = true;
    gba_platform::GbaInput::update(held);
    GBA_QA_CHECK(qa, gba_platform::GbaInput::isQuickWheelOpen());
    GBA_QA_CHECK(qa, gba_platform::GbaInput::queuedEventCount() > 0u);

    // Legal transition path covering every state in the enum
    struct Step {
        GameState from;
        GameState to;
    };
    constexpr std::array<Step, 10> kLegalWalk = {{
        {GameState::Title, GameState::CharSelect},
        {GameState::CharSelect, GameState::Title},
        {GameState::Title, GameState::CharSelect},
        {GameState::CharSelect, GameState::Gameplay},
        {GameState::Gameplay, GameState::Pause},
        {GameState::Pause, GameState::Gameplay},
        {GameState::Gameplay, GameState::Dialog},
        {GameState::Dialog, GameState::Battle},
        {GameState::Battle, GameState::GameOver},
        {GameState::GameOver, GameState::Title},
    }};

    for (const Step& step : kLegalWalk) {
        GBA_QA_CHECK(qa, sm.current == step.from);
        sm.interpValid = true;
        sm.stateTimer = 42;
        GBA_QA_CHECK(qa, sm.transitionTo(step.to));
        GBA_QA_CHECK(qa, sm.current == step.to);
        GBA_QA_CHECK(qa, !sm.interpValid);
        GBA_QA_CHECK(qa, sm.stateTimer == 0);
        GBA_QA_CHECK(qa, !gba_platform::GbaInput::isQuickWheelOpen());
        GBA_QA_CHECK(qa, gba_platform::GbaInput::queuedEventCount() == 0u);
    }
    GBA_QA_CHECK(qa, sm.exitCount == static_cast<int>(kLegalWalk.size()));
    GBA_QA_CHECK(qa, sm.enterCount == static_cast<int>(kLegalWalk.size()));

    // Illegal transitions must be rejected without mutating state or running hooks
    const int exitsBefore = sm.exitCount;
    const int entersBefore = sm.enterCount;
    GBA_QA_CHECK(qa, sm.current == GameState::Title);
    GBA_QA_CHECK(qa, !sm.transitionTo(GameState::Battle));
    GBA_QA_CHECK(qa, !sm.transitionTo(GameState::Pause));
    GBA_QA_CHECK(qa, !sm.transitionTo(GameState::GameOver));
    GBA_QA_CHECK(qa, sm.current == GameState::Title);
    GBA_QA_CHECK(qa, sm.exitCount == exitsBefore && sm.enterCount == entersBefore);

    gba_platform::GbaInput::update(gba_platform::RawGbaButtons{});
}

// ============================================================================
// 4. Formula, Physics & RNG Golden Vectors (Rule R5)
// Replace with direct calls into your ported game's combat/EXP/physics logic.
// ============================================================================

int32_t computeDamageJavaOrder(int32_t atk, int32_t def, bool critical) {
    // Exact Java integer truncation order:
    //   int base = (atk * 100) / (100 + def);
    //   if (critical) base = (base * 3) / 2;
    //   return Math.max(1, base);
    const int32_t denom = 100 + (def > 0 ? def : 0);
    int32_t dmg = (atk * 100) / denom;
    if (critical) {
        dmg = (dmg * 3) / 2;
    }
    return dmg < 1 ? 1 : dmg;
}

int32_t expRequiredForNextLevel(int32_t level) {
    // Example Java quadratic integer curve: 50 * level * level + 50 * level
    if (level < 1) {
        return 100;
    }
    return (50 * level * level) + (50 * level);
}

class JavaRandomParity {
public:
    explicit JavaRandomParity(int64_t seed)
        : state_((static_cast<uint64_t>(seed) ^ 0x5DEECE66DULL) & kMask) {}

    int32_t nextBits(int bits) {
        state_ = (state_ * 0x5DEECE66DULL + 0xBULL) & kMask;
        return static_cast<int32_t>(state_ >> (48 - bits));
    }

    int32_t nextInt(int32_t bound) {
        if (bound <= 0) {
            return 0;
        }
        if ((bound & -bound) == bound) {
            return static_cast<int32_t>((static_cast<int64_t>(bound) * static_cast<int64_t>(nextBits(31))) >> 31);
        }
        int32_t bits = 0;
        int32_t val = 0;
        do {
            bits = nextBits(31);
            val = bits % bound;
        } while (bits - val + (bound - 1) < 0);
        return val;
    }

private:
    static constexpr uint64_t kMask = (1ULL << 48) - 1ULL;
    uint64_t state_ = 0;
};

void testFormulaGoldenVectors(gba_qa::QaRunner& qa) {
    // Damage truncation order golden vectors
    GBA_QA_CHECK(qa, computeDamageJavaOrder(25, 25, false) == 20);  // 2500 / 125 = 20
    GBA_QA_CHECK(qa, computeDamageJavaOrder(25, 30, false) == 19);  // 2500 / 130 = 19 (truncated)
    GBA_QA_CHECK(qa, computeDamageJavaOrder(25, 30, true) == 28);   // (19 * 3) / 2 = 28, NOT (2500*3)/(130*2)=28.84
    GBA_QA_CHECK(qa, computeDamageJavaOrder(1, 500, false) == 1);   // minimum damage clamp

    // EXP progression golden vectors
    GBA_QA_CHECK(qa, expRequiredForNextLevel(1) == 100);
    GBA_QA_CHECK(qa, expRequiredForNextLevel(2) == 300);
    GBA_QA_CHECK(qa, expRequiredForNextLevel(5) == 1500);
    GBA_QA_CHECK(qa, expRequiredForNextLevel(10) == 5500);

    // Fixed-point Q12 physics (zero float/double): y += vy; vy += gravity
    using gba_engine::FixedQ12;
    FixedQ12 posY = FixedQ12::fromInt(100);
    FixedQ12 velY = FixedQ12::fromRatio(-5, 2);   // -2.5 px/tick jump impulse
    const FixedQ12 gravity = FixedQ12::fromRatio(1, 2); // +0.5 px/tick^2
    for (int tick = 0; tick < 6; ++tick) {
        posY += velY;
        velY += gravity;
    }
    // Tick deltas: -2.5, -2.0, -1.5, -1.0, -0.5, 0.0 -> total = -7.5 -> 92.5 -> floor 92
    GBA_QA_CHECK(qa, posY.floorInt() == 92);
    GBA_QA_CHECK(qa, velY == FixedQ12::fromRatio(1, 2));

    // java.util.Random(12345L) exact known output sequence
    JavaRandomParity rng(12345LL);
    GBA_QA_CHECK(qa, rng.nextInt(100) == 51);
    GBA_QA_CHECK(qa, rng.nextInt(100) == 80);
    GBA_QA_CHECK(qa, rng.nextInt(100) == 41);
    GBA_QA_CHECK(qa, rng.nextInt(100) == 28);
}

// ============================================================================
// 5. Save / Load Round-Trip & SRAM Corruption Parity (Rule R7)
// Replace GameSaveRecord with your game's real RecordStore schema.
// ============================================================================

struct GameSaveRecord {
    uint8_t selectedCharId = 0;
    uint8_t mapId = 0;
    int16_t playerX = 0;
    int16_t playerY = 0;
    int16_t hp = 0;
    int16_t mp = 0;
    uint16_t level = 1;
    int32_t exp = 0;
    int32_t gold = 0;
    uint32_t questFlags = 0;
    std::array<uint8_t, 6> inventoryCounts{};
    gba_engine::FixedU16String<16> heroName{};
};

bool serializeSaveRecord(const GameSaveRecord& in, uint8_t* outBuf, size_t outCap, size_t& outSize) {
    gba_engine::ByteWriterView w(outBuf, outCap);
    w.writeUByte(in.selectedCharId);
    w.writeUByte(in.mapId);
    w.writeShort(in.playerX);
    w.writeShort(in.playerY);
    w.writeShort(in.hp);
    w.writeShort(in.mp);
    w.writeShort(static_cast<int16_t>(in.level));
    w.writeInt(in.exp);
    w.writeInt(in.gold);
    w.writeInt(static_cast<int32_t>(in.questFlags));
    for (uint8_t count : in.inventoryCounts) {
        w.writeUByte(count);
    }
    w.writeUTF(in.heroName.data(), in.heroName.size());
    outSize = w.size();
    return !w.overflow();
}

bool deserializeSaveRecord(const uint8_t* buf, size_t size, GameSaveRecord& out) {
    gba_engine::ByteReader r(buf, size);
    GameSaveRecord tmp{};
    tmp.selectedCharId = r.readUByte();
    tmp.mapId = r.readUByte();
    tmp.playerX = r.readShort();
    tmp.playerY = r.readShort();
    tmp.hp = r.readShort();
    tmp.mp = r.readShort();
    tmp.level = r.readUShort();
    tmp.exp = r.readInt();
    tmp.gold = r.readInt();
    tmp.questFlags = static_cast<uint32_t>(r.readInt());
    for (uint8_t& count : tmp.inventoryCounts) {
        count = r.readUByte();
    }
    tmp.heroName = r.readUTF<16>();
    if (!r.eof()) {
        return false;
    }
    out = tmp;
    return true;
}

void testSaveRoundTripParity(gba_qa::QaRunner& qa) {
    using gba_platform::GbaSave;

    GbaSave::init();
    GbaSave::eraseAll();

    GameSaveRecord orig{};
    orig.selectedCharId = 1u;
    orig.mapId = 1u;
    orig.playerX = 144;
    orig.playerY = -32;
    orig.hp = 88;
    orig.mp = 62;
    orig.level = 7u;
    orig.exp = 4321;
    orig.gold = 99999;
    orig.questFlags = 0xA5C3001Fu;
    orig.inventoryCounts = {3u, 1u, 0u, 12u, 5u, 2u};
    const char16_t vnName[] = {u'A', u'n', u'h', u' ', u'H', u'\u00F9', u'n', u'g'}; // "Anh Hùng"
    for (char16_t ch : vnName) {
        GBA_QA_CHECK(qa, orig.heroName.pushBack(ch));
    }

    std::array<uint8_t, 128> encoded{};
    size_t encodedSize = 0;
    GBA_QA_CHECK(qa, serializeSaveRecord(orig, encoded.data(), encoded.size(), encodedSize));
    GBA_QA_CHECK(qa, encodedSize > 0u && encodedSize <= GbaSave::kMaxPayloadSize);
    GBA_QA_CHECK(qa, GbaSave::saveRecord(1, encoded.data(), encodedSize));
    GBA_QA_CHECK(qa, GbaSave::hasRecord(1));

    std::array<uint8_t, 128> decodedBuf{};
    size_t loadedSize = 0;
    GBA_QA_CHECK(qa, GbaSave::loadRecord(1, decodedBuf.data(), decodedBuf.size(), loadedSize));
    GBA_QA_CHECK(qa, loadedSize == encodedSize);

    GameSaveRecord loaded{};
    GBA_QA_CHECK(qa, deserializeSaveRecord(decodedBuf.data(), loadedSize, loaded));
    GBA_QA_CHECK(qa, loaded.selectedCharId == orig.selectedCharId);
    GBA_QA_CHECK(qa, loaded.mapId == orig.mapId);
    GBA_QA_CHECK(qa, loaded.playerX == orig.playerX && loaded.playerY == orig.playerY);
    GBA_QA_CHECK(qa, loaded.hp == orig.hp && loaded.mp == orig.mp);
    GBA_QA_CHECK(qa, loaded.level == orig.level && loaded.exp == orig.exp && loaded.gold == orig.gold);
    GBA_QA_CHECK(qa, loaded.questFlags == orig.questFlags);
    GBA_QA_CHECK(qa, loaded.inventoryCounts == orig.inventoryCounts);
    GBA_QA_CHECK(qa, loaded.heroName.size() == orig.heroName.size());
    for (size_t i = 0; i < orig.heroName.size(); ++i) {
        GBA_QA_CHECK(qa, loaded.heroName[i] == orig.heroName[i]);
    }

#if !defined(GBA_TARGET)
    // Flip a single bit in SRAM payload -> CRC16 + CRC32 MUST reject the corrupt slot
    const size_t corruptOffset = GbaSave::kHeaderSize + 4u;
    const uint8_t origByte = GbaSave::debugReadByte(corruptOffset);
    GbaSave::debugInjectCorruptByte(corruptOffset, static_cast<uint8_t>(origByte ^ 0x01u));
    GBA_QA_CHECK(qa, !GbaSave::verifySlot(0));
    std::array<uint8_t, 128> corruptOut{};
    corruptOut.fill(0xCCu);
    size_t corruptSize = 0;
    GBA_QA_CHECK(qa, !GbaSave::loadRecord(1, corruptOut.data(), corruptOut.size(), corruptSize));
    GBA_QA_CHECK(qa, corruptOut[0] == 0xCCu); // caller buffer preserved on CRC failure

    // Restore flipped bit -> slot validates cleanly again
    GbaSave::debugInjectCorruptByte(corruptOffset, origByte);
    GBA_QA_CHECK(qa, GbaSave::verifySlot(0));
#endif
}

} // namespace

int main() {
    gba_qa::QaRunner qa;

    testPlayableCharacterParity(qa);
    testAllMapsParity(qa);
    testStateMachineParity(qa);
    testFormulaGoldenVectors(qa);
    testSaveRoundTripParity(qa);

    std::printf("GBA 1:1 Parity QA Results: %d passed, %d failed\n", qa.passed, qa.failed);
    return qa.failed == 0 ? 0 : 1;
}
