#include "audio/SoundCue.h"

namespace
{
std::vector<SoundCue> g_cues;
}

void PostSound(const char* cue, const Vec3& pos, float volume, float pitch, bool positional)
{
    if (!cue || g_cues.size() > 256) return; // nobody draining (audio off): don't grow forever
    g_cues.push_back(SoundCue{cue, pos, volume, pitch, positional});
}

void DrainSoundCues(std::vector<SoundCue>& out)
{
    out.clear();
    out.swap(g_cues);
}
