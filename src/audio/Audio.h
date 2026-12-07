#pragma once
#include <memory>

class World;
class Player;
class ParticleSystem;

struct AudioFrame
{
    float timeOfDay = 0.3f;  // 0..1
    float rain = 0.0f;       // 0..1
    float lightning = 0.0f;  // 0..1 flash (spikes to 1 on a strike; thunder follows after a delay)
    bool underwater = false;
    float masterVolume = 1.0f;
    // ---- life-sim context (music / ambience selection) ----
    int region = 2;          // Region (world/Dimension.h) at the player
    int dimension = 0;       // Dimension
    int season = 0;          // Season 0..3
    float snowfall = 0.0f;   // 0..1
    float danger = 0.0f;     // 0..1 nearby hostiles / dungeon
    bool inVillage = false;
    bool bossFight = false;
    bool indoors = false;
    bool uiOpen = false;     // a menu is open (duck ambience slightly)
    const char* musicOverride = nullptr;
};

// Procedural audio on XAudio2 (no sound files): positional waterfall roar and rivers, wind, rain, thunder,
// footsteps by surface, block break/place, splashes, per-region ambience beds (birds, insects, surf, drips, lava,
// crystal drones...), generative music (see AudioMusic.h) and the gameplay sound cues posted with PostSound
// (audio/SoundCue.h), which are drained every Update.
// Init() failing (no audio device) is not fatal: every other call then does nothing.
// Debug env: VOXEL_AUDIO_LOG=1 (periodic stats), VOXEL_AUDIO_WAV=path [VOXEL_AUDIO_SECS=10] (records the mix as
// 32-bit float WAV, works without a device), VOXEL_AUDIO_CUES=a.b,c.d (plays cues in turn, 1 per second),
// VOXEL_AUDIO_MUSIC_GAP=seconds (silence before the first piece, default 10).
class AudioSystem
{
public:
    AudioSystem();
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool Init();
    void Update(const World& world, const Player& player, const ParticleSystem& particles, const AudioFrame& frame,
                float dt);
    void SetMuted(bool muted);
    bool IsMuted() const;
    // User volumes 0..1 (pause menu): music is separate from effects + ambience.
    void SetMusicVolume(float v);
    void SetSfxVolume(float v);
    float MusicVolume() const;
    float SfxVolume() const;
    int MusicThemeNow() const; // audio::MusicTheme of the piece playing right now (0 = silence / between pieces)
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
