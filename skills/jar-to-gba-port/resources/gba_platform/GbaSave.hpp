#pragma once

#include "gba_engine/GbaTypes.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace gba_platform {

struct GbaSaveHeader {
    char magic[4] = {'J', 'G', 'B', '1'};
    uint16_t version = 1;
    uint16_t crc16 = 0;
    uint32_t payloadSize = 0;
    uint32_t crc32 = 0;
};

class GbaSave {
public:
    static constexpr size_t kTotalSramBytes = gba_limits::kSramBytes; // 32KB
    static constexpr size_t kSlotCount = 4;
    static constexpr size_t kSlotStride = kTotalSramBytes / kSlotCount; // 8192 bytes/slot
    static constexpr size_t kHeaderSize = 16;
    static constexpr size_t kMaxPayloadSize = kSlotStride - kHeaderSize; // 8176 bytes
    static constexpr uint16_t kFormatVersion = 1;

    static void init();
    static void eraseAll();
    static bool eraseSlot(uint16_t slot);

    static bool saveSlot(uint16_t slot, const uint8_t* data, size_t size, uint16_t version = kFormatVersion);
    static bool loadSlot(uint16_t slot, uint8_t* outData, size_t maxOutSize, size_t& outSize,
                         uint16_t expectedVersion = kFormatVersion);
    static bool verifySlot(uint16_t slot, uint16_t expectedVersion = kFormatVersion, GbaSaveHeader* outHeader = nullptr);

    // Thin J2ME RecordStore-like slot API (recordId 1..4 -> slot 0..3)
    static bool hasRecord(int recordId);
    static bool saveRecord(int recordId, const uint8_t* data, size_t size);
    static bool loadRecord(int recordId, uint8_t* outData, size_t maxOutSize, size_t& outSize);

    // Integrity checksums (public for QA verification)
    static uint16_t crc16Ccitt(const uint8_t* data, size_t len, uint16_t seed = 0xFFFFu);
    static uint32_t crc32Ieee(const uint8_t* data, size_t len, uint32_t seed = 0u);

    // Streaming checksum updates
    static uint16_t crc16Update(uint16_t crc, const uint8_t* data, size_t len);
    static uint32_t crc32Begin();
    static uint32_t crc32Update(uint32_t state, const uint8_t* data, size_t len);
    static uint32_t crc32Finish(uint32_t state);

#if !defined(GBA_TARGET)
    /// Host QA test helpers to inspect or corrupt simulated 32KB SRAM bytes.
    static void debugInjectCorruptByte(size_t sramOffset, uint8_t value);
    static uint8_t debugReadByte(size_t sramOffset);
#endif
};

} // namespace gba_platform
