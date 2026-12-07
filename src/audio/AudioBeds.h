#pragma once
// Region ambience beds: continuous layers (ocean surf, sand hiss, cicadas, cave/lava rumble, lava bubbling, glassy
// crystal drone, bioluminescent hum, dream pads) plus random "events" (drips, chimes, bees, larks, parrots, monkeys,
// gulls, owls, bubbles...) that are played as ambient cues. The owner sets target levels; every level eases
// towards its target over a couple of seconds, so a change of region is a smooth crossfade.
#include <memory>

#include "audio/AudioCues.h"
#include "audio/AudioDsp.h"

namespace audio
{
enum BedEvent
{
    EV_DRIP,
    EV_CHIME,
    EV_BEE,
    EV_LARK,
    EV_PARROT,
    EV_MONKEY,
    EV_BUBBLE,
    EV_LAVAPOP,
    EV_GLOW,
    EV_CRYSTAL,
    EV_CREAK,
    EV_ROCK,
    EV_GULL,
    EV_OWL,
    EV_COUNT
};

struct BedParams
{
    float surf = 0.0f;     // ocean waves
    float sandHiss = 0.0f; // wind-blown sand
    float insects = 0.0f;  // cicadas / jungle buzz
    float rumble = 0.0f;   // deep cave / magma air
    float lava = 0.0f;     // lava bubbling and crackle
    float glass = 0.0f;    // crystal drone
    float hum = 0.0f;      // bioluminescent hum
    float pad = 0.0f;      // ethereal dream pad
    float events[EV_COUNT] = {}; // events per second (target)
};

class Beds
{
public:
    explicit Beds(CueBank& cues);
    ~Beds();
    Beds(const Beds&) = delete;
    Beds& operator=(const Beds&) = delete;
    // Renders n (<= SUB) samples, adding into L / R / rv.
    void Render(const BedParams& target, float* L, float* R, float* rv, int n);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
} // namespace audio
