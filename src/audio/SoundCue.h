#pragma once
#include <string>
#include <vector>

#include "core/MathTypes.h"

// ---------------------------------------------------------------------------------------------
// One-shot sound requests from gameplay code. Names are dotted categories the audio system maps to
// procedural sounds, falling back to the parent category when a specific name is unknown
// ("animal.deer.call" -> "animal.deer" -> "animal"). Examples:
//   ui.click ui.open ui.close ui.coin ui.error ui.toast ui.quest
//   item.pickup item.eat item.craft item.cook tool.swing tool.hoe tool.water tool.axe tool.pickaxe
//   fish.cast fish.bite fish.reel fish.catch bug.swish bug.catch crop.harvest crop.plant
//   animal.<species>.call / .hurt / .happy   npc.talk npc.happy npc.sad
//   combat.hit combat.crit combat.swing combat.bow combat.dodge combat.hurt combat.faint
//   mob.<species>.attack / .hurt / .die   boss.roar boss.phase boss.die
//   world.door world.chest world.rift world.portal world.lever world.trap
// Posting is main-thread only. AudioSystem::Update drains the queue every frame.
// ---------------------------------------------------------------------------------------------
struct SoundCue
{
    std::string name;
    Vec3 pos;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool positional = true; // false = 2D (UI, player's own sounds)
};

void PostSound(const char* cue, const Vec3& pos, float volume = 1.0f, float pitch = 1.0f, bool positional = true);
inline void PostUiSound(const char* cue, float volume = 1.0f) { PostSound(cue, Vec3(), volume, 1.0f, false); }
// Moves all queued cues into out (clears the queue).
void DrainSoundCues(std::vector<SoundCue>& out);
