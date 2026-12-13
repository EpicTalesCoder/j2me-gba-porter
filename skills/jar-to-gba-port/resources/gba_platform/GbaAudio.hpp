#pragma once

#include "gba_engine/GbaTypes.hpp"
#include <cstddef>
#include <cstdint>

#if defined(GBA_TARGET)
#include "bn_music_item.h"
#include "bn_sound_item.h"
#endif

namespace gba_platform {

#if defined(GBA_TARGET)
using GbaMusicRef = const bn::music_item*;
using GbaSoundRef = const bn::sound_item*;
#else
using GbaMusicRef = const void*;
using GbaSoundRef = const void*;
#endif

struct GbaAudioBank {
    const GbaMusicRef* bgmTracks = nullptr;
    size_t bgmCount = 0;
    const GbaSoundRef* sfxClips = nullptr;
    size_t sfxCount = 0;
};

class GbaAudio {
public:
    static bool init(const GbaAudioBank* bank = nullptr);
    static void shutdown();

    static void registerBank(const GbaAudioBank* bank);

    /// loopCount follows J2ME Player.setLoopCount(): -1 = loop forever (default here), 1 = play once,
    /// N > 1 = approximated as forever (Butano music has no repeat counter).
    static void playBgm(int trackId, int loopCount = -1);
    static void stopBgm();
    static void pauseAll();
    static void resumeAll();

    static void playSfx(int sfxId);

    /// Volume level 0..5 -> {0, 20, 40, 60, 80, 100}% mapped to Q12 fixed point (0.0 .. 1.0)
    static void setVolumeLevel(uint8_t level0to5);
    static uint8_t getVolumeLevel();
    static gba_engine::FixedQ12 volumeQ12();

    static int currentTrack();
    static bool isPlaying();
    static bool isPaused();
    static int lastSfxPlayed();
};

} // namespace gba_platform
