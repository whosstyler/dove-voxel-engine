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

// Procedural ambient + effect audio on XAudio2 (no sound files): positional waterfall roar and rivers,
// wind, birds by day, crickets at night, rain, thunder, footsteps, block break/place, splashes.
// Init() failing (no audio device) is not fatal: every other call then does nothing.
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
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
