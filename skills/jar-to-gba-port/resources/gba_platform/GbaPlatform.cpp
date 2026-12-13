#include "gba_platform/GbaPlatform.hpp"

#if defined(GBA_TARGET)
#include "bn_core.h"
#endif

namespace gba_platform {

namespace {

bool g_initialized = false;
uint32_t g_frameCount = 0;
uint64_t g_gameTicksMs = 1000ULL;
uint64_t g_uiTicksMs = 1000ULL;
const RomAssetEntry* g_assetTable = nullptr;
size_t g_assetCount = 0;
int32_t g_simulatedCpuQ12 = 0;

} // namespace

bool GbaPlatform::init(const char* appSlug) {
    (void)appSlug;
#if defined(GBA_TARGET)
    bn::core::init();
#endif
    g_initialized = true;
    g_frameCount = 0;
    g_gameTicksMs = 1000ULL;
    g_uiTicksMs = 1000ULL;
    g_simulatedCpuQ12 = 0;
    return true;
}

void GbaPlatform::shutdown() {
    g_initialized = false;
}

bool GbaPlatform::isInitialized() {
    return g_initialized;
}

void GbaPlatform::beginFrame() {
    // Reserved for per-frame platform hooks before gameplay tick.
}

void GbaPlatform::endFrame() {
#if defined(GBA_TARGET)
    bn::core::update();
#endif
    ++g_frameCount;
}

uint32_t GbaPlatform::frameCount() {
    return g_frameCount;
}

uint64_t GbaPlatform::getTicksMs() {
    // GBA VBlank runs at ~59.7275 Hz; 60 Hz frame step keeps deterministic host/target pacing.
    return (static_cast<uint64_t>(g_frameCount) * 1000ULL) / 60ULL;
}

uint64_t GbaPlatform::getGameTicksMs() {
    return g_gameTicksMs;
}

void GbaPlatform::advanceGameTicksMs(uint64_t deltaMs) {
    g_gameTicksMs += deltaMs;
}

void GbaPlatform::resetGameTicksMs(uint64_t valueMs) {
    g_gameTicksMs = valueMs;
}

uint64_t GbaPlatform::getUiTicksMs() {
    return g_uiTicksMs;
}

void GbaPlatform::advanceUiTicksMs(uint64_t deltaMs) {
    g_uiTicksMs += deltaMs;
}

void GbaPlatform::resetUiTicksMs(uint64_t valueMs) {
    g_uiTicksMs = valueMs;
}

int32_t GbaPlatform::lastCpuUsageQ12() {
#if defined(GBA_TARGET)
    return bn::core::last_cpu_usage().data();
#else
    return g_simulatedCpuQ12;
#endif
}

int GbaPlatform::lastCpuUsagePercent() {
    const int64_t q12 = static_cast<int64_t>(lastCpuUsageQ12());
    if (q12 <= 0) {
        return 0;
    }
    return static_cast<int>((q12 * 100 + (gba_engine::FixedQ12::kOne >> 1)) / gba_engine::FixedQ12::kOne);
}

#if !defined(GBA_TARGET)
void GbaPlatform::setSimulatedCpuUsageQ12(int32_t usageQ12) {
    g_simulatedCpuQ12 = usageQ12;
}
#endif

void GbaPlatform::registerRomAssetTable(const RomAssetEntry* entries, size_t count) {
    g_assetTable = entries;
    g_assetCount = entries ? count : 0;
}

bool GbaPlatform::findRomAsset(const char* path, const uint8_t*& outData, size_t& outSize) {
    outData = nullptr;
    outSize = 0;
    if (!path || !g_assetTable) {
        return false;
    }
    const char* normalized = (path[0] == '/') ? (path + 1) : path;
    for (size_t i = 0; i < g_assetCount; ++i) {
        const char* entryPath = g_assetTable[i].path;
        if (!entryPath) {
            continue;
        }
        const char* entryNorm = (entryPath[0] == '/') ? (entryPath + 1) : entryPath;
        if (gba_engine::cstrEquals(entryNorm, normalized)) {
            if (!g_assetTable[i].data) {
                return false;
            }
            outData = g_assetTable[i].data;
            outSize = g_assetTable[i].size;
            return true;
        }
    }
    return false;
}

size_t GbaPlatform::romAssetCount() {
    return g_assetCount;
}

size_t GbaPlatform::utf8ToU16(const char* utf8, size_t byteLen, char16_t* out, size_t outCap) {
    if (!utf8 || !out || outCap == 0) {
        return 0;
    }
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(utf8);
    size_t i = 0;
    size_t outLen = 0;
    while (i < byteLen && outLen < outCap) {
        const uint32_t cp = gba_engine::decodeUtf8Codepoint(bytes, byteLen, i);
        if (cp == gba_engine::kUtf8Invalid) {
            // Overlong, surrogate, > U+10FFFF, stray continuation or truncated sequence -> one U+FFFD.
            out[outLen++] = gba_engine::kUnicodeReplacementChar;
        } else if (cp < 0x10000u) {
            out[outLen++] = static_cast<char16_t>(cp);
        } else {
            if (outCap - outLen < 2) {
                break; // never split a surrogate pair across the output boundary
            }
            const uint32_t v = cp - 0x10000u;
            out[outLen++] = static_cast<char16_t>(0xD800u + (v >> 10));
            out[outLen++] = static_cast<char16_t>(0xDC00u + (v & 0x3FFu));
        }
    }
    return outLen;
}

size_t GbaPlatform::utf8ToU16(const char* utf8, char16_t* out, size_t outCap) {
    if (!utf8) {
        return 0;
    }
    return utf8ToU16(utf8, gba_engine::cstrLen(utf8), out, outCap);
}

size_t GbaPlatform::u16ToUtf8(const char16_t* u16, size_t u16Len, char* out, size_t outCap) {
    if (!out || outCap == 0) {
        return 0;
    }
    if (!u16 || u16Len == 0) {
        out[0] = '\0';
        return 0;
    }
    size_t outLen = 0;
    for (size_t i = 0; i < u16Len; ++i) {
        uint32_t cp = u16[i];
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1 < u16Len &&
            u16[i + 1] >= 0xDC00u && u16[i + 1] <= 0xDFFFu) {
            // Valid surrogate pair -> one 4-byte UTF-8 sequence (not CESU-8).
            cp = 0x10000u + ((cp - 0xD800u) << 10) + (static_cast<uint32_t>(u16[i + 1]) - 0xDC00u);
            if (outCap - outLen <= 4) break;
            out[outLen++] = static_cast<char>(0xF0u | (cp >> 18));
            out[outLen++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            out[outLen++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out[outLen++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            ++i;
            continue;
        }
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            cp = gba_engine::kUnicodeReplacementChar; // lone surrogate is not encodable in UTF-8
        }
        if (cp < 0x80u) {
            if (outCap - outLen <= 1) break;
            out[outLen++] = static_cast<char>(cp);
        } else if (cp < 0x800u) {
            if (outCap - outLen <= 2) break;
            out[outLen++] = static_cast<char>(0xC0u | (cp >> 6));
            out[outLen++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else {
            if (outCap - outLen <= 3) break;
            out[outLen++] = static_cast<char>(0xE0u | (cp >> 12));
            out[outLen++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out[outLen++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    out[outLen] = '\0';
    return outLen;
}

size_t GbaPlatform::utf16beToU16(const uint8_t* data, size_t byteLen, char16_t* out, size_t outCap) {
    if (!data || !out || outCap == 0) {
        return 0;
    }
    size_t outLen = 0;
    for (size_t i = 0; i + 1 < byteLen && outLen < outCap; i += 2) {
        out[outLen++] = static_cast<char16_t>((static_cast<uint16_t>(data[i]) << 8) | data[i + 1]);
    }
    return outLen;
}

size_t GbaPlatform::modifiedUtf8ToU16(const uint8_t* data, size_t byteLen, char16_t* out, size_t outCap) {
    return gba_engine::decodeModifiedUtf8(data, byteLen, out, outCap);
}

} // namespace gba_platform
