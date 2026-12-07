#include "game/quest/QuestSystem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Inventory.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/cozy/Recipes.h"
#include "game/quest/QuestArt.h"
#include "ui/Screen.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"
#include "world/World.h"

using namespace quest;

REGISTER_GAME_SYSTEM(QuestSystem, SYS_ORDER_QUEST);

namespace
{
const char* kStoneKeys[7] = {"quest.heartstone.shard", "quest.heartstone.caves", "quest.heartstone.crystal",
                             "quest.heartstone.jungle", "quest.heartstone.magma",  "quest.heartstone.dream",
                             "quest.heartstone.sky"};

float Dist2D(const Vec3& a, float x, float z) { return std::hypot(a.x - x, a.z - z); }

int ProgressSignature(const Quest& q)
{
    int s = q.stage * 1000;
    for (const Objective& o : q.objs) s += o.progress * 7 + (o.Done() ? 13 : 0);
    return s;
}

std::string ProgressText(const Objective& o)
{
    if (o.target <= 1) return o.label;
    return o.label + " (" + std::to_string(std::min(o.progress, o.target)) + "/" + std::to_string(o.target) + ")";
}

int SlotOf(const std::string& id) // "b.<village>.<day>.<slot>"
{
    const size_t dot = id.rfind('.');
    return dot == std::string::npos ? -1 : std::atoi(id.c_str() + dot + 1);
}

void Burst(GameContext& ctx, ParticleType t, const Vec3& p, int n, uint32_t rgb, float speed, float size, float life,
           float up, float spread)
{
    if (!ctx.particles) return;
    auto lin = [](uint32_t v) {
        const float f = static_cast<float>(v & 255u) / 255.0f;
        return f * f;
    };
    const float c[4] = {lin(rgb >> 16) * 1.6f, lin(rgb >> 8) * 1.6f, lin(rgb) * 1.6f, 1.0f};
    ctx.particles->SpawnBurst(t, p, n, c, speed, size, life, up, spread);
}
} // namespace

// =============================================================================================
// Content
// =============================================================================================
void QuestSystem::RegisterContent()
{
    static const char* names[7] = {"Heartstone Shard", "Hollow Heartstone", "Prism Heartstone", "Bloom Heartstone",
                                   "Ember Heartstone",  "Dream Heartstone",  "Sky Heartstone"};
    static const char* descs[7] = {
        "A warm sliver of the old Hearthstar. It hums when you face the deep places.",
        "Woken in the Caves. It glows like a lantern seen through a window at dusk.",
        "Woken in the Crystal Caverns. It rings faintly when you tap it.",
        "Woken in the Lost Jungle. It smells of rain on leaves.",
        "Woken in the Magma Depths. Warm as a mug of cocoa.",
        "Woken in the Dream Realm. Look closely: there are stars inside.",
        "Woken among the Sky Islands. It's lighter than a feather and always points home."};
    for (int i = 0; i < 7; ++i)
    {
        if (Items::Find(kStoneKeys[i]) != ITEM_NONE) continue;
        ItemDef d;
        d.key = kStoneKeys[i];
        d.name = names[i];
        d.description = descs[i];
        d.category = ItemCategory::Quest;
        d.maxStack = 1;
        d.sellPrice = 0;
        d.buyPrice = 0;
        d.paintIcon = HeartstoneIcon(i);
        d.iconColor = 0xFF000000u | ((HeartstoneColor(i) & 0xFF) << 16) | (HeartstoneColor(i) & 0xFF00u) |
                      ((HeartstoneColor(i) >> 16) & 0xFF);
        d.rarity = i == 0 ? 3 : 4;
        d.flags = ITEMF_UNIQUE | ITEMF_GLOWS;
        Items::Register(d);
    }
}

void QuestSystem::Init(GameContext& ctx)
{
    if (ctx.ui) ctx.ui->RegisterScreen("taskboard", []() { return MakeTaskBoardScreen(0); });
    if (const char* e = std::getenv("VOXEL_QUEST_DEMO")) m_demo = e;
}

void QuestSystem::OnNewGame(GameContext& ctx)
{
    (void)ctx;
    m_storyTimer = 6.0f;
}

void QuestSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_nearby.clear();
    m_scanPos = Vec3(1e9f, 0, 1e9f);
    m_scanTimer = 0.0f;
    m_hintKey.clear();
    m_hintRetry = 0.0f;
    m_search.active = false;
}

INpcDirectory* QuestSystem::Npcs(const GameContext& ctx) const { return ctx.System<INpcDirectory>("VillageSystem"); }

// =============================================================================================
// Update
// =============================================================================================
void QuestSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.world || !ctx.player) return;
    ++m_frame;
    m_time += dt;
    m_playerPos = ctx.player->Position();
    m_playerYaw = ctx.player->Yaw();

    m_scanTimer -= dt;
    if (m_scanTimer <= 0.0f || Dist2D(m_playerPos, m_scanPos.x, m_scanPos.z) > 48.0f) ScanNearby(ctx);

    m_npcTimer -= dt;
    if (m_npcTimer <= 0.0f) RefreshNpcs(ctx);

    m_pollTimer -= dt;
    if (m_pollTimer <= 0.0f)
    {
        m_pollTimer = 0.25f;
        Poll(ctx);
    }

    UpdateStory(ctx, dt);
    StepSearch(ctx);

    if (ctx.input && ctx.ui && !ctx.ui->IsOpen() && ctx.input->keyPressed['T'])
    {
        CycleTracked();
        if (const Quest* q = Tracked())
        {
            ctx.Toast("Tracking: " + q->title, 0xFFFFE9A8u);
            PostUiSound("ui.page");
        }
    }

    // Ambient sparkle around board markers / the story beacon.
    m_fxTimer -= dt;
    if (m_fxTimer <= 0.0f && ctx.particles)
    {
        m_fxTimer = 0.45f;
        for (const StructureInfo& s : m_nearby)
        {
            if (s.type != StructureType::Village) continue;
            auto it = m_boards.find(s.id);
            if (it == m_boards.end() || !it->second.hasAnchor) continue;
            const BoardState& b = it->second;
            if ((b.taken | b.done) == (1u << b.tasks.size()) - 1u && !StoryLetterWaiting()) continue;
            const Vec3 p(static_cast<float>(b.ax) + 0.5f, static_cast<float>(b.ay) + 2.4f, static_cast<float>(b.az) + 0.5f);
            if (Dist2D(m_playerPos, p.x, p.z) > 40.0f) continue;
            Burst(ctx, ParticleType::Sparkle, p, 1, 0xFFD86A, 0.4f, 0.07f, 1.1f, 0.3f, 0.5f);
        }
        if (m_mainActive)
            if (const Objective* o = m_main.Focus())
                if (o->hasLoc && o->locDim == static_cast<uint8_t>(ctx.dimension))
                {
                    const float d = Dist2D(m_playerPos, o->lx, o->lz);
                    if (d < 90.0f && d > 5.0f)
                        Burst(ctx, ParticleType::Glow, Vec3(o->lx + 0.5f, o->ly + 6.0f, o->lz + 0.5f), 2, 0xFFC94A, 0.8f,
                              0.12f, 1.4f, 0.6f, 0.4f);
                }
    }

    if (!m_demo.empty()) DebugDemo(ctx);
    Cleanup();

    // Tracker pulse when the tracked quest moves forward.
    if (const Quest* q = Tracked())
    {
        const int sig = ProgressSignature(*q);
        if (q->id == m_progressId && sig != m_progressSig) m_pulse = 1.0f;
        m_progressId = q->id;
        m_progressSig = sig;
    }
    m_pulse = std::max(0.0f, m_pulse - dt * 1.4f);
}

void QuestSystem::ScanNearby(GameContext& ctx)
{
    m_scanTimer = 2.0f;
    m_scanPos = m_playerPos;
    m_nearby.clear();
    const int px = static_cast<int>(std::floor(m_playerPos.x)), pz = static_cast<int>(std::floor(m_playerPos.z));
    const auto t0 = std::chrono::steady_clock::now();
    ctx.world->FindStructures(px - 160, pz - 160, px + 160, pz + 160, m_nearby);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (ms > 4.0) LogInfo("QuestSystem: structure scan took %.1f ms (new cells)", ms);
    if (ctx.dimension != Dimension::Surface) return;
    for (const StructureInfo& s : m_nearby)
        if (s.type == StructureType::Village)
        {
            BoardState& b = m_boards[s.id];
            RefreshBoard(ctx, b, &s);
        }
}

void QuestSystem::RefreshNpcs(GameContext& ctx)
{
    m_npcTimer = 1.0f;
    m_npcs.clear();
    m_npcMark.clear();
    if (INpcDirectory* d = Npcs(ctx)) d->GetNpcs(m_npcs);
    if (!ctx.calendar) return;
    // Forget yesterday's requests.
    const int day = ctx.calendar->TotalDays();
    for (auto it = m_requests.begin(); it != m_requests.end();)
        it = it->second.day != day && it->second.state != 1 ? m_requests.erase(it) : std::next(it);
    // Markers over villagers nearby: 1 = has a request for you, 2 = waiting for your hand-in.
    m_npcMark.assign(m_npcs.size(), 0);
    for (size_t i = 0; i < m_npcs.size(); ++i)
    {
        const NpcInfo& n = m_npcs[i];
        if (!n.present || Dist2D(m_playerPos, n.pos.x, n.pos.z) > 64.0f) continue;
        bool mine = false;
        for (const Quest& q : m_active)
            if (q.source == Source::Npc && q.giverKey == n.key && !q.done)
            {
                mine = true;
                if (IsReady(ctx, q)) m_npcMark[i] = 2;
            }
        if (mine) continue;
        auto it = m_requests.find(n.key);
        if (it != m_requests.end() && it->second.day == day && it->second.state != 0) continue;
        Quest tmp;
        if (MakeRequest(ctx.seed, n, day, ctx.calendar->season, ctx.collections, tmp)) m_npcMark[i] = 1;
    }
}

void QuestSystem::RefreshBoard(GameContext& ctx, BoardState& b, const StructureInfo* village)
{
    if (village)
    {
        b.village = village->id;
        b.name = village->name;
        b.theme = village->theme;
        if (const StructureAnchor* a = village->FindAnchor("taskboard"))
            b.hasAnchor = true, b.ax = a->x, b.ay = a->y, b.az = a->z;
    }
    if (!ctx.calendar) return;
    const int day = ctx.calendar->TotalDays();
    if (b.day == day && !b.tasks.empty()) return;
    BoardContext bc;
    bc.seed = ctx.seed;
    bc.village = b.village;
    bc.villageName = b.name;
    bc.theme = b.theme;
    bc.day = day;
    bc.season = ctx.calendar->season;
    bc.weather = ctx.weather ? static_cast<int>(ctx.weather->Kind()) : 0;
    if (village)
    {
        bc.hasMuseum = village->FindAnchor("museum") != nullptr;
        bc.hasSmithy = village->FindAnchor("shop:blacksmith") != nullptr;
    }
    bc.combat = ctx.FindSystem("CombatSystem") != nullptr;
    bc.shops = ctx.FindSystem("ShopSystem") != nullptr;
    bc.wildlife = ctx.FindSystem("WildlifeSystem") != nullptr;
    bc.collections = ctx.collections;
    for (const NpcInfo& n : m_npcs)
        if (n.villageId == b.village) bc.npcs.push_back(n);
    GenerateBoard(bc, b.tasks);
    b.day = day;
    b.taken = b.done = 0;
    // Notes already accepted on an earlier visit today (e.g. after loading) stay taken.
    for (size_t i = 0; i < b.tasks.size(); ++i)
    {
        if (FindActive(b.tasks[i].id)) b.taken |= static_cast<uint8_t>(1u << i);
        for (const Quest& c : m_completed)
            if (c.id == b.tasks[i].id) b.done |= static_cast<uint8_t>(1u << i);
    }
}

// =============================================================================================
// Progress
// =============================================================================================
template <class F> void QuestSystem::ForEachActive(F&& f)
{
    for (Quest& q : m_active)
        if (!q.done) f(q);
    if (m_mainActive && !m_main.done) f(m_main);
}

bool QuestSystem::Bump(GameContext& ctx, Quest& q, size_t i, int amount)
{
    (void)ctx;
    Objective& o = q.objs[i];
    if (o.Done() || amount <= 0) return false;
    o.progress = std::min(o.target, o.progress + amount);
    return true;
}

void QuestSystem::ApplyEvent(GameContext& ctx, const GameEvent& e)
{
    using E = GameEventType;
    ForEachActive([&](Quest& q) {
        bool changed = false;
        for (size_t i = 0; i < q.objs.size(); ++i)
        {
            if (!q.IsActive(i)) continue;
            Objective& o = q.objs[i];
            int amount = 0;
            switch (o.kind)
            {
            case Obj::CatchFish: amount = e.type == E::FishCaught && MatchItem(o.key, e.item) ? 1 : 0; break;
            case Obj::CatchBug: amount = e.type == E::BugCaught && MatchItem(o.key, e.item) ? 1 : 0; break;
            case Obj::Harvest: amount = e.type == E::CropHarvested && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Cook: amount = e.type == E::ItemCooked && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Craft: amount = e.type == E::ItemCrafted && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Mine: amount = e.type == E::BlockBroken && MatchBlock(o.key, static_cast<BlockId>(e.id)) ? 1 : 0; break;
            case Obj::Forage: amount = e.type == E::ForageCollected && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Collect: amount = e.type == E::ItemGained && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Donate: amount = e.type == E::ItemDonated && MatchItem(o.key, e.item) ? 1 : 0; break;
            case Obj::Sell: amount = e.type == E::ItemSold && MatchItem(o.key, e.item) ? std::max(1, e.count) : 0; break;
            case Obj::Boss: amount = e.type == E::BossDefeated && MatchTag(o.key, e.tag) ? 1 : 0; break;
            case Obj::KillMob: amount = e.type == E::MobKilled && MatchTag(o.key, e.tag) ? 1 : 0; break;
            case Obj::Befriend: amount = e.type == E::AnimalBefriended && MatchTag(o.key, e.tag) ? 1 : 0; break;
            case Obj::Gift:
            case Obj::Talk:
            case Obj::Discover:
            {
                const bool match = (o.kind == Obj::Gift && e.type == E::GiftGiven) ||
                                   (o.kind == Obj::Talk && e.type == E::NpcTalked && o.key.rfind("role:", 0) != 0) ||
                                   (o.kind == Obj::Discover && e.type == E::LandmarkDiscovered);
                if (!match) break;
                const std::string who = o.kind == Obj::Discover ? std::to_string(e.id) : e.tag;
                if (o.kind != Obj::Discover && !MatchTag(o.key, e.tag)) break;
                if ((";" + o.seen + ";").find(";" + who + ";") != std::string::npos) break; // each counts once
                o.seen += (o.seen.empty() ? "" : ";") + who;
                amount = 1;
                break;
            }
            default: break;
            }
            if (amount > 0 && Bump(ctx, q, i, amount)) changed = true;
        }
        if (changed) Check(ctx, q);
    });
}

void QuestSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    if (e.type == GameEventType::DayStarted)
    {
        for (const StructureInfo& s : m_nearby)
            if (s.type == StructureType::Village) RefreshBoard(ctx, m_boards[s.id], &s);
        return;
    }
    if (e.type == GameEventType::QuestAccepted || e.type == GameEventType::QuestCompleted) return;
    ApplyEvent(ctx, e);
}

void QuestSystem::Poll(GameContext& ctx)
{
    INpcDirectory* dir = Npcs(ctx);
    ForEachActive([&](Quest& q) {
        bool changed = false;
        for (size_t i = 0; i < q.objs.size(); ++i)
        {
            if (!q.IsActive(i)) continue;
            Objective& o = q.objs[i];
            switch (o.kind)
            {
            case Obj::Visit:
            {
                if (ctx.dimension != Dimension::Surface || o.Done()) break;
                const int type = std::atoi(o.key.c_str() + 5); // "type:<n>"
                for (const StructureInfo& s : m_nearby)
                {
                    if (static_cast<int>(s.type) != type) continue;
                    const float pad = 5.0f;
                    if (m_playerPos.x >= static_cast<float>(s.minX) - pad && m_playerPos.x <= static_cast<float>(s.maxX) + 1 + pad &&
                        m_playerPos.z >= static_cast<float>(s.minZ) - pad && m_playerPos.z <= static_cast<float>(s.maxZ) + 1 + pad)
                    {
                        o.locName = s.name;
                        changed |= Bump(ctx, q, i, 1);
                        break;
                    }
                }
                break;
            }
            case Obj::EnterDim:
                if (static_cast<int>(ctx.dimension) == std::atoi(o.key.c_str())) changed |= Bump(ctx, q, i, 1);
                break;
            case Obj::ReachRegion:
                if (static_cast<int>(ctx.region) == std::atoi(o.key.c_str())) changed |= Bump(ctx, q, i, 1);
                break;
            case Obj::Hearts:
            {
                NpcInfo n;
                if (dir && dir->GetNpc(o.key, n))
                {
                    const int before = o.progress;
                    o.progress = std::min(o.target, n.Hearts());
                    changed |= o.progress != before;
                }
                break;
            }
            case Obj::Deliver:
                if (ctx.inventory)
                {
                    const int have = std::min(o.target, ctx.inventory->CountOf(Items::Find(o.key)));
                    if (have != o.progress) o.progress = have; // shown in the tracker; handed in by the player
                }
                break;
            default: break;
            }
        }
        if (changed) Check(ctx, q);
    });
    ResolveHint(ctx);
}

void QuestSystem::Check(GameContext& ctx, Quest& q)
{
    if (q.done) return;
    if (q.sequential)
    {
        while (q.stage < static_cast<int>(q.objs.size()) && q.objs[static_cast<size_t>(q.stage)].Done() &&
               !q.objs[static_cast<size_t>(q.stage)].IsHandIn())
        {
            const Objective done = q.objs[static_cast<size_t>(q.stage)];
            ++q.stage;
            OnStageDone(ctx, q, done);
        }
    }
    if (!q.ObjectivesDone() || q.HasHandIn() || q.needsReturn) return;
    Complete(ctx, q);
}

void QuestSystem::OnStageDone(GameContext& ctx, Quest& q, const Objective& o)
{
    if (q.stage < static_cast<int>(q.objs.size()))
    {
        ctx.Toast("Done: " + o.label, 0xFFB5E6A8u);
        PostUiSound("ui.quest");
        m_hintKey.clear();
    }
    // Story: the journal page at the landmark.
    if (q.source == Source::Main && o.kind == Obj::Visit && ctx.collections)
    {
        const ChapterDef& c = Chapter(q.chapter);
        const std::string key = "lore." + std::to_string(q.chapter);
        if (ctx.collections->Discover(key))
        {
            ctx.Toast("New journal page!", 0xFFFFD66Bu);
            Burst(ctx, ParticleType::Sparkle, m_playerPos + Vec3(0, 1.4f, 0), 24, 0xFFE9A8, 2.0f, 0.1f, 1.2f, 1.0f, 0.4f);
            if (ctx.ui && !ctx.ui->IsOpen())
                OpenDialogue(ctx, o.locName.empty() ? std::string("Your Journal") : o.locName, {c.lore}, {}, [](int) {},
                             DoodleImage(Doodle::Scroll), UiTheme::butter);
        }
    }
}

void QuestSystem::GiveReward(GameContext& ctx, const Reward& r)
{
    if (r.coins > 0 && ctx.stats)
    {
        ctx.stats->coins += r.coins;
        ctx.Toast("+" + std::to_string(r.coins) + " coins", 0xFF6BD6FFu);
        PostUiSound("ui.coin");
    }
    for (const auto& [key, n] : r.items)
        if (ItemId id = Items::Find(key); id != ITEM_NONE && ctx.game) ctx.game->GiveItem(id, n, true);
    if (!r.npc.empty() && r.friendship != 0)
        if (INpcDirectory* d = Npcs(ctx)) d->AddFriendship(ctx, r.npc, r.friendship);
    if (ctx.collections)
    {
        if (!r.recipe.empty() && ctx.collections->Discover("recipe." + r.recipe))
        {
            std::string name = r.recipe;
            if (const Recipe* rc = Recipes::Find(r.recipe))
                if (ItemId id = Items::Find(rc->output)) name = Items::Get(id).name;
            ctx.Toast("New recipe: " + name, 0xFFFFD66Bu);
        }
        if (!r.flag.empty()) ctx.collections->Discover("flag." + r.flag);
        if (!r.lore.empty()) ctx.collections->Discover(r.lore);
    }
}

void QuestSystem::Complete(GameContext& ctx, Quest& q)
{
    if (q.done) return;
    q.done = true;
    q.dayDone = ctx.calendar ? ctx.calendar->TotalDays() : 0;
    for (Objective& o : q.objs) o.progress = std::max(o.progress, o.target), o.hasLoc = false;
    GiveReward(ctx, q.reward);
    ctx.Post(GameEventType::QuestCompleted, q.id);
    PostUiSound("quest.complete");
    m_fanfares.push_back({q.title, q.reward.Describe(), q.source == Source::Main});
    SpawnConfetti(ctx);
    Burst(ctx, ParticleType::Sparkle, m_playerPos + Vec3(0, 1.6f, 0), 40, 0xFFE070, 3.2f, 0.12f, 1.5f, 2.0f, 0.5f);
    Burst(ctx, ParticleType::Glow, m_playerPos + Vec3(0, 1.2f, 0), 18, 0xF4A6B5, 2.0f, 0.14f, 1.3f, 1.6f, 0.5f);
    Burst(ctx, ParticleType::Glow, m_playerPos + Vec3(0, 1.2f, 0), 18, 0xA8DDB5, 2.0f, 0.14f, 1.3f, 1.6f, 0.5f);

    if (q.source == Source::Board)
    {
        auto it = m_boards.find(q.village);
        const int slot = SlotOf(q.id);
        if (it != m_boards.end() && slot >= 0 && slot < static_cast<int>(it->second.tasks.size()) &&
            it->second.tasks[static_cast<size_t>(slot)].id == q.id)
            it->second.done |= static_cast<uint8_t>(1u << slot);
    }
    else if (q.source == Source::Npc)
    {
        auto it = m_requests.find(q.giverKey);
        if (it != m_requests.end()) it->second.state = 3;
    }
    else if (q.source == Source::Main)
    {
        Quest copy = q;
        m_completed.insert(m_completed.begin(), copy);
        m_mainActive = false;
        ++m_chapter;
        m_storyTimer = 4.0f;
        m_hintKey.clear();
        if (m_chapter >= ChapterCount())
            ctx.Toast("Every Heartstone is singing again!", 0xFFFFD66Bu);
    }
}

void QuestSystem::Cleanup()
{
    for (auto it = m_active.begin(); it != m_active.end();)
    {
        if (it->done)
        {
            m_completed.insert(m_completed.begin(), std::move(*it));
            it = m_active.erase(it);
        }
        else
            ++it;
    }
    if (m_completed.size() > 40) m_completed.resize(40);
}

bool QuestSystem::IsReady(const GameContext& ctx, const Quest& q) const
{
    if (q.done) return false;
    if (q.sequential) return q.ObjectivesDone();
    for (const Objective& o : q.objs)
    {
        if (o.kind == Obj::Deliver)
        {
            if (!ctx.inventory || ctx.inventory->CountOf(Items::Find(o.key)) < o.target) return false;
        }
        else if (!o.Done())
            return false;
    }
    return true;
}

bool QuestSystem::HandIn(GameContext& ctx, const std::string& questId)
{
    for (Quest& q : m_active)
    {
        if (q.id != questId || q.done || !IsReady(ctx, q)) continue;
        for (Objective& o : q.objs)
            if (o.kind == Obj::Deliver && ctx.inventory)
            {
                ctx.inventory->Remove(Items::Find(o.key), o.target);
                o.progress = o.target;
            }
        Complete(ctx, q);
        return true;
    }
    return false;
}

const Quest* QuestSystem::FindActive(const std::string& id) const
{
    for (const Quest& q : m_active)
        if (q.id == id && !q.done) return &q;
    if (m_mainActive && m_main.id == id) return &m_main;
    return nullptr;
}

int QuestSystem::SideCount() const
{
    int n = 0;
    for (const Quest& q : m_active)
        if (!q.done) ++n;
    return n;
}

std::vector<std::string> QuestSystem::ReadyDeliveries(const GameContext& ctx) const
{
    std::vector<std::string> out;
    for (const Quest& q : m_active)
        if (q.source == Source::Board && q.HasHandIn() && IsReady(ctx, q)) out.push_back(q.id);
    return out;
}

// =============================================================================================
// Task board
// =============================================================================================
BoardState* QuestSystem::BoardFor(GameContext& ctx, uint32_t village)
{
    if (!ctx.world) return nullptr;
    if (m_nearby.empty() && ctx.player)
    {
        m_playerPos = ctx.player->Position();
        ScanNearby(ctx);
    }
    if (village == 0)
    {
        float best = 1e9f;
        for (const StructureInfo& s : m_nearby)
        {
            if (s.type != StructureType::Village) continue;
            const float d = Dist2D(m_playerPos, static_cast<float>(s.x), static_cast<float>(s.z));
            if (d < best) best = d, village = s.id;
        }
        if (village == 0) return nullptr;
    }
    const StructureInfo* info = nullptr;
    for (const StructureInfo& s : m_nearby)
        if (s.id == village) info = &s;
    auto it = m_boards.find(village);
    if (it == m_boards.end() && !info) return nullptr;
    BoardState& b = m_boards[village];
    b.village = village;
    RefreshBoard(ctx, b, info);
    return &b;
}

QuestSystem::NoteState QuestSystem::StateOf(const GameContext& ctx, const BoardState& b, int slot) const
{
    if (b.done & (1u << slot)) return NoteState::Done;
    if (b.taken & (1u << slot))
    {
        const Quest* q = FindActive(b.tasks[static_cast<size_t>(slot)].id);
        if (!q) return NoteState::Done; // abandoned / finished elsewhere
        return q->HasHandIn() && IsReady(ctx, *q) ? NoteState::Ready : NoteState::Taken;
    }
    return NoteState::Open;
}

bool QuestSystem::Accept(GameContext& ctx, BoardState& b, int slot)
{
    if (slot < 0 || slot >= static_cast<int>(b.tasks.size()) || (b.taken & (1u << slot))) return false;
    if (SideCount() >= MAX_SIDE)
    {
        ctx.Toast("You already have 5 tasks on the go!", 0xFF7A8AF0u);
        return false;
    }
    Quest q = b.tasks[static_cast<size_t>(slot)];
    q.day = ctx.calendar ? ctx.calendar->TotalDays() : q.day;
    m_active.push_back(q);
    b.taken |= static_cast<uint8_t>(1u << slot);
    ctx.Post(GameEventType::QuestAccepted, q.id);
    if (m_tracked.empty() || !FindActive(m_tracked)) m_tracked = q.id;
    m_pollTimer = 0.0f; // count deliveries already carried
    return true;
}

bool QuestSystem::StoryLetterWaiting() const
{
    if (!m_mainActive) return false;
    const Objective* o = m_main.Focus();
    if (!o || o->kind != Obj::Talk || o->key != "role:mayor") return false;
    for (const NpcInfo& n : m_npcs)
        if (n.role == "mayor") return false; // talk to them in person
    return true;
}

void QuestSystem::ReadStoryLetter(GameContext& ctx)
{
    if (!StoryLetterWaiting()) return;
    const ChapterDef& c = Chapter(m_main.chapter);
    std::vector<std::string> pages;
    const char* const* src = m_main.stage == 0 ? c.pages : c.returnPages;
    const int n = m_main.stage == 0 ? 4 : 3;
    for (int i = 0; i < n && src[i]; ++i) pages.push_back(src[i]);
    if (pages.empty()) pages.push_back(c.summary);
    Objective* o = m_main.Focus();
    o->progress = o->target;
    OpenDialogue(ctx, "A letter from the Mayor", pages, {}, [](int) {}, EnvelopeImage(), UiTheme::butter);
    Check(ctx, m_main);
}

void QuestSystem::OpenBoard(GameContext& ctx, uint32_t village)
{
    if (!ctx.ui) return;
    PostUiSound("ui.paper");
    ctx.ui->Open(MakeTaskBoardScreen(village), ctx);
}

bool QuestSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || use.entity || !ctx.world) return false;
    if (ctx.dimension != Dimension::Surface) return false;
    const bool onBoardBlock =
        use.hasBlock && ctx.world->GetBlock(use.block[0], use.block[1], use.block[2]) == BlockId::TaskBoard;
    const Vec3 hit = use.hasBlock ? Vec3(static_cast<float>(use.block[0]) + 0.5f, static_cast<float>(use.block[1]) + 0.5f,
                                         static_cast<float>(use.block[2]) + 0.5f)
                                  : use.eye + use.dir * 2.5f;
    for (const StructureInfo& s : m_nearby)
    {
        if (s.type != StructureType::Village) continue;
        const StructureAnchor* a = s.FindAnchor("taskboard");
        if (!a) continue;
        const Vec3 c(static_cast<float>(a->x) + 0.5f, static_cast<float>(a->y) + 0.5f, static_cast<float>(a->z) + 0.5f);
        const float d = Length(hit - c);
        if ((onBoardBlock && d <= 2.5f) || (!onBoardBlock && d <= 1.5f && Length(use.eye - c) < 5.5f))
        {
            BoardFor(ctx, s.id);
            OpenBoard(ctx, s.id);
            return true;
        }
    }
    return false;
}

// =============================================================================================
// NPC requests and talk
// =============================================================================================
bool QuestSystem::RequestFor(GameContext& ctx, const NpcInfo& npc, Quest& out)
{
    if (!ctx.calendar) return false;
    return MakeRequest(ctx.seed, npc, ctx.calendar->TotalDays(), ctx.calendar->season, ctx.collections, out);
}

void QuestSystem::GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out)
{
    // An accepted request of theirs.
    for (const Quest& q : m_active)
    {
        if (q.source != Source::Npc || q.giverKey != npc.key || q.done) continue;
        const std::string id = q.id;
        if (IsReady(ctx, q))
        {
            out.push_back({"Here's what you asked for!", [this, id, name = npc.name](GameContext& c) {
                               std::vector<std::string> pages = {"Oh! You really did it! Thank you, thank you!"};
                               OpenDialogue(c, name, pages, {}, [this, id, &c](int) {
                                   for (Quest& q2 : m_active)
                                       if (q2.id == id)
                                       {
                                           if (q2.HasHandIn()) HandIn(c, id);
                                           else Complete(c, q2);
                                       }
                               });
                               PostUiSound("npc.happy");
                           },
                           10});
        }
        else
        {
            const Objective* o = q.Focus();
            const std::string hint = o ? ProgressText(*o) : q.title;
            out.push_back({"About your request...", [hint, name = npc.name](GameContext& c) {
                               OpenDialogue(c, name, {"No rush! Just remember: " + hint + "."}, {}, [](int) {});
                           },
                           4});
        }
        return;
    }
    // Today's request, if they have one and it's still open.
    Quest req;
    if (!RequestFor(ctx, npc, req)) return;
    auto it = m_requests.find(npc.key);
    if (it != m_requests.end() && it->second.day == req.day && it->second.state != 0) return;
    out.push_back({"Need any help today?", [this, req, name = npc.name](GameContext& c) {
                       OpenDialogue(c, name, {req.desc}, {"Leave it to me!", "Maybe later"}, [this, req, &c](int choice) {
                           Request& r = m_requests[req.giverKey];
                           r.day = req.day;
                           if (choice != 0)
                           {
                               r.state = 2;
                               return;
                           }
                           if (SideCount() >= MAX_SIDE)
                           {
                               c.Toast("You already have 5 tasks on the go!", 0xFF7A8AF0u);
                               return;
                           }
                           r.state = 1;
                           m_active.push_back(req);
                           m_tracked = req.id;
                           c.Post(GameEventType::QuestAccepted, req.id);
                           c.Toast("New request: " + req.title, 0xFFFFE9A8u);
                           PostUiSound("ui.quest");
                           m_pollTimer = 0.0f;
                       });
                   },
                   6});
}

bool QuestSystem::GetTalkOverride(GameContext& ctx, const NpcInfo& npc, std::vector<std::string>& pages)
{
    if (!m_mainActive || npc.role != "mayor") return false;
    Objective* o = m_main.Focus();
    if (!o || o->kind != Obj::Talk || o->key != "role:mayor") return false;
    const ChapterDef& c = Chapter(m_main.chapter);
    const char* const* src = m_main.stage == 0 ? c.pages : c.returnPages;
    const int n = m_main.stage == 0 ? 4 : 3;
    for (int i = 0; i < n && src[i]; ++i) pages.push_back(src[i]);
    if (pages.empty()) pages.push_back(c.summary);
    o->progress = o->target;
    Check(ctx, m_main);
    return true;
}

// =============================================================================================
// Story
// =============================================================================================
void QuestSystem::StartChapter(GameContext& ctx, int chapter)
{
    m_main = MakeChapterQuest(chapter);
    m_mainActive = true;
    m_hintKey.clear();
    ctx.Post(GameEventType::QuestAccepted, m_main.id);
    ctx.Toast("New story quest: " + m_main.title, 0xFFFFD66Bu);
    PostUiSound("ui.quest");
    if (m_tracked.empty() || !FindActive(m_tracked)) m_tracked = m_main.id;
}

void QuestSystem::UpdateStory(GameContext& ctx, float dt)
{
    if (m_mainActive || m_chapter >= ChapterCount()) return;
    m_storyTimer -= dt;
    if (m_storyTimer > 0.0f) return;
    StartChapter(ctx, m_chapter);
}

// Nearest-structure search for the story hints, spread over frames: one 256-block cell per step, ring by ring
// around the player, pausing between cells so the generator work stays around 1 ms per frame on average.
void QuestSystem::StartSearch(StructureType type, int maxRing)
{
    Search& s = m_search;
    s = Search{};
    s.active = true;
    s.type = type;
    s.maxRing = maxRing;
    s.ox = m_playerPos.x, s.oz = m_playerPos.z;
    s.cx = static_cast<int>(std::floor(s.ox / 256.0f)), s.cz = static_cast<int>(std::floor(s.oz / 256.0f));
    s.key = m_hintKey;
}

void QuestSystem::StepSearch(GameContext& ctx)
{
    Search& s = m_search;
    if (!s.active || !ctx.world) return;
    if (s.wait > 0)
    {
        --s.wait;
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    int dx = 0, dz = 0;
    if (s.ring > 0)
    {
        const int side = s.idx / (2 * s.ring), t = s.idx % (2 * s.ring), r = s.ring;
        if (side == 0) dx = -r + t, dz = -r;
        else if (side == 1) dx = r, dz = -r + t;
        else if (side == 2) dx = r - t, dz = r;
        else dx = -r, dz = r - t;
    }
    const int x0 = (s.cx + dx) * 256, z0 = (s.cz + dz) * 256;
    m_tmp.clear();
    ctx.world->FindStructures(x0, z0, x0 + 255, z0 + 255, m_tmp);
    for (const StructureInfo& st : m_tmp)
    {
        if (st.type != s.type) continue;
        const float d = std::hypot(static_cast<float>(st.x) - s.ox, static_cast<float>(st.z) - s.oz);
        if (d < s.best) s.best = d, s.result = st, s.found = true;
    }
    if (++s.idx >= (s.ring == 0 ? 1 : 8 * s.ring)) ++s.ring, s.idx = 0;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    s.ms += ms;
    ++s.cells;
    s.wait = ms > 1.0 ? std::min(30, static_cast<int>(ms)) : 0; // amortise to ~1 ms per frame
    // Done when the next ring can't hold anything closer, or out of range.
    const bool finished = (s.found && static_cast<float>(s.ring - 1) * 256.0f >= s.best) || s.ring > s.maxRing;
    if (!finished) return;
    s.active = false;
    LogInfo("QuestSystem: nearest %s: %s (%d cells, %.1f ms total)", StructureTypeName(s.type),
            s.found ? s.result.name.c_str() : "none", s.cells, s.ms);
    ApplyHint(ctx, s.found ? &s.result : nullptr);
}

void QuestSystem::ApplyHint(GameContext& ctx, const StructureInfo* s)
{
    if (!m_mainActive || m_search.key != m_hintKey) return;
    Objective* o = m_main.Focus();
    if (!o) return;
    if (!s)
    {
        m_hintRetry = m_time + 30.0f;
        return;
    }
    const ChapterDef& c = Chapter(m_main.chapter);
    const StructureAnchor* a = nullptr;
    std::string name = s->name;
    switch (o->kind)
    {
    case Obj::Talk:
        a = StoryLetterWaiting() ? s->FindAnchor("taskboard") : nullptr;
        if (!a) a = s->FindAnchor("plaza");
        break;
    case Obj::EnterDim:
        a = s->FindAnchor("rift");
        name = "Rift to " + std::string(c.layerTitle);
        break;
    case Obj::Boss:
        a = s->FindAnchor("boss");
        if (!a) a = s->FindAnchor("arena_center");
        name = c.bossName;
        break;
    default: break;
    }
    o->hasLoc = true;
    o->locDim = static_cast<uint8_t>(ctx.dimension);
    o->lx = static_cast<float>(a ? a->x : s->x);
    o->ly = static_cast<float>(a ? a->y : s->y);
    o->lz = static_cast<float>(a ? a->z : s->z);
    o->locName = name;
    m_hintOrigin = m_playerPos;
}

void QuestSystem::ResolveHint(GameContext& ctx)
{
    if (!m_mainActive) return;
    Objective* o = m_main.Focus();
    if (!o) return;
    const std::string key = m_main.id + ":" + std::to_string(m_main.stage) + ":" + std::to_string(static_cast<int>(ctx.dimension));
    const bool far = o->hasLoc && o->kind != Obj::Talk && Dist2D(m_playerPos, m_hintOrigin.x, m_hintOrigin.z) > 400.0f;
    if (key == m_hintKey && !far && (o->hasLoc || m_search.active || m_time < m_hintRetry)) return;
    m_hintKey = key;
    m_hintRetry = m_time + 30.0f;
    o->hasLoc = false;
    m_search.active = false;

    const ChapterDef& c = Chapter(m_main.chapter);
    switch (o->kind)
    {
    case Obj::Talk:
    {
        float best = 1e9f;
        for (const NpcInfo& n : m_npcs)
            if (n.role == "mayor" && n.present)
            {
                const float d = Dist2D(m_playerPos, n.pos.x, n.pos.z);
                if (d >= best) continue;
                best = d;
                o->hasLoc = true;
                o->locDim = static_cast<uint8_t>(ctx.dimension);
                o->lx = n.pos.x, o->ly = n.pos.y, o->lz = n.pos.z;
                o->locName = n.name;
                m_hintOrigin = m_playerPos;
            }
        if (!o->hasLoc && ctx.dimension == Dimension::Surface) StartSearch(StructureType::Village, 4);
        break;
    }
    case Obj::Visit:
        if (ctx.dimension == Dimension::Surface) StartSearch(c.landmark, 8);
        break;
    case Obj::EnterDim:
    {
        const int target = std::atoi(o->key.c_str());
        if (target == static_cast<int>(Dimension::Sky)) break; // climb above the clouds: no single place
        if (static_cast<int>(ctx.dimension) < target) StartSearch(StructureType::Rift, 4);
        break;
    }
    case Obj::Boss:
    {
        const bool inLayer = c.caves ? ctx.dimension == Dimension::Surface : static_cast<int>(ctx.dimension) == c.layerDim;
        if (inLayer) StartSearch(StructureType::Dungeon, 4);
        break;
    }
    default: break;
    }
}

// =============================================================================================
// Quest log
// =============================================================================================
void QuestSystem::GetQuests(std::vector<QuestView>& out) const
{
    auto view = [](const Quest& q) {
        QuestView v;
        v.title = q.source == Source::Main ? "* " + q.title : q.title;
        v.description = q.desc;
        v.giver = q.source == Source::Board ? q.giver + " (task board)" : q.source == Source::Main ? "The Heartstone story" : q.giver;
        for (size_t i = 0; i < q.objs.size(); ++i)
        {
            const Objective& o = q.objs[i];
            if (q.sequential && static_cast<int>(i) > q.stage) break; // the story unfolds step by step
            if (!v.progress.empty()) v.progress += "\n";
            v.progress += (o.Done() || (q.sequential && static_cast<int>(i) < q.stage) ? "[x] " : "[ ] ") + ProgressText(o);
            if (!q.done && o.hasLoc && !o.locName.empty() && q.IsActive(i)) v.progress += " - " + o.locName;
        }
        if (q.needsReturn && q.ObjectivesDone() && !q.done) v.progress += "\n[ ] Return to " + q.giver;
        v.done = q.done;
        v.reward = q.reward.Describe();
        // The log's reward line doesn't wrap: shorten "N coins" when it would run past the panel.
        if (const size_t at = v.reward.find(" coins"); v.reward.size() > 26 && at != std::string::npos) v.reward.replace(at, 6, "c");
        return v;
    };
    if (m_mainActive) out.push_back(view(m_main));
    for (const Quest& q : m_active)
        if (!q.done) out.push_back(view(q));
    for (const Quest& q : m_completed) out.push_back(view(q));
}

// =============================================================================================
// Tracker / fanfare
// =============================================================================================
const Quest* QuestSystem::Tracked() const
{
    if (!m_tracked.empty())
        if (const Quest* q = FindActive(m_tracked)) return q;
    if (m_mainActive) return &m_main;
    for (const Quest& q : m_active)
        if (!q.done) return &q;
    return nullptr;
}

void QuestSystem::CycleTracked()
{
    std::vector<const Quest*> all;
    if (m_mainActive) all.push_back(&m_main);
    for (const Quest& q : m_active)
        if (!q.done) all.push_back(&q);
    if (all.empty()) return;
    const Quest* cur = Tracked();
    size_t i = 0;
    for (; i < all.size(); ++i)
        if (all[i] == cur) break;
    m_tracked = all[(i + 1) % all.size()]->id;
}

void QuestSystem::SpawnConfetti(GameContext& ctx)
{
    UiPainter p;
    UiDrawList dummy;
    p.Begin(&dummy, ctx.screenW, ctx.screenH);
    const float cx = p.Width() * 0.5f, cy = 96.0f;
    static const uint32_t cols[] = {UiTheme::pink, UiTheme::mint, UiTheme::sky, UiTheme::butter, UiTheme::lavender,
                                    UiTheme::coral, UiTheme::gold};
    uint32_t seed = static_cast<uint32_t>(m_frame) * 2654435761u + 7u;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    for (int i = 0; i < 70; ++i)
    {
        const float a = rnd() * 6.2831853f;
        const float sp = 60.0f + rnd() * 170.0f;
        Confetti c;
        c.x = cx + (rnd() - 0.5f) * 120.0f;
        c.y = cy;
        c.vx = std::cos(a) * sp;
        c.vy = std::sin(a) * sp * 0.6f - 120.0f;
        c.spin = rnd() * 6.28f;
        c.spinRate = 6.0f + rnd() * 10.0f;
        c.size = 3.0f + rnd() * 3.0f;
        c.color = cols[i % 7];
        c.life = 2.2f + rnd() * 1.2f;
        m_confetti.push_back(c);
    }
}

void QuestSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    if (!ctx.ui) return;
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    if (!ctx.ui->IsOpen()) DrawTracker(ctx, p);
    DrawFanfare(ctx, p, ctx.dt);
}

void QuestSystem::DrawTracker(const GameContext& ctx, UiPainter& p)
{
    const Quest* q = Tracked();
    if (!q) return;
    const Objective* o = q->Focus();
    using namespace UiColor;
    const float W = 132.0f, x = p.Width() - W - 8.0f, y = 78.0f;

    // Content
    std::string line = o ? o->label : q->title;
    if (q->needsReturn && q->ObjectivesDone()) line = "Return to " + q->giver;
    else if (q->HasHandIn() && o && o->kind == Obj::Deliver && o->progress >= o->target)
        line = q->source == Source::Npc ? "Bring it to " + q->giver : "Hand in at the task board";
    const std::vector<std::string> lines = UiWrapText(line, W - 14.0f, 0.75f);
    const int nl = std::min<int>(2, static_cast<int>(lines.size()));
    const bool bar = o && o->target > 1 && !(q->needsReturn && q->ObjectivesDone());
    const bool loc = o && o->hasLoc && o->locDim == static_cast<uint8_t>(ctx.dimension) && !q->done;
    const int count = (m_mainActive ? 1 : 0) + SideCount();
    float h = 8.0f + 12.0f + static_cast<float>(nl) * 8.0f + (bar ? 9.0f : 0.0f) + (loc ? 15.0f : 0.0f) + 4.0f;
    if (count > 1) h += 7.0f;

    const float pulse = m_pulse * m_pulse;
    const UiRect r{x, y, W, h};
    p.Plate(r, 5.0f);
    if (pulse > 0.0f) p.Rect(r.Inset(-1.5f), 0, 6.0f, Alpha(UiTheme::gold, pulse), 1.5f);

    // Title row
    const bool story = q->source == Source::Main;
    const float bob = std::sin(m_time * 2.2f) * 0.8f;
    p.Image(UiRect{x + 5.0f, y + 4.0f + bob, 13.0f, 13.0f}, DoodleImage(q->doodle));
    std::string title = q->title;
    const size_t maxChars = static_cast<size_t>((W - 26.0f) / 6.0f);
    if (title.size() > maxChars) title = title.substr(0, maxChars - 2) + "..";
    p.Text(x + 21.0f, y + 7.0f, title, 0.75f, story ? UiTheme::textGold : Rgb(0xFFE9C8), 0, UiTheme::textShadow);

    float cy = y + 20.0f;
    for (int i = 0; i < nl; ++i, cy += 8.0f)
        p.Text(x + 7.0f, cy, lines[static_cast<size_t>(i)], 0.75f, Rgb(0xF3E6CF), 0, UiTheme::textShadow);
    if (bar)
    {
        const float frac = static_cast<float>(std::min(o->progress, o->target)) / static_cast<float>(o->target);
        const std::string num = std::to_string(std::min(o->progress, o->target)) + "/" + std::to_string(o->target);
        const float tw = p.TextW(num, 0.625f);
        p.Bar(UiRect{x + 7.0f, cy + 1.5f, W - 18.0f - tw, 5.0f}, frac, UiTheme::leaf, UiTheme::good);
        p.Text(x + W - 7.0f, cy + 0.5f, num, 0.625f, Rgb(0xF3E6CF), 2, UiTheme::textShadow);
        cy += 9.0f;
    }
    if (loc)
    {
        const float dx = o->lx + 0.5f - m_playerPos.x, dz = o->lz + 0.5f - m_playerPos.z;
        const float dist = std::hypot(dx, dz);
        const float ang = std::atan2(dx, dz) - m_playerYaw;
        const UiRect ar{x + 6.0f, cy + 1.0f, 12.0f, 12.0f};
        p.Rect(ar.Inset(-1.0f), Rgb(0x2A1B0E, 160), 7.0f, Alpha(UiTheme::gold, 0.7f), 1.0f);
        if (dist < 6.0f)
            p.Image(ar.Inset(1.5f), UiSpriteImage(UiSprite::MarkStar));
        else
            p.Image(ar.Inset(1.0f), UiSpriteImage(UiSprite::Arrow), Rgb(0xFFD66B), ang);
        std::string where = dist < 6.0f ? "You're here!" : std::to_string(static_cast<int>(dist)) + "m";
        p.Text(x + 22.0f, cy + 1.5f, where, 0.75f, UiTheme::textGold, 0, UiTheme::textShadow);
        std::string nm = o->locName;
        const size_t room = static_cast<size_t>(std::max(0.0f, (W - 30.0f - p.TextW(where, 0.75f)) / 5.0f));
        if (nm.size() > room) nm = room > 3 ? nm.substr(0, room - 2) + ".." : std::string();
        p.Text(x + W - 7.0f, cy + 2.5f, nm, 0.625f, Rgb(0xD8C4A4), 2, UiTheme::textShadow);
        cy += 15.0f;
    }
    if (count > 1) p.Text(x + W - 7.0f, y + h - 8.0f, "[T] " + std::to_string(count) + " quests", 0.5f, Rgb(0xBFA888), 2);
}

void QuestSystem::DrawFanfare(const GameContext& ctx, UiPainter& p, float dt)
{
    (void)ctx;
    using namespace UiColor;
    dt = std::min(dt, 1.0f / 20.0f); // a loading hitch must not swallow the celebration
    // Confetti (screen space): flutters by squashing its width with the spin.
    for (auto it = m_confetti.begin(); it != m_confetti.end();)
    {
        Confetti& c = *it;
        c.life -= dt;
        if (c.life <= 0.0f)
        {
            it = m_confetti.erase(it);
            continue;
        }
        c.vy += 220.0f * dt;
        c.vx *= std::pow(0.35f, dt);
        c.vy = std::min(c.vy, 70.0f + 20.0f * std::sin(c.spin));
        c.x += (c.vx + std::sin(c.spin * 0.7f) * 18.0f) * dt;
        c.y += c.vy * dt;
        c.spin += c.spinRate * dt;
        const float w = c.size * (0.25f + 0.75f * std::fabs(std::cos(c.spin)));
        const float a = std::min(1.0f, c.life * 2.0f);
        p.Rect(UiRect{c.x - w * 0.5f, c.y - c.size * 0.35f, w, c.size * 0.7f}, Alpha(Shade(c.color, 0.85f + 0.3f * std::fabs(std::sin(c.spin))), a), 1.0f);
        ++it;
    }

    if (m_fanfares.empty()) return;
    if (m_fanfareT < 0.0f) m_fanfareT = 0.0f;
    m_fanfareT += dt;
    const float T = m_fanfareT, dur = 4.2f;
    if (T > dur)
    {
        m_fanfares.erase(m_fanfares.begin());
        m_fanfareT = m_fanfares.empty() ? -1.0f : 0.0f;
        return;
    }
    const Fanfare& f = m_fanfares.front();
    // ease-out-back pop in, gentle fade out
    auto backOut = [](float t) {
        const float c1 = 1.70158f, c3 = c1 + 1.0f;
        t = std::clamp(t, 0.0f, 1.0f) - 1.0f;
        return 1.0f + c3 * t * t * t + c1 * t * t;
    };
    const float s = backOut(T / 0.45f);
    const float alpha = T > dur - 0.5f ? (dur - T) / 0.5f : std::min(1.0f, T * 5.0f);
    const float cx = p.Width() * 0.5f, cy = 96.0f;
    const float w = 250.0f * s, h = 52.0f * s;
    const UiRect r{cx - w * 0.5f, cy - h * 0.5f, w, h};
    const uint32_t top = f.story ? Rgb(0xFFE08A) : Rgb(0xFFF3D6), bottom = f.story ? Rgb(0xF4B860) : Rgb(0xF6DDB0);
    p.Shadow(r, 10.0f, 10.0f, Alpha(UiTheme::shadow, alpha), 4.0f);
    // Ribbon tails
    const UiRect tl{r.x - 18.0f * s, r.y + 12.0f * s, 30.0f * s, h - 18.0f * s};
    const UiRect tr{r.Right() - 12.0f * s, r.y + 12.0f * s, 30.0f * s, h - 18.0f * s};
    p.Rect(tl, Alpha(Rgb(0xE07A6A), alpha), 3.0f, Alpha(UiTheme::woodDark, alpha), 1.5f, Alpha(Rgb(0xB85A4A), alpha));
    p.Rect(tr, Alpha(Rgb(0xE07A6A), alpha), 3.0f, Alpha(UiTheme::woodDark, alpha), 1.5f, Alpha(Rgb(0xB85A4A), alpha));
    p.Rect(r, Alpha(top, alpha), 8.0f, Alpha(UiTheme::woodDark, alpha), 2.0f, Alpha(bottom, alpha));
    p.Rect(r.Inset(4.0f), 0, 6.0f, Alpha(Rgb(0xFFFFFF, 120), alpha), 1.0f);
    if (s > 0.6f)
    {
        const float ts = std::min(1.0f, s);
        const char* head = f.story ? "CHAPTER COMPLETE!" : "QUEST COMPLETE!";
        p.Text(cx, r.y + 8.0f * ts, head, 1.25f * ts, Alpha(UiTheme::woodDark, alpha), 1, Alpha(Rgb(0xFFFFFF, 160), alpha));
        std::string t = f.title;
        if (t.size() > 34) t = t.substr(0, 32) + "..";
        p.Text(cx, r.y + 24.0f * ts, t, 1.0f * ts, Alpha(UiTheme::text, alpha), 1);
        if (!f.reward.empty())
        {
            std::string rw = f.reward;
            if (rw.size() > 44) rw = rw.substr(0, 42) + "..";
            p.Text(cx + 5.0f, r.y + 37.0f * ts, rw, 0.75f * ts, Alpha(Rgb(0x8A5A32), alpha), 1);
            p.Image(UiRect{cx - p.TextW(rw, 0.75f) * 0.5f - 7.0f, r.y + 36.0f * ts, 8.0f, 8.0f},
                    UiSpriteImage(UiSprite::Coin), Alpha(0xFFFFFFFFu, alpha));
        }
    }
    // Twinkling stars at both ends.
    for (int i = 0; i < 2; ++i)
    {
        const float sx = i == 0 ? r.x - 4.0f : r.Right() - 12.0f;
        const float tw = 0.75f + 0.25f * std::sin(T * 7.0f + static_cast<float>(i) * 2.0f);
        const float sz = 16.0f * s * tw;
        p.Image(UiRect{sx - sz * 0.5f + 8.0f, r.y - sz * 0.5f + 2.0f, sz, sz}, UiSpriteImage(UiSprite::MarkStar),
                Alpha(0xFFFFFFFFu, alpha), T * (i == 0 ? 1.5f : -1.5f));
    }
}

// =============================================================================================
// World markers
// =============================================================================================
namespace
{
void PushExclaim(RenderList& out, const Vec3& pos, float t, uint32_t color, float scale)
{
    const float bob = std::sin(t * 2.6f) * 0.12f;
    const Mat34 m = Mat34::Translate(pos + Vec3(0, bob, 0)) * Mat34::RotateY(t * 1.4f) * Mat34::Scale(Vec3(scale, scale, scale));
    const uint8_t fl = BOX_EMISSIVE | BOX_NO_SHADOW;
    RenderBox& a = PushBox(out.boxes, m, Vec3(0, 0.26f, 0), Vec3(0.24f, 0.58f, 0.24f), color, fl);
    a.emissive = 230;
    a.pixelDensity = 0.0f;
    RenderBox& b = PushBox(out.boxes, m, Vec3(0, -0.26f, 0), Vec3(0.24f, 0.24f, 0.24f), color, fl);
    b.emissive = 230;
    b.pixelDensity = 0.0f;
    // soft outline shell
    RenderBox& c = PushBox(out.boxes, m, Vec3(0, 0.1f, 0), Vec3(0.44f, 1.04f, 0.44f), (color & 0x00FFFFFFu) | 0x1C000000u, fl);
    c.emissive = 50;
    c.pixelDensity = 0.0f;
}
} // namespace

void QuestSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.calendar) return;
    const float t = m_time;
    const bool night = ctx.calendar->IsNight();
    const bool letter = StoryLetterWaiting();

    // Task boards with fresh notes.
    if (ctx.dimension == Dimension::Surface)
        for (const StructureInfo& s : m_nearby)
        {
            if (s.type != StructureType::Village) continue;
            auto it = m_boards.find(s.id);
            if (it == m_boards.end() || !it->second.hasAnchor) continue;
            const BoardState& b = it->second;
            const bool fresh = (b.taken | b.done) != (1u << b.tasks.size()) - 1u;
            bool ready = false;
            for (const Quest& q : m_active)
                if (q.source == Source::Board && q.village == b.village && q.HasHandIn() && IsReady(ctx, q)) ready = true;
            if (!fresh && !letter && !ready) continue;
            const Vec3 p(static_cast<float>(b.ax) + 0.5f, static_cast<float>(b.ay) + 2.5f, static_cast<float>(b.az) + 0.5f);
            if (Dist2D(m_playerPos, p.x, p.z) > 110.0f) continue;
            PushExclaim(out, p, t + static_cast<float>(b.village % 7), ready ? RGBA8(140, 236, 140) : letter ? RGBA8(255, 105, 150) : RGBA8(255, 210, 80), 1.0f);
            if (night)
            {
                PointLight l;
                l.pos[0] = p.x, l.pos[1] = p.y, l.pos[2] = p.z;
                l.radius = 5.0f;
                l.color[0] = 1.6f, l.color[1] = 1.15f, l.color[2] = 0.45f;
                out.lights.push_back(l);
            }
        }

    // Villagers with a request today / waiting for their hand-in (cached once a second in RefreshNpcs).
    for (size_t i = 0; i < m_npcs.size() && i < m_npcMark.size(); ++i)
    {
        const NpcInfo& n = m_npcs[i];
        if (!m_npcMark[i] || !n.present || Dist2D(m_playerPos, n.pos.x, n.pos.z) > 48.0f) continue;
        PushExclaim(out, n.pos + Vec3(0, 2.45f, 0), t + n.pos.x, m_npcMark[i] == 2 ? RGBA8(140, 236, 140) : RGBA8(255, 150, 190), 0.8f);
    }

    // Story beacon over the target.
    if (m_mainActive)
        if (const Objective* o = m_main.Focus())
            if (o->hasLoc && o->locDim == static_cast<uint8_t>(ctx.dimension) && o->kind != Obj::Talk) // villagers: "!"
            {
                const float d = Dist2D(m_playerPos, o->lx, o->lz);
                if (d > 8.0f && d < 220.0f)
                {
                    const float fade = std::clamp((d - 8.0f) / 30.0f, 0.0f, 1.0f); // gentle up close
                    const Vec3 base(o->lx + 0.5f, o->ly + 1.0f, o->lz + 0.5f);
                    const float bob = std::sin(t * 1.8f) * 0.25f;
                    const Mat34 g = Mat34::Translate(base + Vec3(0, 6.0f + bob, 0)) * Mat34::RotateY(t * 1.2f) *
                                    Mat34::RotateZ(0.7853982f) * Mat34::RotateX(0.6154797f);
                    const float sc = 0.6f + std::min(1.6f, d / 70.0f); // stays readable from afar
                    RenderBox& gem = PushBox(out.boxes, g, Vec3(0, 0, 0), Vec3(sc, sc, sc), RGBA8(255, 205, 90), BOX_EMISSIVE | BOX_NO_SHADOW);
                    gem.emissive = 200;
                    gem.pixelDensity = 0.0f;
                    RenderBox& halo = PushBox(out.boxes, g, Vec3(0, 0, 0), Vec3(sc * 1.5f, sc * 1.5f, sc * 1.5f),
                                              RGBA8(255, 220, 140, static_cast<uint32_t>(20.0f + 30.0f * fade)), BOX_EMISSIVE | BOX_NO_SHADOW);
                    halo.emissive = 100;
                    halo.pixelDensity = 0.0f;
                    // Soft light pillar, only from a distance.
                    if (fade > 0.05f)
                    {
                        RenderBox& beam = PushBox(out.boxes, Mat34::Translate(base) * Mat34::RotateY(t * 0.3f), Vec3(0, 14.0f, 0),
                                                  Vec3(0.45f, 28.0f, 0.45f), RGBA8(255, 214, 120, static_cast<uint32_t>(40.0f * fade)),
                                                  BOX_EMISSIVE | BOX_NO_SHADOW | BOX_UNLIT);
                        beam.emissive = static_cast<uint8_t>(120.0f * fade);
                        beam.pixelDensity = 0.0f;
                    }
                    PointLight l;
                    l.pos[0] = base.x, l.pos[1] = base.y + 6.0f, l.pos[2] = base.z;
                    l.radius = night ? 10.0f : 6.0f;
                    l.color[0] = 2.0f, l.color[1] = 1.4f, l.color[2] = 0.5f;
                    out.lights.push_back(l);
                }
            }
}

// =============================================================================================
// Save / Load
// =============================================================================================
void QuestSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    w.I32(m_chapter);
    w.Bool(m_mainActive);
    if (m_mainActive) WriteQuest(w, m_main);
    w.I32(static_cast<int32_t>(m_active.size()));
    for (const Quest& q : m_active) WriteQuest(w, q);
    w.I32(static_cast<int32_t>(m_completed.size()));
    for (const Quest& q : m_completed) WriteQuest(w, q);
    w.I32(static_cast<int32_t>(m_boards.size()));
    for (const auto& [id, b] : m_boards)
    {
        w.U32(id), w.Str(b.name), w.U8(static_cast<uint8_t>(b.theme)), w.Bool(b.hasAnchor);
        w.I32(b.ax), w.I32(b.ay), w.I32(b.az), w.I32(b.day), w.U8(b.taken), w.U8(b.done);
        w.I32(static_cast<int32_t>(b.tasks.size()));
        for (const Quest& q : b.tasks) WriteQuest(w, q);
    }
    w.I32(static_cast<int32_t>(m_requests.size()));
    for (const auto& [key, r] : m_requests) w.Str(key), w.I32(r.day), w.U8(r.state);
    w.Str(m_tracked);
}

void QuestSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_active.clear();
    m_completed.clear();
    m_boards.clear();
    m_requests.clear();
    m_mainActive = false;
    m_hintKey.clear();
    m_fanfares.clear();
    m_confetti.clear();
    if (r.U32() != 1) return;
    m_chapter = std::clamp(r.I32(), 0, ChapterCount());
    m_mainActive = r.Bool();
    if (m_mainActive && !ReadQuest(r, m_main)) m_mainActive = false;
    auto readList = [&](std::vector<Quest>& v) {
        const int n = r.I32();
        for (int i = 0; i < n && i < 256 && r.Ok(); ++i)
        {
            Quest q;
            if (ReadQuest(r, q)) v.push_back(std::move(q));
        }
    };
    readList(m_active);
    readList(m_completed);
    const int nb = r.I32();
    for (int i = 0; i < nb && i < 4096 && r.Ok(); ++i)
    {
        BoardState b;
        b.village = r.U32();
        b.name = r.Str();
        b.theme = static_cast<Region>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(Region::Count) - 1));
        b.hasAnchor = r.Bool();
        b.ax = r.I32(), b.ay = r.I32(), b.az = r.I32(), b.day = r.I32();
        b.taken = r.U8(), b.done = r.U8();
        readList(b.tasks);
        m_boards[b.village] = std::move(b);
    }
    const int nr = r.I32();
    for (int i = 0; i < nr && i < 4096 && r.Ok(); ++i)
    {
        std::string key = r.Str();
        Request q;
        q.day = r.I32();
        q.state = r.U8();
        m_requests[key] = q;
    }
    m_tracked = r.Str();
    m_storyTimer = m_mainActive ? 0.0f : 3.0f;
}

// =============================================================================================
// Debug demo (VOXEL_QUEST_DEMO=1 | fanfare)
// =============================================================================================
void QuestSystem::DebugDemo(GameContext& ctx)
{
    if (!m_demoDone && m_frame >= 10 && m_demo == "letter")
    {
        // The very start of the story: the mayor's letter waits on the board.
        m_demoDone = true;
        m_chapter = 0;
        StartChapter(ctx, 0);
    }
    if (!m_demoDone && m_frame >= 10)
    {
        m_demoDone = true;
        // Story: chapter 1 (the Shrine), already past the mayor.
        m_chapter = 1;
        StartChapter(ctx, 1);
        m_main.objs[0].progress = 1;
        m_main.stage = 1;
        m_hintKey.clear();
        // Two notes from the nearest board, half done.
        if (BoardState* b = BoardFor(ctx, 0))
        {
            for (int s = 0; s < 2 && s < static_cast<int>(b->tasks.size()); ++s)
                if (Accept(ctx, *b, s))
                {
                    Quest& q = m_active.back();
                    for (Objective& o : q.objs)
                        if (o.kind != Obj::Deliver) o.progress = std::max(0, o.target / 2);
                }
        }
        // A villager's request.
        Quest req;
        req.id = "r.demo.fern";
        req.title = "Fern's Request";
        req.desc = "Ooh, perfect timing! Could you bring me 5 Wood? I'm building a birdhouse for the robins!";
        req.giver = "Fern";
        req.giverKey = "npc.demo.fern";
        req.source = Source::Npc;
        req.doodle = Doodle::Parcel;
        req.needsReturn = true;
        Objective o;
        o.kind = Obj::Deliver;
        o.key = "material.wood";
        o.target = 5;
        o.label = "Bring 5 Wood to Fern";
        req.objs.push_back(o);
        req.reward.coins = 90;
        req.reward.items.emplace_back("food.berry_pie", 1);
        m_active.push_back(req);
        // Something finished already.
        Quest old;
        old.id = "d.old";
        old.title = "Welcome Wagon";
        old.desc = "Say hello to the neighbours.";
        old.giver = "Old Bramble";
        old.done = true;
        Objective t;
        t.kind = Obj::Talk;
        t.label = "Chat with 3 villagers";
        t.target = t.progress = 3;
        old.objs.push_back(t);
        old.reward.coins = 60;
        m_completed.push_back(old);
        m_tracked = m_main.id;
        LogInfo("QuestSystem: demo quests ready (%d active)", SideCount());
    }
    if (m_demo == "fanfare" && !m_fanfareDemoDone && m_frame >= 40)
    {
        m_fanfareDemoDone = true;
        for (Quest& q : m_active)
            if (q.source == Source::Board && !q.HasHandIn())
            {
                for (Objective& o : q.objs) o.progress = o.target;
                Check(ctx, q);
                break;
            }
    }
}
