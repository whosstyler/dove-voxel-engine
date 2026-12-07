#pragma once
// Cue library: named one-shot sounds (UI, items, tools, animals, NPCs, combat, world...) synthesized from a handful
// of tone/noise components, plus the voice pool that renders them. Names resolve with parent fallback
// ("animal.deer.call" -> "animal.deer" -> "animal"). Resolution is main-thread work; the bank itself belongs to
// the audio thread.
#include <cstdint>
#include <memory>

namespace audio
{
// Resolves a dotted cue name (with parent fallback) to a cue id, -1 if nothing matches. Thread-safe (read only).
int ResolveCue(const char* name);
int CueCount();
const char* CueName(int id);

struct CuePlay
{
    int cue = -1;
    float gain = 1.0f;   // volume x distance attenuation
    float pan = 0.0f;    // -1..1
    float panEnd = 0.0f; // pan at the end of the sound (pass-bys); equals pan for static sources
    float dark = 0.0f;   // 0..1 distance low-pass
    float pitch = 1.0f;
    float delay = 0.0f;  // seconds
    uint32_t seed = 1;
};

class CueBank
{
public:
    CueBank();
    ~CueBank();
    CueBank(const CueBank&) = delete;
    CueBank& operator=(const CueBank&) = delete;

    void Play(const CuePlay& p);
    // Adds n samples of the playing cues into L / R and the reverb send rv.
    void Render(float* L, float* R, float* rv, int n);
    int ActiveVoices() const;
    uint32_t Played() const { return m_played; }
    uint32_t Stolen() const { return m_stolen; }
    // Number of active voices with priority 0 (ambient events), used to cap background chatter.
    int AmbientVoices() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
    uint32_t m_played = 0, m_stolen = 0;
};
} // namespace audio
