#include "gba_platform/GbaPlatform.hpp"

#include <cstring>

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

bool cstrEqual(const char* a, const char* b) {
    if (!a || !b) {
        return false;
    }
    return std::strcmp(a, b) == 0;
}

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
    return static_cast<int>((q12 * 100 + (gba_engine::FixedQ12::kOne >> 1)) / gba_engine::FixedQ12::kOne);
}

#if !defined(GBA_TARGET)
void GbaPlatform::setSimulatedCpuUsageQ12(int32_t usageQ12) {
    g_simulatedCpuQ12 = usageQ12;
}
#endif

void GbaPlatform::registerRomAssetTable(const RomAssetEntry* entries, size_t count) {
    g_assetTable = entries;
    g_assetCount = count;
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
        if (cstrEqual(entryNorm, normalized)) {
            outData = g_assetTable[i].data;
            outSize = g_assetTable[i].size;
            return outData != nullptr;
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
    size_t i = 0;
    size_t outLen = 0;
    while (i < byteLen && outLen < outCap) {
        const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        if (b0 < 0x80u) {
            out[outLen++] = static_cast<char16_t>(b0);
            ++i;
        } else if ((b0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= byteLen) {
                break;
            }
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            if ((b1 & 0xC0u) != 0x80u) {
                out[outLen++] = u'?';
                ++i;
                continue;
            }
            const uint32_t cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
            out[outLen++] = static_cast<char16_t>(cp);
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= byteLen) {
                break;
            }
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
                out[outLen++] = u'?';
                ++i;
                continue;
            }
            const uint32_t cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
            out[outLen++] = static_cast<char16_t>(cp);
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            if (i + 3 >= byteLen) {
                break;
            }
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(utf8[i + 3]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
                out[outLen++] = u'?';
                ++i;
                continue;
            }
            uint32_t cp = ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) |
                          ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
            cp -= 0x10000u;
            if (outLen + 1 < outCap) {
                out[outLen++] = static_cast<char16_t>(0xD800u + (cp >> 10));
                out[outLen++] = static_cast<char16_t>(0xDC00u + (cp & 0x3FFu));
            } else {
                break;
            }
            i += 4;
        } else {
            out[outLen++] = u'?';
            ++i;
        }
    }
    return outLen;
}

size_t GbaPlatform::utf8ToU16(const char* utf8, char16_t* out, size_t outCap) {
    if (!utf8) {
        return 0;
    }
    return utf8ToU16(utf8, std::strlen(utf8), out, outCap);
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
        const uint16_t ch = static_cast<uint16_t>(u16[i]);
        if (ch < 0x80u) {
            if (outLen + 1 >= outCap) break;
            out[outLen++] = static_cast<char>(ch);
        } else if (ch < 0x800u) {
            if (outLen + 2 >= outCap) break;
            out[outLen++] = static_cast<char>(0xC0u | (ch >> 6));
            out[outLen++] = static_cast<char>(0x80u | (ch & 0x3Fu));
        } else {
            if (outLen + 3 >= outCap) break;
            out[outLen++] = static_cast<char>(0xE0u | (ch >> 12));
            out[outLen++] = static_cast<char>(0x80u | ((ch >> 6) & 0x3Fu));
            out[outLen++] = static_cast<char>(0x80u | (ch & 0x3Fu));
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
