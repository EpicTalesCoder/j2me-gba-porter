#include "gba_platform/GbaAudio.hpp"

#if defined(GBA_TARGET)
#include "bn_music.h"
#include "bn_sound.h"
#endif

namespace gba_platform {

namespace {

const GbaAudioBank* g_bank = nullptr;
bool g_initialized = false;
int g_currentTrack = -1;
bool g_playing = false;
bool g_paused = false;
uint8_t g_volumeLevel = 3; // Default 60%
int g_lastSfx = -1;

constexpr int32_t kVolumeTableQ12[6] = {
    0,
    (gba_engine::FixedQ12::kOne * 20) / 100,
    (gba_engine::FixedQ12::kOne * 40) / 100,
    (gba_engine::FixedQ12::kOne * 60) / 100,
    (gba_engine::FixedQ12::kOne * 80) / 100,
    gba_engine::FixedQ12::kOne
};

} // namespace

bool GbaAudio::init(const GbaAudioBank* bank) {
    g_bank = bank;
    g_initialized = true;
    g_currentTrack = -1;
    g_playing = false;
    g_paused = false;
    g_lastSfx = -1;
    setVolumeLevel(g_volumeLevel);
    return true;
}

void GbaAudio::shutdown() {
    stopBgm();
    g_initialized = false;
}

void GbaAudio::registerBank(const GbaAudioBank* bank) {
    g_bank = bank;
}

void GbaAudio::playBgm(int trackId, int loopCount) {
    if (!g_initialized || trackId < 0) {
        return;
    }
    g_currentTrack = trackId;
    g_playing = true;
    g_paused = false;

#if defined(GBA_TARGET)
    if (g_bank && g_bank->bgmTracks && static_cast<size_t>(trackId) < g_bank->bgmCount) {
        const bn::music_item* item = g_bank->bgmTracks[trackId];
        if (item) {
            // J2ME Player.setLoopCount: -1 = forever, 1 = play once (default), N > 1 = N times.
            // Butano music only supports once/forever, so N > 1 is approximated as forever.
            const bool loop = loopCount < 0 || loopCount > 1;
            item->play(volumeQ12().toBnFixed(), loop);
        }
    }
#else
    (void)loopCount;
#endif
}

void GbaAudio::stopBgm() {
#if defined(GBA_TARGET)
    if (bn::music::playing()) {
        bn::music::stop();
    }
#endif
    g_currentTrack = -1;
    g_playing = false;
    g_paused = false;
}

void GbaAudio::pauseAll() {
    if (!g_playing || g_paused) {
        return;
    }
#if defined(GBA_TARGET)
    if (bn::music::playing() && !bn::music::paused()) {
        bn::music::pause();
    }
#endif
    g_paused = true;
}

void GbaAudio::resumeAll() {
    if (!g_playing || !g_paused) {
        return;
    }
#if defined(GBA_TARGET)
    if (bn::music::paused()) {
        bn::music::resume();
    }
#endif
    g_paused = false;
}

void GbaAudio::playSfx(int sfxId) {
    if (!g_initialized || sfxId < 0 || g_volumeLevel == 0) {
        return;
    }
    g_lastSfx = sfxId;
#if defined(GBA_TARGET)
    if (g_bank && g_bank->sfxClips && static_cast<size_t>(sfxId) < g_bank->sfxCount) {
        const bn::sound_item* item = g_bank->sfxClips[sfxId];
        if (item) {
            item->play(volumeQ12().toBnFixed());
        }
    }
#endif
}

void GbaAudio::setVolumeLevel(uint8_t level0to5) {
    g_volumeLevel = level0to5 > 5 ? 5 : level0to5;
#if defined(GBA_TARGET)
    if (bn::music::playing()) {
        bn::music::set_volume(volumeQ12().toBnFixed());
    }
#endif
}

uint8_t GbaAudio::getVolumeLevel() {
    return g_volumeLevel;
}

gba_engine::FixedQ12 GbaAudio::volumeQ12() {
    return gba_engine::FixedQ12::fromRaw(kVolumeTableQ12[g_volumeLevel]);
}

int GbaAudio::currentTrack() {
    return g_currentTrack;
}

bool GbaAudio::isPlaying() {
#if defined(GBA_TARGET)
    // A play-once track ends on its own: resync with Butano so J2ME PlayerListener-style polling sees it.
    if (g_playing && !g_paused && !bn::music::playing()) {
        g_playing = false;
        g_currentTrack = -1;
    }
#endif
    return g_playing;
}

bool GbaAudio::isPaused() {
    return g_paused;
}

int GbaAudio::lastSfxPlayed() {
    return g_lastSfx;
}

} // namespace gba_platform
