#pragma once
// Soft generative music: each "piece" is composed on the fly (key, scale, tempo, chord loop, motif) from a theme
// description and played by plucked / blown / bell voices through a lush reverb. Pieces are separated by long
// quiet gaps so the soundscape stays cozy. A tension layer (low drone + heartbeat) follows the danger level.
#include <cstdint>
#include <memory>

#include "audio/AudioDsp.h"

namespace audio
{
enum MusicTheme : int
{
    MT_NONE = 0, // silence (music off)
    MT_MEADOW,
    MT_FOREST,
    MT_JUNGLE,
    MT_SNOW,
    MT_CHERRY,
    MT_DESERT,
    MT_BEACH,
    MT_SWAMP,
    MT_MOUNTAIN,
    MT_CAVES,
    MT_CRYSTAL,
    MT_LOSTJUNGLE,
    MT_CITY,
    MT_MAGMA,
    MT_DREAM,
    MT_SKY,
    MT_VILLAGE,
    MT_HOME,
    MT_BOSS,
    MT_COUNT
};

const char* MusicThemeName(int theme);
// Parses a musicOverride string ("village", "boss", "caves", "silence", ...); -1 if unknown.
int MusicThemeFromName(const char* name);

struct MusicParams
{
    int theme = MT_MEADOW;
    int period = 1;        // 0 morning, 1 day, 2 evening, 3 night
    float danger = 0.0f;   // 0..1 tension layer
    float volume = 1.0f;   // user music volume x ducking
};

class Music
{
public:
    Music();
    ~Music();
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;

    void Seed(uint32_t seed);
    void SetInitialGap(float seconds);
    // Adds n (<= SUB) samples of music into L and R (own reverb included).
    void Render(const MusicParams& p, float* L, float* R, int n);
    bool Playing() const;
    int CurrentTheme() const;
    uint32_t PiecesStarted() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
} // namespace audio
