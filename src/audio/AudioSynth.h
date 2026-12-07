#pragma once
// Procedural sound synthesis (no files, no XAudio2): ambience layers (wind, waterfall, river babble, shore
// lapping, rain, birds, crickets, frogs, underwater drone), thunder and one-shot effects (footsteps, block
// break/place, splashes). Single threaded: the owner calls SetParams / Play* / Render from one thread.
#include <cstdint>
#include <memory>

#include "audio/AudioBeds.h"
#include "audio/AudioCues.h"
#include "audio/AudioDsp.h"
#include "audio/AudioMusic.h"

namespace audio
{

enum class Material : uint8_t
{
    Grass,
    Dirt,
    Stone,
    Sand,
    Gravel,
    Snow,
    Wood,
    Water,
    Glass,
    Leaves,
    Mud,
    Count
};

enum class SfxKind : uint8_t
{
    Step,
    Land,
    Break,
    Place,
    Splash
};

struct SfxEvent
{
    SfxKind kind = SfxKind::Step;
    Material mat = Material::Stone;
    float gain = 1.0f; // 0..1 (strength x distance attenuation)
    float pan = 0.0f;  // -1 left .. +1 right
    float dark = 0.0f; // 0..1 extra low-pass (distance / occlusion)
};

// Target levels of the ambience layers (all 0..1); the synth smooths towards them.
struct SynthParams
{
    float wind = 0.0f;
    float windWhistle = 0.0f; // narrow-band howl on top of the wind (storms / high altitude)
    float fall = 0.0f;        // waterfall roar loudness
    float fallPan = 0.0f;
    float fallDark = 0.0f;    // 0 = close and bright .. 1 = far and dull
    float babble = 0.0f;      // flowing water
    float babblePan = 0.0f;
    float lap = 0.0f;         // shore / lake lapping
    float lapPan = 0.0f;
    float rain = 0.0f;
    float rainCover = 0.0f;   // 0 open sky .. 1 under a roof (muffled)
    float birds = 0.0f;       // call density
    float crickets = 0.0f;
    float frogs = 0.0f;
    float underwater = 0.0f;  // 0..1 (low-passes everything, adds a drone)
    float reverb = 1.0f;      // reverb return scale (0 under water)
    float master = 1.0f;      // includes mute
    float sfxVolume = 1.0f;   // user volume of effects + ambience (music has its own)
    float duck = 1.0f;        // temporary ambience duck (menus)
    BedParams beds;           // region ambience beds / events
    MusicParams music;
};

struct SynthStats
{
    uint32_t birdCalls = 0, frogCalls = 0, thunders = 0, sfx = 0;
};

class Synth
{
public:
    Synth();
    ~Synth();
    void SetParams(const SynthParams& p) { m_target = p; }
    void PlaySfx(const SfxEvent& e);
    // delay in seconds until the rumble starts, distance01 0 = overhead .. 1 = far away, strength 0..1.
    void PlayThunder(float delay, float distance01, float strength);
    void PlayCue(const CuePlay& p);
    void SeedMusic(uint32_t seed, float initialGap);
    int CurrentMusicTheme() const;     // theme of the piece playing now (MT_NONE in a gap)
    uint32_t MusicPieces() const; // pieces started so far
    int ActiveCues() const;
    // Fills `frames` stereo frames (interleaved L,R) with the mix.
    void Render(float* out, int frames);
    const SynthStats& Stats() const { return m_stats; }
    // Mean-square of the last rendered block's layers, for diagnostics.
    float LastRms() const { return m_lastRms; }

private:
    struct Impl;
    std::unique_ptr<Impl> m;
    SynthParams m_target;
    SynthStats m_stats;
    float m_lastRms = 0.0f;
};
} // namespace audio
