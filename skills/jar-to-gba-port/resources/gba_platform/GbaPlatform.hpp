#pragma once

#include "gba_engine/GbaTypes.hpp"
#include <cstddef>
#include <cstdint>

namespace gba_platform {

struct RomAssetEntry {
    const char* path = nullptr;
    const uint8_t* data = nullptr;
    uint32_t size = 0;
};

class GbaPlatform {
public:
    static bool init(const char* appSlug = "j2me_gba_port");
    static void shutdown();

    static bool isInitialized();

    static void beginFrame();
    static void endFrame();

    static uint32_t frameCount();
    static uint64_t getTicksMs();

    static uint64_t getGameTicksMs();
    static void advanceGameTicksMs(uint64_t deltaMs);
    static void resetGameTicksMs(uint64_t valueMs = 1000ULL);

    static uint64_t getUiTicksMs();
    static void advanceUiTicksMs(uint64_t deltaMs);
    static void resetUiTicksMs(uint64_t valueMs = 1000ULL);

    /// Returns Butano `bn::core::last_cpu_usage()` scaled as Q12 (4096 == 100%).
    static int32_t lastCpuUsageQ12();
    static int lastCpuUsagePercent();
#if !defined(GBA_TARGET)
    static void setSimulatedCpuUsageQ12(int32_t usageQ12);
#endif

    // Zero-allocation ROM embedded resource table lookup (replaces filesystem readRomfsFile)
    static void registerRomAssetTable(const RomAssetEntry* entries, size_t count);
    static bool findRomAsset(const char* path, const uint8_t*& outData, size_t& outSize);
    static size_t romAssetCount();

    // Zero-allocation Unicode helpers (UTF-8 <-> UTF-16 & Java Modified UTF-8)
    static size_t utf8ToU16(const char* utf8, size_t byteLen, char16_t* out, size_t outCap);
    static size_t utf8ToU16(const char* utf8, char16_t* out, size_t outCap);
    static size_t u16ToUtf8(const char16_t* u16, size_t u16Len, char* out, size_t outCap);
    static size_t utf16beToU16(const uint8_t* data, size_t byteLen, char16_t* out, size_t outCap);
    static size_t modifiedUtf8ToU16(const uint8_t* data, size_t byteLen, char16_t* out, size_t outCap);
};

} // namespace gba_platform
