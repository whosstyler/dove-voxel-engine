// The Heartstone story: every village keeps a Heartstone (a piece of the old Hearthstar) under its well, and they
// are going cold. The mayor sends the player to a monument per chapter, then down (or up) into a layer of the
// world to wake that layer's Heartstone, guarded by its boss.
#include <string>

#include "game/quest/QuestGen.h"

namespace quest
{
namespace
{
const ChapterDef kChapters[] = {
    {"The Dimming Heartstone", StructureType::Statue, -1, false, "", "", "", "", "layer_caves_open",
     "quest.heartstone.shard", 150,
     "The plaza lamps are flickering and the mayor is worried. Something about the village Heartstone...",
     {"Oh, thank goodness you're here! Have you noticed the plaza lamps? They've been flickering all week.",
      "Every village keeps a Heartstone under its well - a little piece of the old Hearthstar. Ours has gone cold as a "
      "pebble.",
      "The old songs say the Lamplighter statue remembers how to wake them. Would you go and have a look?", nullptr},
     "At the statue's feet I found a hollow shaped exactly like a heart. When I touched it, warmth answered from "
     "somewhere far, far below.",
     {"A hollow shaped like a heart... and warmth from below? Then the Heartstones aren't dying. They're calling for "
      "their own kind.",
      "The Aurai carried the rest of the Hearthstar down into the deep. If you're brave enough, follow the warmth. And "
      "take this shard - for luck.",
      nullptr}},
    {"Whispers in the Hollows", StructureType::Shrine, 0, true, "caves", "the Caves", "boss.caves", "the Hollow Keeper",
     "layer_crystal_open", "quest.heartstone.caves", 300,
     "The shard hums louder near the old shrines. The first Heartstone must sleep somewhere in the caves.",
     {"That shard has been humming all night. It hums louder when I point it toward the old shrine.",
      "Shrines were resting places for the Aurai on the long road down. Perhaps one still remembers the way into the "
      "caves.",
      nullptr, nullptr},
     "Inside the shrine: a kettle that is somehow still warm, and a note. 'The first Heartstone sleeps where the roots "
     "stop and the dark begins. Its keeper is not cruel, only lonely.'",
     {nullptr, nullptr, nullptr}},
    {"The Singing Spire", StructureType::CrystalSpire, static_cast<int>(Dimension::Crystal), false, "crystal",
     "the Crystal Caverns", "boss.crystal", "the Prism Warden", "layer_jungle_open", "quest.heartstone.crystal", 450,
     "The plaza lamps glowed amber all night. Crystal spires drink the starlight - maybe they are listening too.",
     {"The lamps glowed amber for a whole night! The children stayed up to watch.",
      "Travellers speak of crystal spires that drink the starlight. If the Heartstones are calling, those spires must "
      "be listening.",
      nullptr, nullptr},
     "The spire sang one clear note when I held the amber stone to it. Far beneath my feet the note echoed back, bright "
     "and glassy: the Crystal Caverns.",
     {nullptr, nullptr, nullptr}},
    {"Roots of the Elders", StructureType::GiantTree, static_cast<int>(Dimension::LostJungle), false, "jungle",
     "the Lost Jungle", "boss.jungle", "the Elder Bloom", "layer_magma_open", "quest.heartstone.jungle", 600,
     "The Elder trees were planted to hold up the sky. Their roots reach deeper than anyone has dug.",
     {"Two Heartstones side by side, and the well water tastes of spring rain again.",
      "The old Elder trees were planted to hold up the sky while the Aurai went below. Their roots must reach deeper "
      "than anyone has dug.",
      nullptr, nullptr},
     "The Elder's roots are warm, like a sleeping animal. Carved where bark meets stone: 'We left a garden down "
     "here. Please don't let it grow lonely.'",
     {nullptr, nullptr, nullptr}},
    {"The Watchkeeper's Lamp", StructureType::RuinedTower, static_cast<int>(Dimension::Magma), false, "magma",
     "the Magma Depths", "boss.magma", "the Cinder Colossus", "layer_dream_open", "quest.heartstone.magma", 800,
     "An old watchtower kept its lamp lit until the last Aurai family went down. Its keeper knew where the fire went.",
     {"I found my grandmother's lantern in the attic. It lit all by itself when I set it beside the stones.",
      "There's an old watchtower that kept a lamp burning until the last Aurai went below. Its keeper would know "
      "where the fire went.",
      nullptr, nullptr},
     "The watchkeeper's last log: 'Follow the warmth downward. The deepest fire guards a stone, and the one who guards "
     "the fire has forgotten why.'",
     {nullptr, nullptr, nullptr}},
    {"Where the Aurai Dream", StructureType::Temple, static_cast<int>(Dimension::Dream), false, "dream",
     "the Dream Realm", "boss.dream", "the Sleepless Shade", "layer_sky_open", "quest.heartstone.dream", 1000,
     "The temple murals end with a blank panel. Maybe the last part of the story isn't carved - maybe it's dreamt.",
     {"Four Heartstones now, and every night I dream of starlit fields. Do you dream of them too?",
      "The temple murals end with a blank panel. Maybe the last part of the story isn't carved... maybe it's dreamt.",
      nullptr, nullptr},
     "In front of the blank mural I closed my eyes and saw it finished: the Aurai asleep beneath a sky of stars, "
     "waiting for someone to tell them it's morning.",
     {nullptr, nullptr, nullptr}},
    {"A Light for the Sky", StructureType::Lighthouse, static_cast<int>(Dimension::Sky), false, "sky", "the Sky Islands",
     "boss.sky", "the Storm Heron", "heartstones_restored", "quest.heartstone.sky", 1500,
     "The Heartstones sing together now, but they keep turning their faces upward, toward the sky.",
     {"The Heartstones are singing together now, but they keep turning their faces upward.",
      "The lighthouse on the coast was never meant for ships, they say. Light it for the sky, and maybe the Hearthstar "
      "will find its way home.",
      nullptr, nullptr},
     "From the top of the lighthouse I saw it: a faint warm star, right where the old charts said it would be. It "
     "blinked, like a friend waving back.",
     {nullptr, nullptr, nullptr}},
};
constexpr int kChapterCount = static_cast<int>(sizeof(kChapters) / sizeof(kChapters[0]));
} // namespace

int ChapterCount() { return kChapterCount; }
const ChapterDef& Chapter(int i) { return kChapters[i < 0 ? 0 : (i >= kChapterCount ? kChapterCount - 1 : i)]; }

const char* LandmarkNoun(StructureType t)
{
    switch (t)
    {
    case StructureType::Temple: return "an ancient Temple";
    case StructureType::GiantTree: return "an Elder Tree";
    case StructureType::CrystalSpire: return "a Crystal Spire";
    case StructureType::RuinedTower: return "a Ruined Tower";
    case StructureType::Shrine: return "a Shrine";
    case StructureType::Statue: return "the Lamplighter Statue";
    case StructureType::Lighthouse: return "a Lighthouse";
    case StructureType::Village: return "a village";
    case StructureType::Rift: return "a Rift";
    case StructureType::Dungeon: return "a Dungeon";
    default: return "a landmark";
    }
}

Quest MakeChapterQuest(int chapter)
{
    const ChapterDef& c = Chapter(chapter);
    Quest q;
    q.id = "m." + std::to_string(chapter);
    q.title = c.title;
    q.desc = c.summary;
    q.giver = "The Mayor";
    q.source = Source::Main;
    q.doodle = chapter == 0 ? Doodle::Heart : Doodle::Gem;
    q.sequential = true;
    q.chapter = chapter;

    Objective talk;
    talk.kind = Obj::Talk;
    talk.key = "role:mayor";
    talk.label = "Talk to the mayor";
    q.objs.push_back(talk);

    Objective visit;
    visit.kind = Obj::Visit;
    visit.key = "type:" + std::to_string(static_cast<int>(c.landmark));
    visit.label = std::string("Visit ") + LandmarkNoun(c.landmark);
    q.objs.push_back(visit);

    if (c.layerDim < 0)
    {
        Objective back = talk;
        back.label = "Tell the mayor what you found";
        q.objs.push_back(back);
    }
    else
    {
        Objective enter;
        if (c.caves)
        {
            enter.kind = Obj::ReachRegion;
            enter.key = std::to_string(static_cast<int>(Region::Caves));
            enter.label = "Descend into the Caves";
        }
        else
        {
            enter.kind = Obj::EnterDim;
            enter.key = std::to_string(c.layerDim);
            enter.label = c.layerDim == static_cast<int>(Dimension::Sky) ? std::string("Climb up to ") + c.layerTitle
                                                                           : std::string("Travel down to ") + c.layerTitle;
        }
        q.objs.push_back(enter);

        Objective boss;
        boss.kind = Obj::Boss;
        boss.key = c.bossTag;
        boss.label = std::string("Calm ") + c.bossName;
        q.objs.push_back(boss);
    }

    q.reward.coins = c.coins;
    q.reward.items.emplace_back(c.heartstone, 1);
    q.reward.flag = c.openFlag;
    return q;
}
} // namespace quest
