#include "gba_platform/GbaSave.hpp"

#include <cstring>

#if defined(GBA_TARGET)
#include "bn_span.h"
#include "bn_sram.h"
#endif

namespace gba_platform {

namespace {

constexpr uint8_t kMagic[4] = {'J', 'G', 'B', '1'};

#if defined(GBA_TARGET)
// Butano exposes exactly 32KB of battery SRAM (bn_hw_sram_constants.h) and emits the "SRAM_V113" save-type
// tag for emulators/flash carts automatically; the slot layout below must fit inside it.
static_assert(static_cast<size_t>(bn::sram::size()) == GbaSave::kTotalSramBytes, "SRAM size mismatch");
#endif
constexpr size_t kChunkBytes = 128;

#if !defined(GBA_TARGET)
std::array<uint8_t, GbaSave::kTotalSramBytes> g_hostSram{};
bool g_hostSramInit = false;

void ensureHostSram() {
    if (!g_hostSramInit) {
        g_hostSram.fill(0xFFu);
        g_hostSramInit = true;
    }
}
#endif

void rawSramRead(size_t offset, uint8_t* dst, size_t len) {
    if (!dst || len == 0 || offset > GbaSave::kTotalSramBytes || len > GbaSave::kTotalSramBytes - offset) {
        return;
    }
#if defined(GBA_TARGET)
    // bn::sram::read_span_offset takes a NON-const span& -> it must be a named lvalue, not a temporary.
    bn::span<uint8_t> dstSpan(dst, static_cast<int>(len));
    bn::sram::read_span_offset(dstSpan, static_cast<int>(offset));
#else
    ensureHostSram();
    std::memcpy(dst, g_hostSram.data() + offset, len);
#endif
}

void rawSramWrite(size_t offset, const uint8_t* src, size_t len) {
    if (!src || len == 0 || offset > GbaSave::kTotalSramBytes || len > GbaSave::kTotalSramBytes - offset) {
        return;
    }
#if defined(GBA_TARGET)
    const bn::span<const uint8_t> srcSpan(src, static_cast<int>(len));
    bn::sram::write_span_offset(srcSpan, static_cast<int>(offset));
#else
    ensureHostSram();
    std::memcpy(g_hostSram.data() + offset, src, len);
#endif
}

void writeU16Le(uint8_t* dst, uint16_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void writeU32Le(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

uint16_t readU16Le(const uint8_t* src) {
    return static_cast<uint16_t>(src[0]) | (static_cast<uint16_t>(src[1]) << 8);
}

uint32_t readU32Le(const uint8_t* src) {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

void buildCrcMetaBytes(uint16_t version, uint32_t payloadSize, uint8_t out6[6]) {
    writeU16Le(out6, version);
    writeU32Le(out6 + 2, payloadSize);
}

bool readAndValidateHeader(uint16_t slot, uint16_t expectedVersion, GbaSaveHeader& hdr) {
    if (slot >= GbaSave::kSlotCount) {
        return false;
    }
    const size_t base = static_cast<size_t>(slot) * GbaSave::kSlotStride;
    uint8_t rawHdr[GbaSave::kHeaderSize]{};
    rawSramRead(base, rawHdr, GbaSave::kHeaderSize);

    if (std::memcmp(rawHdr, kMagic, 4) != 0) {
        return false;
    }
    std::memcpy(hdr.magic, rawHdr, 4);
    hdr.version = readU16Le(rawHdr + 4);
    hdr.crc16 = readU16Le(rawHdr + 6);
    hdr.payloadSize = readU32Le(rawHdr + 8);
    hdr.crc32 = readU32Le(rawHdr + 12);

    if (hdr.version != expectedVersion || hdr.payloadSize > GbaSave::kMaxPayloadSize) {
        return false;
    }
    return true;
}

} // namespace

void GbaSave::init() {
#if !defined(GBA_TARGET)
    ensureHostSram();
#endif
}

void GbaSave::eraseAll() {
#if defined(GBA_TARGET)
    // 0xFF matches erased flash/SRAM and the host simulation (bn::sram::clear would write 0x00).
    bn::sram::set_bytes(0xFFu, static_cast<int>(kTotalSramBytes));
#else
    g_hostSram.fill(0xFFu);
    g_hostSramInit = true;
#endif
}

bool GbaSave::eraseSlot(uint16_t slot) {
    if (slot >= kSlotCount) {
        return false;
    }
    const size_t base = static_cast<size_t>(slot) * kSlotStride;
    uint8_t blank[kHeaderSize];
    std::memset(blank, 0xFF, sizeof(blank));
    rawSramWrite(base, blank, sizeof(blank));
    return true;
}

uint16_t GbaSave::crc16Update(uint16_t crc, const uint8_t* data, size_t len) {
    if (!data) {
        return crc;
    }
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            if ((crc & 0x8000u) != 0) {
                crc = static_cast<uint16_t>((crc << 1) ^ 0x1021u);
            } else {
                crc = static_cast<uint16_t>(crc << 1);
            }
        }
    }
    return crc;
}

uint16_t GbaSave::crc16Ccitt(const uint8_t* data, size_t len, uint16_t seed) {
    return crc16Update(seed, data, len);
}

uint32_t GbaSave::crc32Begin() {
    return 0xFFFFFFFFu;
}

uint32_t GbaSave::crc32Update(uint32_t state, const uint8_t* data, size_t len) {
    if (!data) {
        return state;
    }
    for (size_t i = 0; i < len; ++i) {
        state ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = (state & 1u) ? 0xEDB88320u : 0u;
            state = (state >> 1) ^ mask;
        }
    }
    return state;
}

uint32_t GbaSave::crc32Finish(uint32_t state) {
    return state ^ 0xFFFFFFFFu;
}

uint32_t GbaSave::crc32Ieee(const uint8_t* data, size_t len, uint32_t seed) {
    return crc32Finish(crc32Update(seed ^ 0xFFFFFFFFu, data, len));
}

bool GbaSave::saveSlot(uint16_t slot, const uint8_t* data, size_t size, uint16_t version) {
    if (slot >= kSlotCount || size > kMaxPayloadSize || (size > 0 && !data)) {
        return false;
    }
    const size_t base = static_cast<size_t>(slot) * kSlotStride;
    const uint32_t payloadSize = static_cast<uint32_t>(size);

    uint8_t meta[6]{};
    buildCrcMetaBytes(version, payloadSize, meta);

    uint16_t c16 = crc16Update(0xFFFFu, meta, sizeof(meta));
    uint32_t c32 = crc32Update(crc32Begin(), meta, sizeof(meta));
    if (size > 0) {
        c16 = crc16Update(c16, data, size);
        c32 = crc32Update(c32, data, size);
    }
    c32 = crc32Finish(c32);

    // Invalidate header magic before writing payload so interrupted writes never appear valid.
    uint8_t zeroMagic[4]{0, 0, 0, 0};
    rawSramWrite(base, zeroMagic, 4);

    if (size > 0) {
        rawSramWrite(base + kHeaderSize, data, size);
    }

    uint8_t rawHdr[kHeaderSize]{};
    std::memcpy(rawHdr, kMagic, 4);
    writeU16Le(rawHdr + 4, version);
    writeU16Le(rawHdr + 6, c16);
    writeU32Le(rawHdr + 8, payloadSize);
    writeU32Le(rawHdr + 12, c32);
    rawSramWrite(base, rawHdr, kHeaderSize);
    return true;
}

bool GbaSave::verifySlot(uint16_t slot, uint16_t expectedVersion, GbaSaveHeader* outHeader) {
    GbaSaveHeader hdr{};
    if (!readAndValidateHeader(slot, expectedVersion, hdr)) {
        return false;
    }

    uint8_t meta[6]{};
    buildCrcMetaBytes(hdr.version, hdr.payloadSize, meta);

    uint16_t c16 = crc16Update(0xFFFFu, meta, sizeof(meta));
    uint32_t c32 = crc32Update(crc32Begin(), meta, sizeof(meta));

    const size_t base = static_cast<size_t>(slot) * kSlotStride + kHeaderSize;
    uint8_t chunk[kChunkBytes]{};
    size_t rem = hdr.payloadSize;
    size_t off = 0;
    while (rem > 0) {
        const size_t n = rem < kChunkBytes ? rem : kChunkBytes;
        rawSramRead(base + off, chunk, n);
        c16 = crc16Update(c16, chunk, n);
        c32 = crc32Update(c32, chunk, n);
        off += n;
        rem -= n;
    }
    c32 = crc32Finish(c32);

    if (c16 != hdr.crc16 || c32 != hdr.crc32) {
        return false;
    }
    if (outHeader) {
        *outHeader = hdr;
    }
    return true;
}

bool GbaSave::loadSlot(uint16_t slot, uint8_t* outData, size_t maxOutSize, size_t& outSize,
                       uint16_t expectedVersion) {
    outSize = 0;
    GbaSaveHeader hdr{};
    if (!verifySlot(slot, expectedVersion, &hdr)) {
        return false;
    }
    if (hdr.payloadSize > maxOutSize || (hdr.payloadSize > 0 && !outData)) {
        return false;
    }
    if (hdr.payloadSize > 0) {
        const size_t base = static_cast<size_t>(slot) * kSlotStride + kHeaderSize;
        rawSramRead(base, outData, hdr.payloadSize);
    }
    outSize = hdr.payloadSize;
    return true;
}

bool GbaSave::hasRecord(int recordId) {
    if (recordId < 1 || recordId > static_cast<int>(kSlotCount)) {
        return false;
    }
    return verifySlot(static_cast<uint16_t>(recordId - 1));
}

bool GbaSave::saveRecord(int recordId, const uint8_t* data, size_t size) {
    if (recordId < 1 || recordId > static_cast<int>(kSlotCount)) {
        return false;
    }
    return saveSlot(static_cast<uint16_t>(recordId - 1), data, size);
}

bool GbaSave::loadRecord(int recordId, uint8_t* outData, size_t maxOutSize, size_t& outSize) {
    if (recordId < 1 || recordId > static_cast<int>(kSlotCount)) {
        outSize = 0;
        return false;
    }
    return loadSlot(static_cast<uint16_t>(recordId - 1), outData, maxOutSize, outSize);
}

#if !defined(GBA_TARGET)
void GbaSave::debugInjectCorruptByte(size_t sramOffset, uint8_t value) {
    ensureHostSram();
    if (sramOffset < kTotalSramBytes) {
        g_hostSram[sramOffset] = value;
    }
}

uint8_t GbaSave::debugReadByte(size_t sramOffset) {
    ensureHostSram();
    return sramOffset < kTotalSramBytes ? g_hostSram[sramOffset] : 0xFFu;
}
#endif

} // namespace gba_platform
