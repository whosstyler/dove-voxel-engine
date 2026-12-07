#include "game/wildlife/WildAnimal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "audio/SoundCue.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/EntityPhysics.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Weather.h"
#include "world/World.h"

namespace wildlife
{
namespace
{
constexpr float PI_ = 3.14159265f;
constexpr float TAU_ = 6.2831853f;

float WrapAngle(float a)
{
    while (a > PI_) a -= TAU_;
    while (a < -PI_) a += TAU_;
    return a;
}
float TurnToward(float cur, float goal, float maxStep)
{
    return cur + Clamp(WrapAngle(goal - cur), -maxStep, maxStep);
}
float Damp(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

#define C(r, g, b) RGBA8(r, g, b)
constexpr uint32_t NONE = 0;

// Order of the fields: key, name, sound, model, kind, flags, radius, height, walk, run, alertDist, fleeDist,
// curiosity, callEvery, befriendFeeds, cap, foods, palettes. Palette meaning per model: see WildlifeModels.cpp.
const SpeciesDef g_species[] = {
    {"deer", "Deer", "animal.deer", Model::Deer, EntityKind::Animal, SF_DIURNAL, 0.45f, 1.5f, 1.6f, 7.5f, 20.0f, 11.0f, 0.05f, 45.0f, 3, 9,
     {"food.berries", "crop.apple", "crop.carrot", nullptr},
     {{{C(176, 122, 76), C(236, 212, 178), C(66, 48, 38), C(218, 200, 156), C(255, 250, 240), NONE}},
      {{C(132, 108, 88), C(208, 194, 174), C(56, 46, 42), C(204, 194, 174), NONE, NONE}},
      {{C(190, 108, 56), C(240, 208, 164), C(78, 46, 32), C(224, 204, 154), NONE, NONE}}}},
    {"fox", "Fox", "animal.fox", Model::Fox, EntityKind::Animal, SF_NONE, 0.3f, 0.65f, 1.8f, 6.5f, 14.0f, 6.0f, 0.7f, 50.0f, 4, 4,
     {"food.fish_snack", "food.berries", nullptr, nullptr},
     {{{C(222, 112, 46), C(250, 236, 214), C(52, 38, 36), C(252, 248, 242), NONE, NONE}},
      {{C(204, 88, 36), C(246, 226, 196), C(46, 32, 30), C(246, 238, 226), NONE, NONE}},
      {{C(238, 242, 248), C(255, 255, 255), C(72, 80, 94), C(214, 224, 238), NONE, NONE}}}},
    {"rabbit", "Rabbit", "animal.rabbit", Model::Rabbit, EntityKind::Animal, SF_DIURNAL, 0.2f, 0.45f, 1.1f, 6.0f, 10.0f, 5.0f, 0.15f, 60.0f, 2, 9,
     {"crop.carrot", "food.berries", "crop.lettuce", nullptr},
     {{{C(178, 142, 106), C(238, 226, 204), C(112, 86, 64), C(240, 160, 170), NONE, NONE}},
      {{C(246, 248, 252), C(255, 255, 255), C(208, 214, 224), C(246, 176, 190), NONE, NONE}},
      {{C(152, 148, 146), C(226, 222, 216), C(100, 96, 98), C(236, 164, 176), NONE, NONE}}}},
    {"squirrel", "Squirrel", "animal.squirrel", Model::Squirrel, EntityKind::Animal, SF_DIURNAL, 0.18f, 0.4f, 2.2f, 6.5f, 10.0f, 5.0f, 0.3f, 35.0f, 2, 7,
     {"food.berries", "forage.acorn", "forage.nut", nullptr},
     {{{C(200, 110, 56), C(242, 226, 198), C(120, 64, 34), C(234, 164, 102), NONE, NONE}},
      {{C(150, 152, 160), C(228, 228, 230), C(90, 92, 100), C(206, 208, 216), NONE, NONE}},
      {{C(120, 84, 60), C(226, 210, 184), C(70, 50, 38), C(170, 130, 96), NONE, NONE}}}},
    {"bear", "Bear", "animal.bear", Model::Bear, EntityKind::Animal, SF_DIURNAL, 0.6f, 1.3f, 1.4f, 3.2f, 16.0f, 4.0f, 0.2f, 60.0f, 5, 3,
     {"food.honey", "food.fish_snack", "food.berries", nullptr},
     {{{C(112, 76, 50), C(184, 144, 104), C(48, 34, 28), NONE, NONE, NONE}},
      {{C(52, 48, 52), C(156, 126, 94), C(26, 24, 26), NONE, NONE, NONE}},
      {{C(240, 242, 246), C(226, 226, 232), C(40, 40, 48), NONE, NONE, NONE}}}},
    {"koala", "Koala", "animal.koala", Model::Koala, EntityKind::Animal, SF_NONE, 0.25f, 0.6f, 0.7f, 2.5f, 6.0f, 2.5f, 0.3f, 70.0f, 3, 4,
     {"food.eucalyptus", "food.berries", nullptr, nullptr},
     {{{C(152, 154, 162), C(226, 226, 232), C(40, 36, 40), C(232, 214, 220), NONE, NONE}},
      {{C(138, 130, 126), C(220, 214, 208), C(40, 36, 40), C(232, 214, 220), NONE, NONE}},
      {{C(152, 154, 162), C(226, 226, 232), C(40, 36, 40), C(232, 214, 220), NONE, NONE}}}},
    {"panda", "Panda", "animal.panda", Model::Panda, EntityKind::Animal, SF_NONE, 0.5f, 0.95f, 1.0f, 3.0f, 8.0f, 2.5f, 0.35f, 60.0f, 3, 3,
     {"food.bamboo", "food.honey", nullptr, nullptr},
     {{{C(246, 246, 242), C(34, 34, 40), C(126, 176, 78), C(96, 150, 70), NONE, NONE}},
      {{C(246, 246, 242), C(34, 34, 40), C(126, 176, 78), C(96, 150, 70), NONE, NONE}},
      {{C(246, 246, 242), C(34, 34, 40), C(126, 176, 78), C(96, 150, 70), NONE, NONE}}}},
    {"penguin", "Penguin", "animal.penguin", Model::Penguin, EntityKind::Animal, SF_AMPHIBIOUS, 0.28f, 0.8f, 1.2f, 3.5f, 8.0f, 3.0f, 0.5f, 25.0f, 2, 10,
     {"food.fish_snack", nullptr, nullptr, nullptr},
     {{{C(34, 40, 60), C(250, 250, 255), C(240, 150, 44), C(250, 214, 112), NONE, NONE}},
      {{C(54, 94, 152), C(246, 248, 252), C(60, 56, 60), NONE, NONE, NONE}},
      {{C(140, 140, 152), C(222, 222, 230), C(60, 56, 60), NONE, NONE, NONE}}}},
    {"frog", "Frog", "animal.frog", Model::Frog, EntityKind::Animal, SF_AMPHIBIOUS, 0.15f, 0.22f, 1.2f, 3.0f, 4.0f, 2.0f, 0.1f, 9.0f, 2, 9,
     {"bug.fly", "bug.cricket", "food.fish_snack", nullptr},
     {{{C(84, 164, 70), C(206, 228, 156), C(40, 90, 44), C(240, 204, 70), C(40, 100, 44), NONE}},
      {{C(100, 124, 62), C(196, 204, 140), C(50, 70, 36), C(220, 180, 60), C(70, 90, 40), NONE}},
      {{C(56, 110, 226), C(230, 220, 120), C(24, 30, 90), C(250, 120, 50), C(250, 220, 60), NONE}}}},
    // ---- birds (c0 back, c1 belly, c2 wing / tail, c3 beak, c4 head, c5 wing tip) ----
    {"bird.sparrow", "Sparrow", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.12f, 0.22f, 0.9f, 9.0f, 9.0f, 5.0f, 0.1f, 14.0f, 2, 6,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(156, 112, 74), C(216, 198, 172), C(98, 72, 52), C(84, 64, 52), C(124, 92, 68), NONE}}, {}, {}}},
    {"bird.robin", "Robin", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.12f, 0.22f, 0.9f, 9.0f, 9.0f, 5.0f, 0.1f, 14.0f, 2, 6,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(122, 100, 86), C(238, 112, 60), C(90, 74, 64), C(70, 56, 44), C(96, 82, 74), NONE}}, {}, {}}},
    {"bird.bluejay", "Blue Jay", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.13f, 0.24f, 0.9f, 9.0f, 9.0f, 5.0f, 0.1f, 12.0f, 2, 6,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(76, 126, 224), C(238, 240, 246), C(38, 70, 164), C(30, 30, 36), C(76, 126, 224), NONE}}, {}, {}}},
    {"bird.finch", "Yellow Finch", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.11f, 0.2f, 0.9f, 9.0f, 9.0f, 5.0f, 0.1f, 11.0f, 2, 6,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(244, 204, 62), C(252, 238, 154), C(86, 74, 60), C(240, 150, 70), C(250, 216, 80), NONE}}, {}, {}}},
    {"bird.parrot", "Parrot", "animal.parrot", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.14f, 0.3f, 0.9f, 8.5f, 9.0f, 5.0f, 0.2f, 9.0f, 2, 5,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(218, 46, 50), C(236, 76, 62), C(44, 96, 226), C(244, 236, 214), C(222, 54, 56), NONE}}, {}, {}}},
    {"bird.crow", "Crow", "animal.crow", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.14f, 0.28f, 0.9f, 8.5f, 11.0f, 6.0f, 0.1f, 10.0f, 3, 5,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(40, 40, 52), C(56, 56, 68), C(30, 30, 40), C(26, 26, 30), C(44, 44, 56), NONE}}, {}, {}}},
    {"bird.dove", "Dove", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.13f, 0.25f, 0.9f, 8.0f, 9.0f, 5.0f, 0.1f, 14.0f, 2, 5,
     {"food.berries", "crop.wheat", nullptr, nullptr},
     {{{C(238, 236, 234), C(255, 255, 255), C(208, 206, 210), C(238, 168, 150), C(244, 242, 240), NONE}}, {}, {}}},
    {"bird.kingfisher", "Kingfisher", "animal.bird", Model::Songbird, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.12f, 0.22f, 0.9f, 10.0f, 9.0f, 5.0f, 0.1f, 20.0f, 2, 4,
     {"food.fish_snack", nullptr, nullptr, nullptr},
     {{{C(36, 150, 200), C(244, 148, 64), C(22, 104, 168), C(40, 36, 40), C(40, 160, 190), NONE}}, {}, {}}},
    {"gull", "Gull", "animal.gull", Model::Gull, EntityKind::Animal, SF_DIURNAL | SF_FLIER, 0.2f, 0.4f, 1.0f, 7.0f, 12.0f, 6.0f, 0.2f, 12.0f, 2, 8,
     {"food.fish_snack", nullptr, nullptr, nullptr},
     {{{C(232, 236, 242), C(255, 255, 255), C(168, 176, 190), C(246, 206, 70), C(250, 250, 252), C(48, 48, 60)}}, {}, {}}},
    {"owl", "Owl", "animal.owl", Model::Owl, EntityKind::Animal, SF_NOCTURNAL | SF_FLIER, 0.22f, 0.55f, 0.8f, 6.0f, 6.0f, 3.5f, 0.1f, 20.0f, 3, 3,
     {"food.fish_snack", nullptr, nullptr, nullptr},
     {{{C(136, 100, 70), C(220, 196, 154), C(86, 62, 46), C(236, 220, 188), C(255, 206, 60), NONE}},
      {{C(238, 238, 244), C(250, 250, 252), C(168, 168, 180), C(250, 250, 252), C(255, 214, 70), NONE}},
      {{C(118, 118, 126), C(204, 200, 190), C(72, 72, 80), C(224, 220, 210), C(255, 196, 60), NONE}}}},
    {"bat", "Bat", "animal.bat", Model::Bat, EntityKind::Animal, SF_NOCTURNAL | SF_FLIER, 0.14f, 0.24f, 1.0f, 6.0f, 0.0f, 0.0f, 0.1f, 25.0f, 2, 9,
     {"food.berries", nullptr, nullptr, nullptr},
     {{{C(66, 50, 78), C(92, 68, 108), C(150, 100, 130), C(255, 96, 96), NONE, NONE}},
      {{C(70, 60, 96), C(60, 100, 140), C(120, 150, 220), C(120, 220, 255), NONE, NONE}},
      {{C(86, 40, 40), C(130, 50, 44), C(200, 90, 70), C(255, 180, 60), NONE, NONE}}}},
    // ---- bugs (butterfly: c0 wing, c1 edge, c2 spot, c3 body, c4 glow flag) ----
    {"butterfly.monarch", "Monarch Butterfly", "", Model::Butterfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 1.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 6,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(244, 132, 28), C(34, 26, 26), C(252, 246, 238), C(40, 30, 28), NONE, NONE}}, {}, {}}},
    {"butterfly.white", "Cabbage White", "", Model::Butterfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 1.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 6,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(248, 248, 242), C(186, 196, 160), C(70, 70, 70), C(60, 56, 50), NONE, NONE}}, {}, {}}},
    {"butterfly.blue", "Azure Butterfly", "", Model::Butterfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 1.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 6,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(92, 160, 255), C(30, 40, 120), C(220, 240, 255), C(30, 30, 50), NONE, NONE}}, {}, {}}},
    {"butterfly.pink", "Blossom Butterfly", "", Model::Butterfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 1.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 5,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(252, 156, 196), C(214, 90, 150), C(255, 240, 246), C(70, 40, 56), NONE, NONE}}, {}, {}}},
    {"butterfly.yellow", "Sulphur Butterfly", "", Model::Butterfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 1.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 6,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(252, 224, 62), C(160, 104, 30), C(255, 250, 200), C(70, 50, 30), NONE, NONE}}, {}, {}}},
    {"butterfly.morpho", "Morpho Butterfly", "", Model::Butterfly, EntityKind::Bug, SF_FLIER, 0.1f, 0.14f, 1.3f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 5,
     {"food.honey", nullptr, nullptr, nullptr},
     {{{C(46, 128, 255), C(20, 30, 70), C(180, 230, 255), C(24, 24, 40), C(1, 1, 1), NONE}}, {}, {}}},
    {"dragonfly", "Dragonfly", "", Model::Dragonfly, EntityKind::Bug, SF_DIURNAL | SF_FLIER, 0.1f, 0.14f, 2.5f, 6.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1, 6,
     {nullptr, nullptr, nullptr, nullptr},
     {{{C(36, 190, 196), C(30, 120, 150), RGBA8(210, 236, 255, 100), C(24, 120, 130), NONE, NONE}},
      {{C(222, 56, 44), C(170, 40, 36), RGBA8(230, 240, 255, 100), C(150, 30, 30), NONE, NONE}},
      {{C(70, 120, 230), C(50, 70, 170), RGBA8(210, 236, 255, 100), C(40, 60, 150), NONE, NONE}}}},
};
constexpr int SPECIES_COUNT = static_cast<int>(sizeof(g_species) / sizeof(g_species[0]));

std::map<std::string, int>& AffinityMap()
{
    static std::map<std::string, int> m;
    return m;
}
float g_alarm[64] = {};
std::vector<FlockInfo> g_flocks;

bool IsLogName(const char* n)
{
    // "Oak Log", "Birch Log", ... but not "Fallen Log" (horizontal, not climbable)
    return std::strstr(n, "Log") != nullptr && std::strstr(n, "Fallen") == nullptr;
}
bool g_logTable[256];
bool g_logInit = false;
void InitLogTable()
{
    for (int i = 0; i < 256; ++i) g_logTable[i] = IsLogName(GetBlockInfo(static_cast<BlockId>(i)).name);
    g_logInit = true;
}
} // namespace

bool IsLogBlock(int id)
{
    if (!g_logInit) InitLogTable();
    return id >= 0 && id < 256 && g_logTable[id];
}

const SpeciesDef* FindSpecies(const std::string& key)
{
    for (int i = 0; i < SPECIES_COUNT; ++i)
        if (key == g_species[i].key) return &g_species[i];
    return nullptr;
}
const SpeciesDef& SpeciesAt(int i) { return g_species[i]; }
int SpeciesCount() { return SPECIES_COUNT; }
int SpeciesIndex(const SpeciesDef* d) { return static_cast<int>(d - g_species); }

int Affinity(const std::string& s)
{
    auto it = AffinityMap().find(s);
    return it == AffinityMap().end() ? 0 : it->second;
}
void AddAffinity(const std::string& s, int n) { AffinityMap()[s] += n; }
void SetAffinity(const std::string& s, int n) { AffinityMap()[s] = n; }
void ClearAffinity() { AffinityMap().clear(); }
void ForEachAffinity(void (*fn)(const std::string&, int, void*), void* user)
{
    for (const auto& kv : AffinityMap()) fn(kv.first, kv.second, user);
}

const FlockInfo* FindFlock(int id)
{
    for (const FlockInfo& f : g_flocks)
        if (f.id == id) return &f;
    return nullptr;
}
std::vector<FlockInfo>& Flocks() { return g_flocks; }
void RaiseAlarm(int group, float time)
{
    if (group > 0) g_alarm[group & 63] = time;
}
float LastAlarm(int group) { return group > 0 ? g_alarm[group & 63] : -1e9f; }

// ---------------------------------------------------------------------------------------------
// Setup / small services
// ---------------------------------------------------------------------------------------------
void WildAnimal::Setup(const SpeciesDef* d, uint32_t seed, int variantIndex)
{
    def = d;
    rng = seed * 2654435761u + 12345u;
    if (rng == 0) rng = 1;
    for (int i = 0; i < 3; ++i) Rnd();
    species = d->key;
    kind = d->kind;
    variant = static_cast<uint8_t>(variantIndex);
    bool baby = (d->model == Model::Deer || d->model == Model::Fox || d->model == Model::Rabbit || d->model == Model::Bear ||
                 d->model == Model::Panda || d->model == Model::Penguin) && Rnd() < 0.12f;
    scale = baby ? Rnd(0.58f, 0.68f) : Rnd(0.93f, 1.07f);
    radius = d->radius * scale;
    height = d->height * scale;
    maxHealth = health = (d->kind == EntityKind::Bug) ? 1.0f : 12.0f;
    sex = (d->model == Model::Deer && !baby && Rnd() < 0.45f) ? 1 : 0;
    animOff = Rnd(0.0f, 100.0f);
    callTimer = d->callEvery > 0 ? Rnd(1.0f, 1.0f + d->callEvery) : 1e9f;
    blinkTimer = Rnd(1.0f, 5.0f);
    despawnDistance = 110.0f;
    yaw = Rnd(-PI_, PI_);
    heading = yaw;
    sleepTimer = Rnd(30.0f, 100.0f);
    lookTimer = Rnd(0.5f, 3.0f);
    breathTimer = Rnd(1.0f, 3.0f);
}

bool WildAnimal::Likes(ItemId food) const
{
    if (food == ITEM_NONE || !def) return false;
    for (int i = 0; i < 4 && def->foods[i]; ++i)
        if (Items::Find(def->foods[i]) == food) return true;
    return false;
}

bool WildAnimal::Feedable() const
{
    if (state == AState::Flee) return false;
    if (state == AState::Fly && !tame && !befriended) return false;
    return true;
}

std::string WildAnimal::DisplayName() const { return def ? def->name : species; }

void WildAnimal::SetState(AState s, float timer)
{
    state = s;
    stateTimer = timer;
}

bool WildAnimal::Unseen(const GameContext& ctx) const
{
    Vec3 pp = ctx.player->Position();
    Vec3 d = pos - pp;
    float dist = std::sqrt(d.x * d.x + d.z * d.z);
    if (dist > 55.0f) return true;
    if (dist < 14.0f) return false;
    Vec3 look = ctx.player->LookDir();
    return (d.x * look.x + d.z * look.z) < 0.0f;
}

void WildAnimal::Call(GameContext& ctx, const char* suffix)
{
    if (!def || !def->sound[0]) return;
    callAmt = 1.0f;
    std::string cue = std::string(def->sound) + suffix;
    PostSound(cue.c_str(), pos + Vec3(0, height * 0.6f, 0), 0.8f, Rnd(0.92f, 1.1f) / std::max(0.7f, scale * 0.9f + 0.1f));
    (void)ctx;
}

void WildAnimal::Feed(GameContext& ctx)
{
    ++friendship;
    AddAffinity(def->key, 1);
    Vec3 head = pos + Vec3(0, height * 0.9f, 0);
    static const float pink[4] = {1.0f, 0.35f, 0.55f, 1.0f};
    if (ctx.particles) ctx.particles->SpawnBurst(ParticleType::Heart, head, 4, pink, 0.8f, 0.2f, 1.4f, 1.0f, 0.3f);
    Call(ctx, ".happy");
    ctx.Post(GameEventType::AnimalFed, def->key, id);
    int need = std::max(1, def->befriendFeeds - Affinity(def->key) / 12);
    if (!befriended && friendship >= need)
    {
        befriended = true;
        ctx.Post(GameEventType::AnimalBefriended, def->key, id);
        ctx.Toast(std::string("The ") + def->name + " trusts you now!", 0xFFB9A6FFu);
        static const float gold[4] = {1.0f, 0.8f, 0.4f, 1.0f};
        if (ctx.particles)
        {
            ctx.particles->SpawnBurst(ParticleType::Heart, head, 8, pink, 1.4f, 0.26f, 1.8f, 1.2f, 0.4f);
            ctx.particles->SpawnBurst(ParticleType::Sparkle, head, 10, gold, 1.6f, 0.16f, 1.2f, 1.0f, 0.4f);
        }
    }
    if (def->model != Model::Songbird && def->model != Model::Gull && def->model != Model::Owl && def->model != Model::Bat &&
        def->model != Model::Butterfly && def->model != Model::Dragonfly)
    {
        if (befriended) followTimer = 60.0f;
        if (state != AState::OnTree && state != AState::Climb && state != AState::Descend)
        {
            SetState(AState::Eat, 1.6f);
            if (state == AState::Eat) vel.x = vel.z = 0.0f;
        }
    }
    alertCool = 6.0f;
}

void WildAnimal::Pet(GameContext& ctx)
{
    static const float pink[4] = {1.0f, 0.4f, 0.6f, 1.0f};
    Vec3 head = pos + Vec3(0, height * 0.95f, 0);
    if (befriended || tame)
    {
        if (ctx.particles) ctx.particles->SpawnBurst(ParticleType::Heart, head, 3, pink, 0.7f, 0.18f, 1.3f, 1.0f, 0.2f);
        Call(ctx, ".happy");
        followTimer = std::max(followTimer, 40.0f);
        earFlick = 1.0f;
        tailWag = 1.0f;
    }
    else if (friendship > 0)
    {
        if (ctx.particles) ctx.particles->SpawnBurst(ParticleType::Heart, head, 1, pink, 0.5f, 0.15f, 1.0f, 1.0f, 0.1f);
        earFlick = 1.0f;
    }
}

bool WildAnimal::Interact(GameContext& ctx)
{
    if (!def) return false;
    if (!(befriended || tame || friendship > 0)) return false;
    Pet(ctx);
    return true;
}

void WildAnimal::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    // Cozy world: animals are startled, never killed.
    hitFlash = 1.0f;
    health = std::max(1.0f, health - dmg.amount);
    if (!def) return;
    friendship = 0;
    befriended = false;
    followTimer = 0.0f;
    Call(ctx, ".hurt");
    PlayerInfo pl = ReadPlayer(ctx);
    Vec3 away = pos - dmg.from;
    away.y = 0.0f;
    if (Length(away) > 0.01f) pl.dirTo = Normalize(away) * -1.0f;
    if (def->kind == EntityKind::Bug)
    {
        vel += Normalize(away) * 3.0f + Vec3(0, 2.0f, 0);
        return;
    }
    tame = false;
    pinned = false;
    if (state == AState::Hang) hanging = false;
    StartFlee(ctx, pl);
    vel += Normalize(away) * 2.0f;
}

// ---------------------------------------------------------------------------------------------
// Environment / player reading
// ---------------------------------------------------------------------------------------------
WildAnimal::PlayerInfo WildAnimal::ReadPlayer(const GameContext& ctx) const
{
    PlayerInfo pl;
    pl.pos = ctx.player->Position();
    pl.eye = ctx.player->EyePosition();
    float dx = pl.pos.x - pos.x, dz = pl.pos.z - pos.z;
    pl.dist = std::sqrt(dx * dx + dz * dz);
    pl.dy = pl.pos.y - pos.y;
    pl.dirTo = pl.dist > 1e-4f ? Vec3(dx / pl.dist, 0.0f, dz / pl.dist) : Vec3(0, 0, 1);
    Vec3 pv = ctx.player->Velocity();
    pl.speed = std::sqrt(pv.x * pv.x + pv.z * pv.z);
    pl.sprint = ctx.player->IsSprinting();
    pl.sneak = ctx.input && ctx.input->keyDown[0x10] && !ctx.player->IsFlying();
    pl.stealth = pl.sprint ? 1.7f : pl.sneak ? 0.45f : (pl.speed < 0.4f ? 0.75f : 1.0f);
    return pl;
}

bool WildAnimal::WantsSleep(const Env& env) const
{
    if (env.underground) return false;
    switch (def->model)
    {
    case Model::Bear: return env.night || env.winter;
    case Model::Koala: return std::fmod(Time() * 0.011f + animOff, 1.0f) < 0.62f;
    case Model::Fox: return false;
    default: break;
    }
    return (def->flags & SF_DIURNAL) && env.night;
}

// ---------------------------------------------------------------------------------------------
// Main update
// ---------------------------------------------------------------------------------------------
void WildAnimal::Update(GameContext& ctx, float dt)
{
    if (!def || !ctx.world || !ctx.player) return;
    // LOD: far animals update less often (accumulated dt keeps the movement correct).
    {
        Vec3 pp = ctx.player->Position();
        float dx = pos.x - pp.x, dz = pos.z - pp.z;
        float d2 = dx * dx + dz * dz;
        int every = d2 > 80.0f * 80.0f ? 6 : d2 > 48.0f * 48.0f ? 3 : 1;
        lodAcc += dt;
        if (every > 1 && (++lodTick % every) != 0) return;
        dt = std::min(lodAcc, 0.15f);
        lodAcc = 0.0f;
    }
    if (dt <= 0.0f) return;

    Env env;
    env.tod = ctx.calendar ? ctx.calendar->timeOfDay : 0.5f;
    env.night = env.tod < 0.23f || env.tod > 0.82f;
    env.rain = ctx.weather ? ctx.weather->Rain() : 0.0f;
    env.winter = ctx.calendar && ctx.calendar->season == Season::Winter;
    env.underground = (ctx.dimension != Dimension::Surface && ctx.dimension != Dimension::Sky) || ctx.region == Region::Caves;
    PlayerInfo pl = ReadPlayer(ctx);

    m_lastPos = pos;
    UpdateCommon(ctx, dt, pl, env);
    switch (def->model)
    {
    case Model::Songbird:
    case Model::Gull: UpdateBird(ctx, dt, pl, env); break;
    case Model::Owl: UpdateOwl(ctx, dt, pl, env); break;
    case Model::Bat: UpdateBat(ctx, dt, pl, env); break;
    case Model::Butterfly:
    case Model::Dragonfly: UpdateButterfly(ctx, dt, pl, env); break;
    default:
        if (state == AState::Climb || state == AState::OnTree || state == AState::Descend) UpdateTree(ctx, dt, pl, env);
        else UpdateLand(ctx, dt, pl, env);
        break;
    }
    SmoothPose(dt);
}

void WildAnimal::UpdateCommon(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    if (Rnd() < dt * 0.3f) earFlick = 1.0f;
    if (Rnd() < dt * 0.15f) tailWag = 1.0f;
    tailWag = std::max(0.0f, tailWag - dt * 0.6f);
    // calls: diurnal species by day, nocturnal at night, frogs more in rain and at night
    callTimer -= dt;
    if (callTimer <= 0.0f)
    {
        float every = def->callEvery > 0 ? def->callEvery : 1e9f;
        if (def->model == Model::Frog) every *= Lerp(1.0f, 0.4f, std::max(env.rain, env.night ? 1.0f : 0.0f));
        callTimer = Rnd(0.5f, 1.5f) * every;
        bool timeOk = env.underground || ((def->flags & SF_NOCTURNAL) ? env.night : (def->model == Model::Frog || !env.night));
        if (timeOk && pl.dist < 55.0f && state != AState::Sleep && state != AState::Flee && state != AState::Hang)
            Call(ctx);
    }
    callAmt = std::max(0.0f, callAmt - dt * (def->model == Model::Frog ? 0.7f : 2.5f));
    // blinking
    blinkTimer -= dt;
    if (blinkTimer <= 0.0f)
    {
        blink = 1.0f;
        blinkTimer = Rnd(2.0f, 6.0f);
    }
    else
        blink = std::max(0.0f, blink - dt * 8.0f);
    if (state == AState::Sleep || (state == AState::Perch && def->model == Model::Owl && !env.night)) blink = 1.0f;
    // visible breath in the cold
    if (ctx.particles && pl.dist < 24.0f && state != AState::Sleep && (def->flags & SF_FLIER) == 0 && def->kind == EntityKind::Animal)
    {
        m_breath -= dt;
        if (m_breath <= 0.0f)
        {
            m_breath = Rnd(2.2f, 3.6f);
            Region r = ctx.region;
            if (r == Region::Snow || r == Region::SnowyPeaks || r == Region::Taiga || (env.winter && ctx.dimension == Dimension::Surface))
            {
                static const float white[4] = {0.95f, 0.97f, 1.0f, 0.5f};
                Vec3 fwd(std::sin(yaw), 0.0f, std::cos(yaw));
                Vec3 p = pos + fwd * (radius + 0.15f) + Vec3(0, height * 0.75f, 0);
                ctx.particles->SpawnBurst(ParticleType::Breath, p, 1, white, 0.35f, 0.2f, 1.1f, 0.3f, 0.02f);
            }
        }
    }
}

void WildAnimal::SmoothPose(float dt)
{
    m_wantLie = Clamp(m_wantLie, 0.0f, 1.0f);
    lie += (m_wantLie - lie) * Damp(m_wantLie > lie ? 2.5f : 4.0f, dt);
    eatAmt += (m_wantEat - eatAmt) * Damp(6.0f, dt);
    stand += (m_wantStand - stand) * Damp(3.0f, dt);
    sit += (m_wantSit - sit) * Damp(4.0f, dt);
    alertAmt += (m_wantAlert - alertAmt) * Damp(8.0f, dt);
    crouch += (m_wantCrouch - crouch) * Damp(9.0f, dt);
    float sp = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    if (m_kinSpeed > 0.0f) sp = std::max(sp, m_kinSpeed);
    float mt = Saturate(sp / std::max(0.1f, def->run * 0.9f));
    moveAmt += (mt - moveAmt) * Damp(8.0f, dt);
    runAmt = Saturate((sp - def->walk * 1.1f) / std::max(0.5f, def->run - def->walk * 1.1f));
    float strideLen = height * 1.1f + 0.4f;
    walkPhase += sp * dt * TAU_ / strideLen * (state == AState::Descend ? -1.0f : 1.0f);
    if (walkPhase > 1000.0f) walkPhase -= 1000.0f * 0.0f + TAU_ * 100.0f;
    bool airborne = (def->flags & SF_FLIER) ? (state != AState::Perch && state != AState::Hang && state != AState::Rest) : !onGround && m_kinSpeed <= 0.0f;
    air += ((airborne ? 1.0f : 0.0f) - air) * Damp(airborne ? 14.0f : 10.0f, dt);
    lookYaw += (lookYawGoal - lookYaw) * Damp(def->model == Model::Songbird ? 18.0f : 5.0f, dt);
    lookPitch += (lookPitchGoal - lookPitch) * Damp(5.0f, dt);
    earFlick = std::max(0.0f, earFlick - dt * 5.0f);
    wingPhase += dt * ((def->model == Model::Dragonfly) ? 60.0f : def->model == Model::Butterfly ? (state == AState::Rest ? 3.0f : 15.0f) :
                       def->model == Model::Bat ? 20.0f : def->model == Model::Gull ? 8.0f : def->model == Model::Owl ? 7.0f : 22.0f);
    if (wingPhase > 6000.0f) wingPhase -= TAU_ * 900.0f;
    m_kinSpeed = 0.0f;
}

void WildAnimal::LookAround(float dt, float amp)
{
    lookTimer -= dt;
    if (lookTimer <= 0.0f)
    {
        lookYawGoal = Rnd(-amp, amp);
        lookPitchGoal = Rnd(-0.15f, 0.25f);
        lookTimer = def->model == Model::Songbird ? Rnd(0.3f, 1.4f) : Rnd(1.2f, 4.0f);
    }
}

void WildAnimal::LookAt(const Vec3& p, float dt, float rate)
{
    float want = WrapAngle(std::atan2(p.x - pos.x, p.z - pos.z) - yaw);
    float lim = def->model == Model::Owl ? 2.7f : def->model == Model::Koala ? 2.3f : 1.0f;
    if (std::fabs(want) > lim && rate > 0.0f)
    {
        yaw = TurnToward(yaw, yaw + want, rate * dt);
        want = WrapAngle(std::atan2(p.x - pos.x, p.z - pos.z) - yaw);
    }
    lookYawGoal = Clamp(want, -lim, lim);
    float dist = std::max(0.5f, std::sqrt((p.x - pos.x) * (p.x - pos.x) + (p.z - pos.z) * (p.z - pos.z)));
    lookPitchGoal = Clamp(-std::atan2(p.y - (pos.y + height * 0.8f), dist), -0.5f, 0.5f);
    lookTimer = 0.5f;
}

void WildAnimal::Physics(GameContext& ctx, float dt, bool fly)
{
    MoveResult r = MoveBody(*ctx.world, pos, vel, HalfWidth(), height, dt, fly ? MoveMode::Fly : MoveMode::Walk, !fly);
    onGround = r.onGround;
    inWater = r.inWater;
}

void WildAnimal::Brake(float dt, float rate)
{
    float k = std::exp(-rate * dt);
    vel.x *= k;
    vel.z *= k;
}

bool WildAnimal::Hazard(const World& w, float yawDir, float ahead) const
{
    float hw = HalfWidth();
    float px = pos.x + std::sin(yawDir) * (hw + ahead), pz = pos.z + std::cos(yawDir) * (hw + ahead);
    int bx = FloorToInt(px), bz = FloorToInt(pz);
    if (!w.IsBlockLoaded(bx, bz)) return true;
    float g = FindGroundBelow(w, px, pos.y + 1.2f, pz, 5);
    if (g < -1e8f) return true;
    if (g < pos.y - 2.1f) return true;
    if (g > pos.y + 1.15f) return true;
    bool amphibious = (def->flags & SF_AMPHIBIOUS) != 0 && (state == AState::Slide || state == AState::Swim || state == AState::Flee || def->model == Model::Frog);
    if (!amphibious && IsWaterAt(w, bx, FloorToInt(g), bz)) return true;
    return false;
}

bool WildAnimal::PickWanderTarget(GameContext& ctx, float minR, float maxR)
{
    const World& w = *ctx.world;
    for (int i = 0; i < 4; ++i)
    {
        float ang = Rnd(0.0f, TAU_);
        float r = Rnd(minR, maxR);
        Vec3 c = pos + Vec3(std::sin(ang), 0, std::cos(ang)) * r;
        if (homeRadius > 0.0f)
        {
            Vec3 d = c - home;
            float dl = std::sqrt(d.x * d.x + d.z * d.z);
            if (dl > homeRadius) c = home + Vec3(d.x / dl, 0, d.z / dl) * homeRadius * Rnd(0.2f, 0.9f);
        }
        float gy = FindGroundBelow(w, c.x, pos.y + 2.0f, c.z, 6);
        if (gy < -1e8f || std::fabs(gy - pos.y) > 2.5f) continue;
        bool amph = (def->flags & SF_AMPHIBIOUS) != 0;
        if (!amph && IsWaterAt(w, FloorToInt(c.x), FloorToInt(gy), FloorToInt(c.z))) continue;
        target = Vec3(c.x, gy, c.z);
        hasTarget = true;
        return true;
    }
    hasTarget = false;
    return false;
}

// Walks / hops towards `goal` at `speed`. Returns true when arrived or when no safe way exists.
bool WildAnimal::WalkTo(GameContext& ctx, float dt, const Vec3& goal, float speed, bool avoidWater)
{
    (void)avoidWater;
    const World& w = *ctx.world;
    Vec3 to = goal - pos;
    to.y = 0.0f;
    float dist = Length(to);
    if (dist < 0.4f) return true;
    float want = std::atan2(to.x, to.z);
    // hazard avoidance: try the direct line, then steer around
    float ahead = 0.8f + speed * 0.25f;
    float chosen = want;
    if (Hazard(w, want, ahead))
    {
        bool found = false;
        static const float offs[] = {0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f};
        for (float o : offs)
            if (!Hazard(w, want + o, ahead))
            {
                chosen = want + o;
                found = true;
                break;
            }
        if (!found)
        {
            Brake(dt, 8.0f);
            return true;
        }
    }
    float turn = (def->model == Model::Rabbit || def->model == Model::Frog ? 9.0f : state == AState::Flee ? 7.0f : 4.0f) * dt;
    yaw = TurnToward(yaw, chosen, turn);
    float align = std::max(0.0f, std::cos(WrapAngle(chosen - yaw)));
    float fx = std::sin(yaw), fz = std::cos(yaw);
    const bool hopper = def->model == Model::Rabbit || def->model == Model::Frog;
    if (hopper)
    {
        if (onGround)
        {
            hopTimer -= dt;
            if (hopTimer <= 0.0f && align > 0.7f)
            {
                float burst = speed * (def->model == Model::Frog ? 2.1f : 1.8f);
                vel.x = fx * burst;
                vel.z = fz * burst;
                vel.y = def->model == Model::Frog ? 4.2f : (state == AState::Flee ? 5.4f : 4.4f);
                hopTimer = def->model == Model::Frog ? Rnd(0.5f, 1.2f) : (state == AState::Flee ? Rnd(0.05f, 0.15f) : Rnd(0.18f, 0.5f));
            }
            else
                Brake(dt, 14.0f);
        }
    }
    else
    {
        float accel = state == AState::Flee ? 10.0f : 5.0f;
        float k = Damp(accel, dt);
        float sp = speed * align;
        vel.x += (fx * sp - vel.x) * k;
        vel.z += (fz * sp - vel.z) * k;
    }
    return false;
}

void WildAnimal::StartFlee(GameContext& ctx, const PlayerInfo& pl)
{
    // Squirrels bolt for the nearest trunk.
    m_trunkGoal = false;
    if (def->model == Model::Squirrel)
    {
        int tx, tz;
        float by, ty;
        if (FindTrunk(*ctx.world, 14.0f, tx, tz, by, ty))
        {
            target = Vec3(tx + 0.5f, by, tz + 0.5f);
            trunkX = tx;
            trunkZ = tz;
            climbTop = ty;
            groundY = by;
            hasTarget = true;
            m_trunkGoal = true;
        }
    }
    SetState(AState::Flee, Rnd(4.0f, 7.0f));
    if (!m_trunkGoal)
    {
        float a = std::atan2(-pl.dirTo.x, -pl.dirTo.z) + Rnd(-0.5f, 0.5f);
        target = pos + Vec3(std::sin(a), 0, std::cos(a)) * 10.0f;
        hasTarget = true;
    }
    RaiseAlarm(group, ctx.time);
    // startle hop
    if (onGround && def->model != Model::Rabbit && def->model != Model::Frog && def->model != Model::Bear)
        vel.y = def->model == Model::Deer ? 4.2f : 3.2f;
    if (Rnd() < 0.5f) Call(ctx, ".hurt");
}

void WildAnimal::StartClimb(int tx, int tz, float baseY, float topY, const PlayerInfo& pl)
{
    (void)pl;
    trunkX = tx;
    trunkZ = tz;
    groundY = baseY;
    float lo = def->model == Model::Koala ? 3.0f : 4.0f, hi = def->model == Model::Koala ? 7.0f : 9.0f;
    climbTop = std::min(topY - 0.3f, baseY + Rnd(lo, hi));
    climbTop = std::max(climbTop, baseY + 2.0f);
    treeAng = std::atan2(pos.x - (tx + 0.5f), pos.z - (tz + 0.5f));
    vel = Vec3();
    SetState(AState::Climb, 60.0f);
}

bool WildAnimal::FindTrunk(const World& w, float radius, int& tx, int& tz, float& baseY, float& topY)
{
    for (int i = 0; i < 16; ++i)
    {
        float ang = Rnd(0.0f, TAU_);
        float r = Rnd(1.5f, radius);
        int x = FloorToInt(pos.x + std::sin(ang) * r), z = FloorToInt(pos.z + std::cos(ang) * r);
        if (!w.IsBlockLoaded(x, z)) continue;
        int y0 = FloorToInt(pos.y);
        for (int y = y0 - 1; y <= y0 + 2; ++y)
        {
            if (!IsLogBlock(static_cast<int>(w.GetBlock(x, y, z)))) continue;
            int by = y;
            while (by > 0 && IsLogBlock(static_cast<int>(w.GetBlock(x, by - 1, z)))) --by;
            int ty = y;
            while (ty < y + 30 && IsLogBlock(static_cast<int>(w.GetBlock(x, ty + 1, z)))) ++ty;
            if (ty - by < 3) break;
            tx = x;
            tz = z;
            baseY = static_cast<float>(by);
            topY = static_cast<float>(ty + 1);
            return true;
        }
    }
    return false;
}

void WildAnimal::SetPerch()
{
    SetState(AState::Perch, Rnd(2.0f, 8.0f));
    air = 0.0f;
    flap = 0.0f;
    vel = Vec3();
}

void WildAnimal::SetFlying()
{
    hasTarget = false;
    air = 1.0f;
    flap = 1.0f;
    heading = yaw;
    if (def->model == Model::Bat) SetState(AState::Fly, Rnd(14.0f, 36.0f));
    else if (def->model == Model::Owl) SetState(AState::Fly, 20.0f);
    else SetState(AState::Fly, Rnd(1.0f, 3.0f));
    if (def->model == Model::Butterfly || def->model == Model::Dragonfly) stateTimer = 0.0f;
}

void WildAnimal::SetBatHanging()
{
    SetState(AState::Hang, Rnd(25.0f, 70.0f));
    hanging = true;
    vel = Vec3();
    air = 0.0f;
}

void WildAnimal::SetDebugState(AState s)
{
    if (s == AState::Wander)
        SetState(AState::Idle, 0.0f);
    else if (s == AState::Slide || s == AState::Pounce)
        SetState(s, s == AState::Slide ? 2.0f : 2.4f);
    else
        SetState(s, 1e9f);
}

bool WildAnimal::PlaceOnTrunk(const World& w, float radius, bool high)
{
    int tx, tz;
    float by, ty;
    if (!FindTrunk(w, radius, tx, tz, by, ty)) return false;
    PlayerInfo none;
    StartClimb(tx, tz, by, ty, none);
    if (high)
    {
        pos.y = climbTop;
        SetState(AState::OnTree, Rnd(10.0f, 60.0f));
    }
    else
        pos.y = by + 0.05f;
    bodyPitch = -1.5f;
    float R = 0.5f + HalfWidth() * 0.9f + 0.04f;
    pos.x = tx + 0.5f + std::sin(treeAng) * R;
    pos.z = tz + 0.5f + std::cos(treeAng) * R;
    yaw = treeAng + PI_;
    return true;
}

float WildAnimal::StateIdleTime()
{
    return def->model == Model::Frog ? Rnd(1.5f, 6.0f) : Rnd(1.5f, 5.0f);
}

// ---------------------------------------------------------------------------------------------
// Land animals
// ---------------------------------------------------------------------------------------------
void WildAnimal::UpdateLand(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const SpeciesDef& d = *def;
    const World& w = *ctx.world;
    const Model mdl = d.model;
    const bool tameNow = tame || befriended;
    stateTimer -= dt;
    alertCool -= dt;
    followTimer -= dt;
    m_wantLie = m_wantEat = m_wantStand = m_wantSit = m_wantAlert = m_wantCrouch = 0.0f;

    // frog on a lily pad: kinematic until startled
    if (onPad)
    {
        pos.y = padY;
        vel = Vec3();
        if (!tameNow && pl.dist < d.fleeDist * pl.stealth * 1.3f)
        {
            onPad = false;
            vel = Vec3(pl.dirTo.x * -2.5f, 4.2f, pl.dirTo.z * -2.5f);
            SetState(AState::Flee, 2.0f);
        }
        else
        {
            if (Rnd() < dt * 0.3f) lookYawGoal = Rnd(-0.9f, 0.9f);
            if (stateTimer <= 0.0f) stateTimer = Rnd(1.0f, 4.0f);
            if (Rnd() < dt * 0.12f) Call(ctx);
            onGround = true;
            return;
        }
    }

    float alertR = d.alertDist * pl.stealth, fleeR = d.fleeDist * pl.stealth;
    {
        float fam = Saturate(static_cast<float>(Affinity(d.key)) / 40.0f) * 0.35f + (friendship > 0 ? 0.2f : 0.0f);
        alertR *= 1.0f - fam;
        fleeR *= 1.0f - fam;
    }
    const bool near3d = std::fabs(pl.dy) < 9.0f;
    const bool calm = state == AState::Idle || state == AState::Wander || state == AState::Graze || state == AState::Sit ||
                      state == AState::Roll || state == AState::Pounce;

    // ---- threat reactions ----
    if (!tameNow && near3d)
    {
        if (state == AState::Sleep)
        {
            if (pl.dist < std::max(fleeR, 1.5f) * 0.6f || (mdl == Model::Bear && pl.dist < 3.0f && !pl.sneak))
            {
                SetState(AState::Alert, 1.5f);
                alertCool = 0.0f;
            }
        }
        else if (state != AState::Flee)
        {
            if (fleeR > 0.0f && pl.dist < fleeR && (pl.dist < fleeR * 0.7f || pl.speed > 0.5f || pl.sprint))
                StartFlee(ctx, pl);
            else if (group && ctx.time - LastAlarm(group) < 0.25f && pl.dist < 45.0f && state != AState::Alert)
                StartFlee(ctx, pl);
            else if (alertR > 0.0f && pl.dist < alertR && alertCool <= 0.0f && (calm || state == AState::Eat))
            {
                if (mdl == Model::Bear)
                    SetState(AState::Stand, Rnd(5.0f, 9.0f));
                else if (Rnd() < d.curiosity && pl.dist > fleeR * 1.3f)
                    SetState(AState::Curious, Rnd(6.0f, 12.0f));
                else
                    SetState(AState::Alert, Rnd(1.8f, 3.5f));
            }
        }
    }

    // ---- befriended: follow the player for a while ----
    if (tameNow && befriended && followTimer > 0.0f && pl.dist < 40.0f && state != AState::Sleep && state != AState::Eat)
        if (state != AState::Follow) SetState(AState::Follow, 1.0f);

    float speedCmd = 0.0f;
    bool moving = false;

    switch (state)
    {
    case AState::Idle:
    {
        Brake(dt, 6.0f);
        LookAround(dt, 0.9f);
        if (mdl == Model::Rabbit && m_nextSwitch > 0.0f) m_wantStand = 1.0f;
        if (mdl == Model::Frog && Rnd() < dt * 0.15f) Call(ctx);
        if (stateTimer <= 0.0f)
        {
            m_nextSwitch = 0.0f;
            float r = Rnd();
            if (forceRun && PickWanderTarget(ctx, 2.0f, 4.0f))
                SetState(AState::Wander, 6.0f);
            else if (WantsSleep(env) && pl.dist > 3.0f)
                SetState(AState::Sleep, Rnd(8.0f, 20.0f));
            else if (mdl == Model::Deer)
            {
                if (r < 0.4f) SetState(AState::Graze, Rnd(4.0f, 9.0f));
                else if (r < 0.88f && PickWanderTarget(ctx, 4.0f, 14.0f)) SetState(AState::Wander, 14.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Rabbit)
            {
                if (r < 0.3f) SetState(AState::Graze, Rnd(3.0f, 7.0f));
                else if (r < 0.45f)
                {
                    m_nextSwitch = 1.0f;
                    stateTimer = Rnd(2.0f, 4.0f);
                }
                else if (r < 0.9f && PickWanderTarget(ctx, 2.0f, 8.0f)) SetState(AState::Wander, 10.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Fox)
            {
                if (r < 0.2f && (pl.dist > 9.0f || tame)) { SetState(AState::Pounce, 2.4f); m_leapTimer = 0.0f; }
                else if (r < 0.32f) SetState(AState::Sit, Rnd(4.0f, 9.0f));
                else if (r < 0.4f && pl.dist > 20.0f) SetState(AState::Sleep, Rnd(15.0f, 35.0f));
                else if (r < 0.85f && PickWanderTarget(ctx, 4.0f, 16.0f)) SetState(AState::Wander, 14.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Squirrel)
            {
                int tx, tz;
                float by, ty;
                if (r < 0.3f) SetState(AState::Graze, Rnd(3.0f, 6.0f));
                else if (r < 0.5f && FindTrunk(w, 10.0f, tx, tz, by, ty))
                {
                    trunkX = tx, trunkZ = tz, climbTop = ty, groundY = by;
                    target = Vec3(tx + 0.5f, by, tz + 0.5f);
                    hasTarget = true;
                    m_trunkGoal = true;
                    SetState(AState::Wander, 10.0f);
                }
                else if (r < 0.9f && PickWanderTarget(ctx, 3.0f, 10.0f)) SetState(AState::Wander, 10.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Bear)
            {
                if (r < 0.3f) SetState(AState::Graze, Rnd(5.0f, 10.0f));
                else if (r < 0.75f && PickWanderTarget(ctx, 5.0f, 18.0f)) SetState(AState::Wander, 20.0f);
                else stateTimer = StateIdleTime() + 2.0f;
            }
            else if (mdl == Model::Panda)
            {
                if (r < 0.5f) SetState(AState::Sit, Rnd(10.0f, 24.0f));
                else if (r < 0.62f) SetState(AState::Roll, 2.6f);
                else if (r < 0.9f && PickWanderTarget(ctx, 3.0f, 10.0f)) SetState(AState::Wander, 14.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Penguin)
            {
                if (r < 0.25f)
                {
                    // belly slide, towards water if there is some nearby
                    float bestA = Rnd(0.0f, TAU_);
                    for (int i = 0; i < 10; ++i)
                    {
                        float a = Rnd(0.0f, TAU_), rr = Rnd(5.0f, 13.0f);
                        float px = pos.x + std::sin(a) * rr, pz = pos.z + std::cos(a) * rr;
                        float g = FindGroundBelow(w, px, pos.y + 2.0f, pz, 5);
                        if (g > -1e8f && IsWaterAt(w, FloorToInt(px), FloorToInt(g), FloorToInt(pz)))
                        {
                            bestA = a;
                            break;
                        }
                    }
                    home = pos;
                    heading = bestA;
                    SetState(AState::Slide, Rnd(1.6f, 2.6f));
                }
                else if (r < 0.8f && PickWanderTarget(ctx, 3.0f, 12.0f)) SetState(AState::Wander, 14.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Frog)
            {
                if (r < 0.5f && PickWanderTarget(ctx, 1.0f, 4.0f)) SetState(AState::Wander, 6.0f);
                else stateTimer = StateIdleTime();
            }
            else if (mdl == Model::Koala)
            {
                int tx, tz;
                float by, ty;
                if (FindTrunk(w, 16.0f, tx, tz, by, ty))
                {
                    trunkX = tx, trunkZ = tz, climbTop = ty, groundY = by;
                    target = Vec3(tx + 0.5f, by, tz + 0.5f);
                    hasTarget = true;
                    m_trunkGoal = true;
                    SetState(AState::Wander, 30.0f);
                }
                else if (r < 0.5f && PickWanderTarget(ctx, 2.0f, 8.0f)) SetState(AState::Wander, 20.0f);
                else stateTimer = StateIdleTime() + 3.0f;
            }
            else
                stateTimer = StateIdleTime();
        }
        break;
    }
    case AState::Wander:
    {
        if (!hasTarget)
        {
            SetState(AState::Idle, StateIdleTime());
            break;
        }
        float sp = forceRun ? d.run * 0.7f : d.walk;
        bool arrived = WalkTo(ctx, dt, target, sp);
        speedCmd = sp;
        moving = true;
        if (m_trunkGoal)
        {
            Vec3 dd = target - pos;
            if (dd.x * dd.x + dd.z * dd.z < 1.1f * 1.1f)
            {
                StartClimb(trunkX, trunkZ, groundY, climbTop, pl);
                m_trunkGoal = false;
                break;
            }
        }
        if (arrived || stateTimer <= 0.0f || stuckTimer > 1.2f)
        {
            hasTarget = false;
            m_trunkGoal = false;
            SetState(AState::Idle, forceRun ? 0.05f : StateIdleTime());
        }
        break;
    }
    case AState::Graze:
        Brake(dt, 8.0f);
        m_wantEat = 1.0f;
        if (mdl == Model::Squirrel) m_wantSit = 1.0f;
        if (stateTimer <= 0.0f) SetState(AState::Idle, Rnd(0.5f, 2.0f));
        break;
    case AState::Sit:
        Brake(dt, 8.0f);
        m_wantSit = 1.0f;
        if (mdl == Model::Panda) m_wantEat = 1.0f;
        else LookAround(dt, 1.0f);
        if (stateTimer <= 0.0f) SetState(AState::Idle, Rnd(0.5f, 2.0f));
        break;
    case AState::Roll:
    {
        Brake(dt, 8.0f);
        spin += dt * TAU_ / 2.4f;
        if (stateTimer <= 0.0f)
        {
            spin = 0.0f;
            SetState(AState::Idle, Rnd(1.0f, 3.0f));
        }
        break;
    }
    case AState::Alert:
        Brake(dt, 9.0f);
        m_wantAlert = 1.0f;
        if (!(def->model == Model::Koala)) LookAt(pl.pos + Vec3(0, 1.5f, 0), dt, 3.5f);
        if (stateTimer <= 0.0f)
        {
            alertCool = Rnd(5.0f, 10.0f);
            SetState(AState::Idle, Rnd(0.8f, 2.0f));
        }
        break;
    case AState::Stand:
        Brake(dt, 9.0f);
        m_wantStand = 1.0f;
        m_wantAlert = 1.0f;
        LookAt(pl.pos + Vec3(0, 1.5f, 0), dt, 2.5f);
        if (stateTimer <= 0.0f || pl.dist > std::max(alertR, 10.0f) * 1.2f)
        {
            alertCool = Rnd(10.0f, 18.0f);
            SetState(AState::Idle, Rnd(0.8f, 2.0f));
        }
        break;
    case AState::Curious:
    {
        m_wantAlert = 0.6f;
        float stopAt = std::max(2.5f, fleeR * 1.2f);
        if (pl.dist > stopAt)
        {
            WalkTo(ctx, dt, pl.pos, d.walk * 1.1f);
            speedCmd = d.walk;
            moving = true;
        }
        else
        {
            Brake(dt, 7.0f);
            if (mdl == Model::Fox) m_wantSit = 0.7f;
        }
        LookAt(pl.pos + Vec3(0, 1.4f, 0), dt, 2.0f);
        if (stateTimer <= 0.0f || pl.dist > alertR * 1.3f)
        {
            alertCool = Rnd(8.0f, 14.0f);
            SetState(AState::Idle, Rnd(1.0f, 3.0f));
        }
        break;
    }
    case AState::Pounce:
    {
        // crouch (wiggle), leap, land
        if (stateTimer > 1.7f)
        {
            Brake(dt, 10.0f);
            m_wantCrouch = 1.0f;
            if (m_leapTimer == 0.0f)
            {
                float a = Rnd(0.0f, TAU_);
                if (tame) a = std::atan2(pl.dirTo.x, pl.dirTo.z) + Rnd(-0.4f, 0.4f);
                heading = a;
            }
            m_leapTimer = 1.0f;
            yaw = TurnToward(yaw, heading, 3.0f * dt);
        }
        else if (m_leapTimer > 0.0f)
        {
            m_leapTimer = -1.0f;
            if (!Hazard(w, yaw, 2.5f) && onGround)
            {
                vel.x = std::sin(yaw) * 4.2f;
                vel.z = std::cos(yaw) * 4.2f;
                vel.y = 5.2f;
            }
        }
        else if (onGround)
        {
            Brake(dt, 7.0f);
            if (stateTimer < 1.2f) SetState(AState::Idle, Rnd(1.0f, 2.0f));
        }
        break;
    }
    case AState::Sleep:
    {
        Brake(dt, 10.0f);
        m_wantLie = 1.0f;
        lookYawGoal = 0.0f;
        lookPitchGoal = 0.0f;
        zTimer -= dt;
        if (zTimer <= 0.0f && ctx.particles && pl.dist < 28.0f)
        {
            zTimer = Rnd(1.6f, 2.4f);
            static const float zz[4] = {0.62f, 0.78f, 1.0f, 0.7f};
            Vec3 p = pos + Vec3(std::sin(yaw) * radius, height * 0.55f, std::cos(yaw) * radius);
            ctx.particles->SpawnBurst(ParticleType::Glow, p, 1, zz, 0.15f, 0.16f, 2.2f, 0.45f, 0.02f);
        }
        if (stateTimer <= 0.0f && !WantsSleep(env)) SetState(AState::Idle, Rnd(1.0f, 4.0f));
        else if (stateTimer <= 0.0f) stateTimer = Rnd(5.0f, 15.0f);
        break;
    }
    case AState::Eat:
        Brake(dt, 8.0f);
        m_wantEat = 1.0f;
        LookAt(pl.pos + Vec3(0, 1.4f, 0), dt, 2.0f);
        if (stateTimer <= 0.0f) SetState(befriended ? AState::Follow : AState::Idle, 1.0f);
        break;
    case AState::Follow:
    {
        if (!befriended || followTimer <= 0.0f || pl.dist > 45.0f)
        {
            SetState(AState::Idle, Rnd(0.5f, 2.0f));
            break;
        }
        if (pl.dist > 3.2f)
        {
            float sp = pl.dist > 9.0f ? d.run * 0.8f : d.walk * 1.4f;
            WalkTo(ctx, dt, pl.pos, sp);
            speedCmd = sp;
            moving = true;
        }
        else
        {
            Brake(dt, 7.0f);
            LookAt(pl.pos + Vec3(0, 1.4f, 0), dt, 3.0f);
            if (mdl == Model::Panda || mdl == Model::Fox) m_wantSit = 0.6f;
        }
        break;
    }
    case AState::Slide:
    {
        // belly toboggan: launch, glide with friction, then paddle on
        yaw = TurnToward(yaw, heading, 6.0f * dt);
        float sp = std::sqrt(vel.x * vel.x + vel.z * vel.z);
        if (onGround || inWater)
        {
            float want = Clamp(stateTimer * 2.6f, 0.0f, 5.0f);
            if (sp < want)
            {
                vel.x += std::sin(yaw) * 14.0f * dt;
                vel.z += std::cos(yaw) * 14.0f * dt;
            }
        }
        if (Hazard(w, yaw, 1.2f) && !inWater)
        {
            // cliff or wall: stop sliding
            vel.x *= 0.5f;
            vel.z *= 0.5f;
            stateTimer = std::min(stateTimer, 0.3f);
        }
        bodyPitch += (1.45f - bodyPitch) * Damp(10.0f, dt);
        if (inWater)
        {
            SetState(AState::Swim, Rnd(6.0f, 12.0f));
            heading = yaw;
        }
        else if (stateTimer <= 0.0f)
            SetState(AState::Idle, Rnd(1.5f, 3.5f));
        break;
    }
    case AState::Swim:
    {
        bodyPitch += (1.2f - bodyPitch) * Damp(6.0f, dt);
        if (stateTimer > 0.0f)
        {
            heading += Rnd(-1.0f, 1.0f) * dt * 2.0f;
            if (Hazard(w, heading, 1.5f)) heading += 1.5f * dt * 4.0f;
        }
        else
        {
            // head back to where the slide started
            Vec3 dd = home - pos;
            heading = std::atan2(dd.x, dd.z);
        }
        yaw = TurnToward(yaw, heading, 3.0f * dt);
        float sp = 1.6f;
        vel.x += (std::sin(yaw) * sp - vel.x) * Damp(3.0f, dt);
        vel.z += (std::cos(yaw) * sp - vel.z) * Damp(3.0f, dt);
        moving = true;
        speedCmd = sp;
        if (!inWater && stateTimer <= 0.0f)
            SetState(AState::Idle, Rnd(1.0f, 3.0f));
        else if (!inWater && onGround && stateTimer > 0.0f && Rnd() < dt * 0.5f)
            SetState(AState::Idle, 0.5f);
        break;
    }
    case AState::Flee:
    {
        m_wantAlert = 1.0f;
        float sp = d.run * (mdl == Model::Bear ? 0.8f : 1.0f);
        if (!hasTarget)
        {
            float a = std::atan2(-pl.dirTo.x, -pl.dirTo.z);
            target = pos + Vec3(std::sin(a), 0, std::cos(a)) * 8.0f;
            hasTarget = true;
        }
        bool arrived = WalkTo(ctx, dt, target, sp);
        speedCmd = sp;
        moving = true;
        if (m_trunkGoal)
        {
            Vec3 dd = target - pos;
            if (dd.x * dd.x + dd.z * dd.z < 1.1f * 1.1f)
            {
                StartClimb(trunkX, trunkZ, groundY, climbTop, pl);
                m_trunkGoal = false;
                break;
            }
        }
        else if (arrived || (pl.dist < std::max(fleeR * 1.4f, 4.0f) && stateTimer > 0.0f && Rnd() < dt * 1.5f))
        {
            // re-aim directly away from the player
            float a = std::atan2(-pl.dirTo.x, -pl.dirTo.z) + Rnd(-0.6f, 0.6f);
            target = pos + Vec3(std::sin(a), 0, std::cos(a)) * 9.0f;
        }
        if (stateTimer <= 0.0f || (pl.dist > std::max(fleeR * 2.4f, 18.0f) && !m_trunkGoal) || stuckTimer > 1.5f)
        {
            hasTarget = false;
            m_trunkGoal = false;
            alertCool = 0.0f;
            SetState(AState::Alert, Rnd(2.0f, 4.0f)); // look back from a safe distance
        }
        break;
    }
    default:
        SetState(AState::Idle, 1.0f);
        break;
    }

    // slow body-pitch return unless a state drives it (belly slide / swim)
    if (state != AState::Slide && state != AState::Swim) bodyPitch += (0.0f - bodyPitch) * Damp(6.0f, dt);

    // pinned (debug / pets): stay near home
    if (pinned && homeRadius > 0.0f && state == AState::Wander) hasTarget = hasTarget && (target - home).x * (target - home).x < 1e6f;

    // stuck detection: commanded to move but not getting anywhere
    if (moving)
    {
        float hs = std::sqrt(vel.x * vel.x + vel.z * vel.z);
        if (hs < 0.25f * speedCmd && onGround && (mdl != Model::Rabbit && mdl != Model::Frog)) stuckTimer += dt;
        else stuckTimer = std::max(0.0f, stuckTimer - dt * 2.0f);
    }
    else
        stuckTimer = 0.0f;

    Physics(ctx, dt, false);
    // frogs & penguins that end up swimming bob along; everything else must not drown: nudge out of deep water
    if (inWater && !(d.flags & SF_AMPHIBIOUS) && state != AState::Flee)
    {
        Vec3 dd = home - pos;
        dd.y = 0;
        if (Length(dd) > 1.0f && Rnd() < dt * 2.0f)
        {
            target = home;
            hasTarget = true;
            if (state == AState::Idle) SetState(AState::Wander, 10.0f);
        }
    }
    if (Rnd() < dt * 0.02f && !pinned && state == AState::Idle) home = pos;
}

// ---------------------------------------------------------------------------------------------
// Trunk climbing (squirrel / koala): kinematic movement around a trunk, hiding from the player
// ---------------------------------------------------------------------------------------------
void WildAnimal::UpdateTree(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const World& w = *ctx.world;
    const bool koala = def->model == Model::Koala;
    stateTimer -= dt;
    m_wantLie = m_wantEat = m_wantStand = m_wantSit = m_wantAlert = m_wantCrouch = 0.0f;
    const float cx = trunkX + 0.5f, cz = trunkZ + 0.5f;
    const float R = 0.5f + HalfWidth() * 0.9f + 0.04f;
    const float climbSpd = koala ? 0.9f : 2.6f;
    const bool tameNow = tame || befriended;

    // is the trunk still there?
    int checkY = FloorToInt(pos.y + 0.3f);
    if (!IsLogBlock(static_cast<int>(w.GetBlock(trunkX, checkY, trunkZ))) && !IsLogBlock(static_cast<int>(w.GetBlock(trunkX, checkY - 1, trunkZ))))
    {
        bodyPitch = 0.0f;
        SetState(AState::Idle, 1.0f);
        vel = Vec3(0, 0, 0);
        onGround = false;
        Physics(ctx, dt, false);
        return;
    }
    // keep the body hidden behind the trunk: slide round to the side facing away from the player
    float hideTarget = std::atan2(-(pl.pos.x - cx), -(pl.pos.z - cz));
    if (state == AState::OnTree && !tameNow && pl.dist < 14.0f)
        treeAng = TurnToward(treeAng, hideTarget, (koala ? 0.5f : 1.8f) * dt);

    bodyPitch += (-1.5f - bodyPitch) * Damp(10.0f, dt);
    if (state == AState::Climb)
    {
        pos.y += climbSpd * dt;
        m_kinSpeed = climbSpd;
        if (pos.y >= climbTop)
        {
            pos.y = climbTop;
            SetState(AState::OnTree, koala ? Rnd(60.0f, 200.0f) : Rnd(8.0f, 20.0f));
        }
    }
    else if (state == AState::Descend)
    {
        pos.y -= climbSpd * dt;
        m_kinSpeed = climbSpd;
        if (pos.y <= groundY + 0.05f)
        {
            pos.y = groundY + 0.05f;
            // step off the trunk onto the ground
            pos.x = cx + std::sin(treeAng) * (R + 0.5f);
            pos.z = cz + std::cos(treeAng) * (R + 0.5f);
            bodyPitch = 0.0f;
            vel = Vec3();
            yaw = treeAng;
            SetState(AState::Idle, Rnd(1.0f, 3.0f));
            alertCool = 4.0f;
            Physics(ctx, dt, false);
            return;
        }
    }
    else // OnTree
    {
        bool sleepy = koala && WantsSleep(env);
        if (sleepy) m_wantLie = 0.5f;
        else if (!koala)
        {
            m_wantEat = Rnd() < 0.5f ? m_wantEat : 1.0f;
            if (std::fmod(Time(), 6.0f) < 2.5f) m_wantEat = 1.0f;
        }
        if (!sleepy) LookAround(dt, 0.8f);
        if (!tameNow && pl.dist < 14.0f && !koala) LookAt(pl.pos + Vec3(0, 1.4f, 0), dt, 0.0f);
        if (koala && pl.dist < 12.0f && !tameNow) LookAt(pl.pos + Vec3(0, 1.4f, 0), dt, 0.0f);
        // sneaked up on / coming too close: squirrels hurry round or up
        if (!koala && !tameNow && pl.dist < 3.5f && pos.y < climbTop + 2.0f)
        {
            float topY = climbTop + 2.5f;
            int ty = FloorToInt(pos.y) + 1;
            if (IsLogBlock(static_cast<int>(w.GetBlock(trunkX, ty, trunkZ))) && pos.y < topY)
            {
                pos.y += climbSpd * 0.9f * dt;
                m_kinSpeed = climbSpd * 0.9f;
            }
        }
        if (stateTimer <= 0.0f && !sleepy) SetState(AState::Descend, 30.0f);
        else if (stateTimer <= 0.0f) stateTimer = Rnd(30.0f, 90.0f);
    }
    pos.x = cx + std::sin(treeAng) * R;
    pos.z = cz + std::cos(treeAng) * R;
    yaw = treeAng + PI_;
    vel = Vec3();
    onGround = false;
    if (koala && state == AState::OnTree && m_wantLie > 0.0f) blink = 1.0f;
}

// ---------------------------------------------------------------------------------------------
// Flyers
// ---------------------------------------------------------------------------------------------
namespace
{
// Sets velocity from a heading / speed / target altitude and applies a gentle bank.
void FlyVelocity(WildAnimal& a, float dt, float turnRate, float desiredHeading, float speed, float desiredY, float vyMax,
                 float climbGain)
{
    float old = a.heading;
    a.heading = TurnToward(a.heading, desiredHeading, turnRate * dt);
    float dh = WrapAngle(a.heading - old);
    float bankGoal = Clamp(-dh / std::max(dt, 1e-3f) * 0.35f, -0.7f, 0.7f);
    a.bank += (bankGoal - a.bank) * Damp(5.0f, dt);
    a.speedNow += (speed - a.speedNow) * Damp(2.0f, dt);
    float vy = Clamp((desiredY - a.pos.y) * climbGain, -vyMax, vyMax);
    a.vel.x += (std::sin(a.heading) * a.speedNow - a.vel.x) * Damp(5.0f, dt);
    a.vel.z += (std::cos(a.heading) * a.speedNow - a.vel.z) * Damp(5.0f, dt);
    a.vel.y += (vy - a.vel.y) * Damp(3.0f, dt);
    a.yaw = a.heading;
    a.bodyPitch = Clamp(-a.vel.y * 0.08f, -0.5f, 0.5f);
}
} // namespace

void WildAnimal::UpdateBird(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const World& w = *ctx.world;
    const bool gull = def->model == Model::Gull;
    const bool tameNow = tame || befriended;
    stateTimer -= dt;
    m_wantEat = m_wantAlert = 0.0f;
    float alertR = def->alertDist * pl.stealth, fleeR = def->fleeDist * pl.stealth;

    if (state == AState::Perch)
    {
        Brake(dt, 10.0f);
        LookAround(dt, 1.4f);
        // peck / preen
        if (std::fmod(Time(), 7.0f) < 1.2f) m_wantEat = 1.0f;
        // little hops along the ground
        if (stateTimer <= 0.0f)
        {
            stateTimer = Rnd(1.5f, 5.0f);
            if (Rnd() < 0.4f && PickWanderTarget(ctx, 0.5f, 2.5f) && onGround) hasTarget = true;
            else hasTarget = false;
        }
        if (hasTarget && onGround)
        {
            bool arrived = WalkTo(ctx, dt, target, def->walk);
            if (arrived) hasTarget = false;
        }
        else if (onGround)
            Brake(dt, 12.0f);
        Physics(ctx, dt, false);
        bool scared = !tameNow && pl.dist < std::max(fleeR, alertR * 0.55f) && std::fabs(pl.dy) < 8.0f;
        bool leave = (env.night && !env.underground) || env.rain > 0.7f;
        if (scared || (leave && Rnd() < dt * 0.15f) || (group && ctx.time - LastAlarm(group) < 0.25f && pl.dist < 40.0f))
        {
            if (scared) RaiseAlarm(group, ctx.time);
            SetState(AState::Fly, Rnd(15.0f, 25.0f));
            flockId = 0;
            leaving = leave || !scared;
            float a = std::atan2(-pl.dirTo.x, -pl.dirTo.z);
            heading = scared ? a + Rnd(-0.6f, 0.6f) : Rnd(-PI_, PI_);
            altitude = Rnd(8.0f, 14.0f);
            vel.y = 3.0f;
            speedNow = 3.0f;
            flap = 1.0f;
            groundTimer = 0.0f;
            if (Rnd() < 0.5f) Call(ctx);
        }
        return;
    }

    // ---- flying ----
    flap = 1.0f;
    groundTimer -= dt;
    if (groundTimer <= 0.0f)
    {
        groundTimer = 0.35f;
        float ax = pos.x + vel.x * 1.2f, az = pos.z + vel.z * 1.2f;
        int gh = w.GetSurfaceHeight(FloorToInt(ax), FloorToInt(az));
        groundH = gh >= 0 ? static_cast<float>(gh) + 1.0f : pos.y - altitude;
    }
    float cruise = gull ? 6.0f : 7.5f;
    float desiredHeading = heading;
    float turn = 2.0f;
    const FlockInfo* f = flockId ? FindFlock(flockId) : nullptr;
    if (flockId && !f) flockId = 0; // flock dissolved
    if (f)
    {
        // personal slot in the flock: target = centre + offset, offset breathes slowly
        float t = Time();
        Vec3 slot = f->center + Vec3(target.x + 1.2f * std::sin(t * 0.7f + target.z), 0, target.z + 1.2f * std::cos(t * 0.6f + target.x)) +
                    f->dir * 2.5f;
        Vec3 to = slot - pos;
        float dl = std::sqrt(to.x * to.x + to.z * to.z);
        float toYaw = std::atan2(to.x, to.z);
        float fy = std::atan2(f->dir.x, f->dir.z);
        // blend: far from the slot chase it, near it follow the flock heading
        float wgt = Saturate((dl - 1.0f) / 6.0f);
        float sx = std::sin(fy) * (1 - wgt) + std::sin(toYaw) * wgt, sz = std::cos(fy) * (1 - wgt) + std::cos(toYaw) * wgt;
        desiredHeading = std::atan2(sx, sz);
        cruise = Clamp(Length(f->vel) + (dl - 2.0f) * 0.5f, cruise * 0.7f, cruise * 1.3f);
        altitude = f->alt;
        turn = 3.0f;
    }
    else if (pinned)
    {
        desiredHeading = heading + 1.2f; // tight orbit (debug)
        cruise = 2.5f;
        altitude = 3.0f;
        groundH = home.y;
        turn = 2.0f;
    }
    else
    {
        desiredHeading = heading + std::sin(Time() * 0.8f + animOff) * 0.4f;
        cruise = def->run;
    }
    if (gull && !f) cruise = 5.0f;
    float desiredY = groundH + altitude + (gull ? 1.5f * std::sin(Time() * 0.7f + animOff) : 0.8f * std::sin(Time() * 2.0f + animOff));
    FlyVelocity(*this, dt, turn, desiredHeading, cruise, desiredY, 4.0f, 0.8f);
    // glide in between flaps
    float flapBase = gull ? 0.55f + 0.45f * std::sin(Time() * 0.5f + animOff * 3.0f) : 1.0f;
    flap = (vel.y > 0.5f ? 1.0f : Saturate(flapBase)) ;
    if (gull && flap < 0.35f) flap = 0.0f;
    Physics(ctx, dt, true);
    if (onGround || inWater) vel.y = 2.0f;
    if (stuckTimer < 0.0f) stuckTimer = 0.0f;
    // hit a tree / wall: veer off and climb
    MoveResult dummy;
    (void)dummy;
    if (std::sqrt(vel.x * vel.x + vel.z * vel.z) < 0.4f * speedNow)
    {
        heading += 1.3f;
        vel.y = 3.5f;
    }
    // leaving (night / rain / scared long enough) and out of sight: remove
    if ((leaving || (stateTimer <= 0.0f && !f && !pinned)) && Unseen(ctx)) alive = false;
    if (!pinned && !f && stateTimer <= -30.0f) alive = false;
    if (env.night && !env.underground && !leaving && !f) leaving = true;
}

void WildAnimal::UpdateOwl(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const World& w = *ctx.world;
    const bool tameNow = tame || befriended;
    stateTimer -= dt;
    m_wantAlert = 0.0f;
    float fleeR = def->fleeDist * pl.stealth;
    auto findPerch = [&](float minR, float maxR, Vec3& out) {
        float bestY = -1.0f;
        for (int i = 0; i < 8; ++i)
        {
            float a = Rnd(0.0f, TAU_), r = Rnd(minR, maxR);
            int x = FloorToInt(pos.x + std::sin(a) * r), z = FloorToInt(pos.z + std::cos(a) * r);
            if (!w.IsBlockLoaded(x, z)) continue;
            int sy = w.GetSurfaceHeight(x, z);
            if (sy < 1) continue;
            BlockId b = w.GetBlock(x, sy, z);
            const BlockInfo& bi = GetBlockInfo(b);
            if (!(bi.waving || IsLogBlock(static_cast<int>(b)))) continue; // only tree tops
            float hh = static_cast<float>(sy);
            if (hh > bestY)
            {
                bestY = hh;
                out = Vec3(x + 0.5f, hh + 1.0f, z + 0.5f);
            }
        }
        return bestY >= 0.0f;
    };

    if (state == AState::Perch)
    {
        vel = Vec3();
        // head follows the player round (owls turn nearly all the way), otherwise slow sweeps
        if (!env.night && !env.underground)
        {
            lookYawGoal = 0.0f;
        }
        else if (pl.dist < 20.0f && std::fabs(pl.dy) < 15.0f)
            LookAt(pl.pos + Vec3(0, 1.5f, 0), dt, 0.0f);
        else
            LookAround(dt, 2.2f);
        if (!env.night && !env.underground && !tame && Rnd() < dt * 0.1f)
        {
            leaving = true;
            SetState(AState::Fly, 20.0f);
            heading = Rnd(-PI_, PI_);
            hasTarget = false;
        }
        bool scared = !tameNow && pl.dist < std::max(fleeR, 3.0f) * 1.2f;
        if ((scared || (stateTimer <= 0.0f && !tameNow && !pinned)) && !leaving)
        {
            Vec3 p;
            float minR = scared ? 12.0f : 8.0f;
            if (findPerch(minR, minR + 14.0f, p))
            {
                target = p;
                hasTarget = true;
                SetState(AState::Fly, 20.0f);
                heading = std::atan2(p.x - pos.x, p.z - pos.z);
                vel.y = 2.0f;
                speedNow = 2.0f;
            }
            else
                stateTimer = Rnd(8.0f, 20.0f);
        }
        else if (stateTimer <= 0.0f)
            stateTimer = Rnd(20.0f, 50.0f);
        return;
    }
    // ---- flight to a new perch (or away at dawn) ----
    flap = 0.5f + 0.5f * std::sin(Time() * 1.3f);
    if (hasTarget)
    {
        Vec3 to = target - pos;
        float hd = std::sqrt(to.x * to.x + to.z * to.z);
        float want = std::atan2(to.x, to.z);
        float sp = Clamp(hd * 0.8f, 1.5f, 6.0f);
        float dy = target.y + (hd > 4.0f ? 2.0f : 0.0f);
        FlyVelocity(*this, dt, 2.5f, want, sp, dy, 3.0f, 1.0f);
        Physics(ctx, dt, true);
        if (hd < 0.8f && std::fabs(to.y) < 1.2f)
        {
            pos = target;
            vel = Vec3();
            bank = 0.0f;
            bodyPitch = 0.0f;
            hasTarget = false;
            yaw = Rnd(-PI_, PI_);
            SetState(AState::Perch, Rnd(20.0f, 60.0f));
        }
        else if (stateTimer <= 0.0f)
        {
            // could not get there: sit where we are
            hasTarget = false;
            SetState(AState::Perch, 20.0f);
            vel = Vec3();
        }
    }
    else
    {
        groundTimer -= dt;
        if (groundTimer <= 0.0f)
        {
            groundTimer = 0.4f;
            int gh = w.GetSurfaceHeight(FloorToInt(pos.x + vel.x), FloorToInt(pos.z + vel.z));
            groundH = gh >= 0 ? static_cast<float>(gh) + 1.0f : pos.y;
        }
        FlyVelocity(*this, dt, 1.0f, heading, 5.0f, groundH + 10.0f, 3.0f, 0.6f);
        Physics(ctx, dt, true);
        if (std::sqrt(vel.x * vel.x + vel.z * vel.z) < 1.5f) heading += 1.5f;
        if (Unseen(ctx) && (leaving || stateTimer <= 0.0f)) alive = false;
        if (!leaving && stateTimer <= 0.0f) SetState(AState::Perch, 10.0f);
    }
}

void WildAnimal::UpdateBat(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const World& w = *ctx.world;
    const bool tameNow = tame || befriended;
    stateTimer -= dt;
    if (state == AState::Hang)
    {
        hanging = true;
        vel = Vec3();
        flap = 0.0f;
        blink = 1.0f;
        lookYawGoal = 0.0f;
        bool wake = !tameNow && pl.dist < 3.5f && !pl.sneak;
        if (wake || stateTimer <= 0.0f)
        {
            if (!tameNow || stateTimer <= 0.0f)
            {
                hanging = false;
                vel = Vec3(0, -1.5f, 0);
                SetState(AState::Fly, Rnd(14.0f, 36.0f));
                heading = Rnd(-PI_, PI_);
                speedNow = 2.0f;
                bank = 0.0f;
            }
        }
        // a bat on the surface at dawn: leave when it wakes up
        return;
    }
    hanging = false;
    flap = 1.0f;
    if (!env.underground && !env.night) leaving = true;
    if (hasTarget)
    {
        // heading up to a ceiling spot to hang
        Vec3 to = target - pos;
        float hd = std::sqrt(to.x * to.x + to.z * to.z);
        FlyVelocity(*this, dt, 4.0f, std::atan2(to.x, to.z), std::min(3.0f, hd * 2.0f + 0.5f), target.y, 3.5f, 2.0f);
        Physics(ctx, dt, true);
        if (hd < 0.5f && std::fabs(to.y) < 0.4f)
        {
            pos = target;
            vel = Vec3();
            bank = 0.0f;
            bodyPitch = 0.0f;
            hasTarget = false;
            SetState(AState::Hang, Rnd(25.0f, 70.0f));
            hanging = true;
        }
        else if (stateTimer < -8.0f)
            hasTarget = false;
        return;
    }
    // erratic flight about the home area
    float t = Time();
    float want = heading + std::sin(t * 1.9f + animOff) * 1.3f + std::sin(t * 4.3f + animOff * 2.0f) * 0.7f;
    Vec3 hd = home - pos;
    float homeDist = std::sqrt(hd.x * hd.x + hd.z * hd.z);
    if (homeDist > 24.0f && !leaving) want = std::atan2(hd.x, hd.z);
    float desiredY = home.y + 2.0f * std::sin(t * 0.9f + animOff) + 1.0f;
    if (leaving) desiredY = pos.y + 6.0f;
    FlyVelocity(*this, dt, 3.5f, want, 4.5f + 1.2f * std::sin(t * 2.7f + animOff), desiredY, 3.5f, 1.2f);
    // bat wing-beat rhythm: a flutter-glide pattern
    flap = 0.6f + 0.4f * std::sin(t * 6.0f);
    Physics(ctx, dt, true);
    if (std::sqrt(vel.x * vel.x + vel.z * vel.z) < 1.0f)
    {
        heading += Rnd(1.8f, 3.0f);
        vel.y += Rnd(-1.0f, 2.0f);
    }
    if (leaving && Unseen(ctx)) alive = false;
    if (stateTimer <= 0.0f && !leaving && !tameNow && !pinned)
    {
        // look for a ceiling above to hang from
        int x = FloorToInt(pos.x), z = FloorToInt(pos.z);
        int y0 = FloorToInt(pos.y + height);
        for (int y = y0 + 1; y < y0 + 12; ++y)
            if (IsSolidBlockAt(w, x, y, z))
            {
                target = Vec3(pos.x, static_cast<float>(y) - height - 0.02f, pos.z);
                hasTarget = true;
                break;
            }
        stateTimer = hasTarget ? -0.01f : Rnd(6.0f, 14.0f);
    }
}

void WildAnimal::UpdateButterfly(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env)
{
    const World& w = *ctx.world;
    const bool dragon = def->model == Model::Dragonfly;
    const bool glow = def->pal[0].c[4] != 0;
    stateTimer -= dt;
    flap = 1.0f;
    float t = Time();
    // wrong time / weather: land (butterflies) and vanish when out of sight
    bool bad = !glow && (env.night || env.rain > 0.35f) && !env.underground;
    if (bad) leaving = true;
    if (leaving && Unseen(ctx) && !pinned) alive = false;

    if (state == AState::Rest)
    {
        flap = 0.0f;
        vel = Vec3();
        if (stateTimer <= 0.0f && !bad) SetState(AState::Fly, Rnd(6.0f, 20.0f));
        // startled by the player
        if (!tame && pl.dist < 1.6f && pl.speed > 0.5f) SetState(AState::Fly, 8.0f);
        return;
    }
    // choose a new waypoint around home
    Vec3 to = target - pos;
    float dist = Length(to);
    if (!hasTarget || dist < 0.5f || stateTimer <= 0.0f)
    {
        float r = homeRadius > 0.0f ? homeRadius : 9.0f;
        float a = Rnd(0.0f, TAU_), rr = Rnd(1.0f, r);
        float tx = home.x + std::sin(a) * rr, tz = home.z + std::cos(a) * rr;
        int gh = w.GetSurfaceHeight(FloorToInt(tx), FloorToInt(tz));
        float base = gh >= 0 ? static_cast<float>(gh) + 1.0f : home.y;
        if (pinned) base = home.y;
        float hgt = dragon ? Rnd(0.4f, 1.3f) : Rnd(0.7f, 2.8f);
        target = Vec3(tx, base + hgt, tz);
        hasTarget = true;
        stateTimer = dragon ? Rnd(0.5f, 1.4f) : Rnd(2.0f, 5.0f);
        if (!dragon && !bad && Rnd() < 0.08f && !pinned && gh >= 0)
        {
            // land on the ground / a flower
            target = Vec3(tx, base + 0.02f, tz);
            m_leapTimer = 1.0f;
        }
        else
            m_leapTimer = 0.0f;
        to = target - pos;
        dist = Length(to);
    }
    if (bad && !pinned && !dragon && m_leapTimer <= 0.0f)
    {
        target.y = static_cast<float>(std::max(0, w.GetSurfaceHeight(FloorToInt(pos.x), FloorToInt(pos.z)))) + 1.02f;
        m_leapTimer = 1.0f;
    }
    float speed;
    if (dragon)
    {
        // dart / hover rhythm
        bool dart = std::fmod(t * 1.1f + animOff, 2.0f) < 0.9f;
        speed = dart ? 5.5f : 0.4f;
    }
    else
        speed = def->walk * (0.55f + 0.5f * std::pow(std::sin(t * 6.0f + animOff) * 0.5f + 0.5f, 2.0f));
    float want = std::atan2(to.x, to.z);
    FlyVelocity(*this, dt, dragon ? 9.0f : 4.0f, want, speed, target.y + (dragon ? 0.0f : 0.25f * std::sin(t * 7.0f + animOff)), dragon ? 2.5f : 1.8f, 2.5f);
    if (!dragon) vel.y += std::sin(t * 9.0f + animOff) * 0.5f * dt * 20.0f * 0.1f;
    bodyPitch = dragon ? 0.0f : bodyPitch;
    Physics(ctx, dt, true);
    if (m_leapTimer > 0.0f && dist < 0.35f && !dragon)
    {
        SetState(AState::Rest, Rnd(3.0f, 8.0f));
        vel = Vec3();
        m_leapTimer = 0.0f;
        hasTarget = false;
        bodyPitch = 0.0f;
    }
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------
void WildAnimal::Draw(const GameContext& ctx, RenderList& out) const
{
    if (!def) return;
    int lod = 0;
    if (ctx.player)
    {
        Vec3 pp = ctx.player->Position();
        float dx = pos.x - pp.x, dz = pos.z - pp.z;
        float d2 = dx * dx + dz * dz;
        lod = d2 > 90.0f * 90.0f ? 2 : d2 > 46.0f * 46.0f ? 1 : 0;
    }
    size_t first = out.boxes.size();
    DrawWildAnimal(*this, out.boxes, lod);
    if (highlighted)
        for (size_t i = first; i < out.boxes.size(); ++i) out.boxes[i].flags |= BOX_OUTLINE;
    if (lod >= 1)
        for (size_t i = first; i < out.boxes.size(); ++i) out.boxes[i].flags |= BOX_NO_SHADOW;
}
} // namespace wildlife
