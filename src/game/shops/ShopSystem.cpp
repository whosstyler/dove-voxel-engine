#include "game/shops/ShopSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/shops/ShopScreens.h"
#include "ui/UiDraw.h"
#include "ui/Widgets.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(ShopSystem, SYS_ORDER_VILLAGE + 10);

namespace
{
constexpr float TALK_RANGE = 3.4f;     // horizontal distance to a shop anchor that counts as "at the door"
constexpr float RESCAN_MOVE = 48.0f;
constexpr int SCAN_RADIUS = 170;

const char* FallbackKeeper(Shops::Kind k, uint32_t h)
{
    static const char* names[6][4] = {{"Marigold", "Pip", "Hazel", "Bramble"},
                                      {"Brindle", "Ember", "Tilda", "Gruff"},
                                      {"Thimble", "Odette", "Lark", "Fenwick"},
                                      {"Salty", "Marlin", "Coral", "Skipper"},
                                      {"Mocha", "Latte", "Clementine", "Biscuit"},
                                      {"Professor Hoot", "Dr. Quill", "Madam Plume", "Curator Owl"}};
    return names[static_cast<int>(k)][h & 3u];
}
} // namespace

ShopSystem::ShopSystem() = default;
ShopSystem::~ShopSystem() = default;

void ShopSystem::RegisterContent() { Shops::RegisterShopItems(); }

void ShopSystem::Init(GameContext& ctx)
{
    (void)ctx;
    if (const char* e = std::getenv("VOXEL_SHOP_DEMO")) m_demoKind = e;
    if (std::getenv("VOXEL_MUSEUM_DEMO") && m_demoKind.empty()) m_demoKind = "museum_displays";
}

void ShopSystem::OnDimensionChanged(GameContext& ctx)
{
    (void)ctx;
    m_villages.clear();
    m_museums.clear();
    m_nearVillage = m_nearSpot = -1;
    m_scanX = m_scanZ = 1 << 30;
}

// ---------------------------------------------------------------------------------------------
// Anchors
// ---------------------------------------------------------------------------------------------
void ShopSystem::ScanVillages(GameContext& ctx)
{
    const Vec3 p = ctx.player->Position();
    const int px = static_cast<int>(std::floor(p.x)), pz = static_cast<int>(std::floor(p.z));
    m_scanX = px, m_scanZ = pz;
    std::vector<StructureInfo> found;
    ctx.world->FindStructures(px - SCAN_RADIUS, pz - SCAN_RADIUS, px + SCAN_RADIUS, pz + SCAN_RADIUS, found);
    std::vector<Shops::MuseumSite> oldMuseums;
    oldMuseums.swap(m_museums);
    m_villages.clear();
    for (const StructureInfo& s : found)
    {
        if (s.type != StructureType::Village) continue;
        Village v;
        v.id = s.id, v.name = s.name, v.theme = s.theme, v.cx = s.x, v.cz = s.z;
        for (int k = 0; k < static_cast<int>(Shops::Kind::Count); ++k)
        {
            const StructureAnchor* a = s.FindAnchor(Shops::KindAnchor(static_cast<Shops::Kind>(k)));
            if (!a) continue;
            v.spots.push_back({static_cast<Shops::Kind>(k), a->x, a->y, a->z});
            if (static_cast<Shops::Kind>(k) == Shops::Kind::Museum)
            {
                Shops::MuseumSite ms;
                for (const auto& o : oldMuseums)
                    if (o.villageId == s.id) ms = o;
                ms.villageId = s.id;
                ms.ax = a->x, ms.ay = a->y, ms.az = a->z;
                ms.vcx = s.x, ms.vcz = s.z;
                m_museums.push_back(ms);
            }
        }
        if (!v.spots.empty()) m_villages.push_back(std::move(v));
    }
}

void ShopSystem::FillKeeper(GameContext& ctx, Shops::Session& s) const
{
    s.keeperKey.clear();
    s.hearts = 0;
    if (auto* dir = ctx.System<INpcDirectory>("VillageSystem"))
    {
        std::vector<NpcInfo> npcs;
        dir->GetNpcs(npcs);
        for (const NpcInfo& n : npcs)
            if (n.villageId == s.villageId && n.role == Shops::KindAnchor(s.kind))
            {
                s.keeperKey = n.key, s.keeperName = n.name, s.hearts = n.Hearts();
                return;
            }
    }
    s.keeperName = FallbackKeeper(s.kind, Shops::HashMix(s.villageId, static_cast<uint32_t>(s.kind)));
}

Shops::Session ShopSystem::SessionFor(GameContext& ctx, const Village& v, Shops::Kind k) const
{
    Shops::Session s;
    s.kind = k;
    s.villageId = v.id;
    s.villageName = v.name;
    s.theme = v.theme;
    FillKeeper(ctx, s);
    return s;
}

void ShopSystem::OpenShop(GameContext& ctx, const Shops::Session& s) { ctx.ui->Open(MakeShopScreen(this, s), ctx); }
void ShopSystem::OpenMuseum(GameContext& ctx, const Shops::Session& s, int tab) { ctx.ui->Open(MakeMuseumScreen(this, s, tab), ctx); }

void ShopSystem::OpenFor(GameContext& ctx, const Shops::Session& s)
{
    if (s.kind == Shops::Kind::Museum) OpenMuseum(ctx, s, s.startTab);
    else OpenShop(ctx, s);
}

// ---------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------
int ShopSystem::SoldToday(const std::string& key) const
{
    auto it = m_sold.find(key);
    return it == m_sold.end() ? 0 : it->second;
}
void ShopSystem::AddSold(const std::string& key, int n) { m_sold[key] += n; }

void ShopSystem::RecordDonation(const std::string& key)
{
    m_order.erase(std::remove(m_order.begin(), m_order.end(), key), m_order.end());
    m_order.insert(m_order.begin(), key);
}

void ShopSystem::RebuildDonated(const GameContext& ctx)
{
    if (!ctx.collections) return;
    const auto& set = ctx.collections->donated;
    if (set.size() == m_donatedStamp && m_order.size() == m_orderStamp) return;
    m_donatedStamp = set.size();
    m_orderStamp = m_order.size();
    m_donated.clear();
    std::set<std::string> seen;
    for (const auto& k : m_order)
        if (set.count(k) && seen.insert(k).second)
            if (ItemId id = Items::Find(k); id != ITEM_NONE) m_donated.push_back(id);
    for (const auto& k : set)
        if (seen.insert(k).second)
            if (ItemId id = Items::Find(k); id != ITEM_NONE) m_donated.push_back(id);
}

void ShopSystem::OnEvent(GameContext& ctx, const GameEvent& e)
{
    if (e.type == GameEventType::ItemDonated && e.item != ITEM_NONE)
    {
        const std::string& key = Items::Get(e.item).key;
        ctx.collections->donated.insert(key);
        if (m_order.empty() || m_order.front() != key) RecordDonation(key);
    }
}

void ShopSystem::ClaimMilestones(GameContext& ctx)
{
    const int n = static_cast<int>(ctx.collections->donated.size());
    for (const Shops::Milestone& m : Shops::Milestones())
    {
        if (n < m.donations || m_claimed.count(m.donations)) continue;
        const ItemId it = m.itemKey ? Items::Find(m.itemKey) : ITEM_NONE;
        if (it != ITEM_NONE && ctx.inventory->RoomFor(it) < m.itemCount)
        {
            if (!m_noRoomToast) ctx.Toast("Museum reward waiting - make room in your bag!", UiColor::Rgb(0xFFE08A));
            m_noRoomToast = true;
            continue;
        }
        m_noRoomToast = false;
        m_claimed.insert(m.donations);
        ctx.stats->coins += m.coins;
        if (it != ITEM_NONE) ctx.game->GiveItem(it, m.itemCount, false);
        std::string msg = std::string("Museum milestone: ") + m.title + "! +" + std::to_string(m.coins) + " coins";
        if (it != ITEM_NONE) msg += " & " + std::to_string(m.itemCount) + " " + Items::Get(it).name;
        ctx.Toast(msg, UiColor::Rgb(0xFFE08A));
        PostUiSound("ui.fanfare", 1.0f);
        PostUiSound("ui.coin", 0.9f);
        ctx.Post(GameEventType::Custom, "museum:milestone:" + std::to_string(m.donations), m.donations);
        if (ctx.particles && ctx.player)
        {
            const float col[4] = {1.0f, 0.82f, 0.35f, 1.0f};
            ctx.particles->SpawnBurst(ParticleType::Sparkle, ctx.player->Position() + Vec3(0, 1.2f, 0), 40, col, 4.0f, 0.14f, 1.4f, 1.5f, 0.5f);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------
void ShopSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    if (ctx.calendar)
    {
        const int day = ctx.calendar->TotalDays();
        if (day != m_soldDay)
        {
            m_sold.clear();
            m_soldDay = day;
        }
    }
    if (ctx.collections && ctx.inventory && ctx.stats) ClaimMilestones(ctx);
    if (ctx.dimension != Dimension::Surface || !ctx.world || !ctx.player) return;

    m_scanTimer -= dt;
    const Vec3 p = ctx.player->Position();
    const float mx = p.x - static_cast<float>(m_scanX), mz = p.z - static_cast<float>(m_scanZ);
    if (m_scanTimer <= 0.0f || mx * mx + mz * mz > RESCAN_MOVE * RESCAN_MOVE)
    {
        ScanVillages(ctx);
        m_scanTimer = 15.0f;
    }
    // Nearest shop door.
    m_nearVillage = m_nearSpot = -1;
    float best = TALK_RANGE * TALK_RANGE;
    for (size_t i = 0; i < m_villages.size(); ++i)
        for (size_t j = 0; j < m_villages[i].spots.size(); ++j)
        {
            const ShopSpot& s = m_villages[i].spots[j];
            const float dx = p.x - (static_cast<float>(s.x) + 0.5f), dz = p.z - (static_cast<float>(s.z) + 0.5f);
            const float dy = p.y - static_cast<float>(s.y);
            const float d2 = dx * dx + dz * dz;
            if (d2 < best && std::fabs(dy) < 3.5f) best = d2, m_nearVillage = static_cast<int>(i), m_nearSpot = static_cast<int>(j);
        }
    RunDemo(ctx);
}

bool ShopSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || use.entity || ctx.dimension != Dimension::Surface) return false;
    if (m_nearVillage < 0 || m_nearSpot < 0 || ctx.ui->IsOpen()) return false;
    const Village& v = m_villages[static_cast<size_t>(m_nearVillage)];
    const ShopSpot& s = v.spots[static_cast<size_t>(m_nearSpot)];
    if (use.hasBlock)
    {
        // Building next to a door keeps working: only a click on something close to the door opens the shop.
        const float dx = static_cast<float>(use.block[0] - s.x), dy = static_cast<float>(use.block[1] - s.y), dz = static_cast<float>(use.block[2] - s.z);
        if (dx * dx + dy * dy + dz * dz > 6.25f * 1.8f) return false;
        if (use.item != ITEM_NONE && Items::Get(use.item).category == ItemCategory::Block) return false;
    }
    OpenFor(ctx, SessionFor(ctx, v, s.kind));
    return true;
}

void ShopSystem::GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out)
{
    (void)ctx;
    Shops::Kind k;
    if (!Shops::KindFromRole(npc.role, k)) return;
    Shops::Session s;
    s.kind = k;
    s.villageId = npc.villageId;
    s.villageName = npc.villageName;
    s.theme = npc.theme;
    s.keeperKey = npc.key;
    s.keeperName = npc.name;
    s.hearts = npc.Hearts();
    auto opener = [this, s](int tab) {
        return [this, s, tab](GameContext& c) {
            Shops::Session ss = s;
            ss.startTab = tab;
            if (ss.kind == Shops::Kind::Museum) OpenMuseum(c, ss, tab);
            else OpenShop(c, ss);
        };
    };
    if (k == Shops::Kind::Museum)
    {
        out.push_back({"Donate to the museum", opener(0), 60});
        out.push_back({"View the collection", opener(1), 40});
        return;
    }
    out.push_back({k == Shops::Kind::Cafe ? "See the menu" : "Browse wares", opener(0), 60});
    out.push_back({"Sell something", opener(1), 40});
    if (k == Shops::Kind::Blacksmith) out.push_back({"Upgrade my tools", opener(2), 50});
}

void ShopSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (m_museums.empty() || ctx.dimension != Dimension::Surface) return;
    RebuildDonated(ctx);
    m_displays.Collect(ctx, m_museums, m_donated, out);
}

void ShopSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    if (m_nearVillage < 0 || m_nearSpot < 0 || (ctx.ui && ctx.ui->IsOpen())) return;
    const Village& v = m_villages[static_cast<size_t>(m_nearVillage)];
    const Shops::Kind k = v.spots[static_cast<size_t>(m_nearSpot)].kind;
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    const std::string label = k == Shops::Kind::Museum ? "Visit the Museum" : std::string("Enter the ") + Shops::KindTitle(k);
    const float w = p.TextW(label, 1.0f) + 54.0f;
    const float bob = std::sin(ctx.time * 3.0f) * 1.2f;
    const UiRect r{std::floor((p.Width() - w) * 0.5f), p.Height() * 0.66f + bob, w, 20};
    p.Plate(r, 6);
    p.Rect({r.x + 5, r.y + 4, 28, 12}, UiColor::Mix(Shops::KindColor(k), UiColor::Rgb(0xFFF6E0), 0.3f), 4, UiTheme::woodDark, 1);
    p.TextIn({r.x + 5, r.y + 4, 28, 12}, "RMB", 0.75f, UiTheme::woodDark, 1);
    p.TextIn({r.x + 36, r.y, r.w - 40, r.h}, label, 1.0f, UiTheme::textLight, 0, UiTheme::textShadow);
}

// ---------------------------------------------------------------------------------------------
// Save / load
// ---------------------------------------------------------------------------------------------
void ShopSystem::Save(SaveWriter& w) const
{
    w.I32(1);
    w.I32(m_soldDay);
    w.I32(static_cast<int>(m_sold.size()));
    for (const auto& [k, n] : m_sold) w.Str(k), w.I32(n);
    w.I32(static_cast<int>(m_order.size()));
    for (const auto& k : m_order) w.Str(k);
    w.I32(static_cast<int>(m_claimed.size()));
    for (int c : m_claimed) w.I32(c);
}

void ShopSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    const int ver = r.I32();
    if (ver != 1) return;
    m_soldDay = r.I32();
    m_sold.clear();
    m_order.clear();
    m_claimed.clear();
    int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i)
    {
        std::string k = r.Str();
        m_sold[k] = r.I32();
    }
    n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i) m_order.push_back(r.Str());
    n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i) m_claimed.insert(r.I32());
    m_donatedStamp = ~static_cast<size_t>(0);
}

// ---------------------------------------------------------------------------------------------
// Debug hooks: VOXEL_SHOP_DEMO=general|blacksmith|tailor|fishmonger|cafe|museum  (VOXEL_SHOP_TAB=n),
//              VOXEL_MUSEUM_DEMO=1 (marks the collection as donated so the exhibits show).
// ---------------------------------------------------------------------------------------------
void ShopSystem::RunDemo(GameContext& ctx)
{
    if (m_demoKind.empty() || m_demoDone) return;
    if (m_frame == 6 && (m_demoKind == "museum" || m_demoKind == "museum_displays"))
    {
        // Donate everything except the last three donatable items (they stay in the bag for the donate tab).
        std::vector<ItemId> all;
        for (int id = 1; id < Items::Count(); ++id)
            if (Items::Get(static_cast<ItemId>(id)).flags & ITEMF_DONATABLE) all.push_back(static_cast<ItemId>(id));
        const size_t keep = m_demoKind == "museum" ? 3 : 0;
        for (size_t i = 0; i + keep < all.size(); ++i)
        {
            const std::string& k = Items::Get(all[i]).key;
            ctx.collections->donated.insert(k);
            ctx.collections->discovered.insert(k);
            RecordDonation(k);
        }
        for (size_t i = all.size() > keep ? all.size() - keep : 0; i < all.size(); ++i) ctx.game->GiveItem(all[i], 1, false);
    }
    if (m_frame == 10 && m_demoKind != "museum_displays")
    {
        ctx.stats->coins = 1500;
        if (m_demoKind != "museum")
            for (int i = Inventory::HOTBAR; i < Inventory::SLOTS; ++i) ctx.inventory->Slot(i) = ItemStack{};
        const char* give[] = {"tool.pickaxe.copper", "tool.axe.basic", "weapon.sword.iron", "ingot.copper", "ingot.iron", "ingot.gold", "ore.coal",
                              "food.bread", "material.wood"};
        for (const char* k : give)
            if (ItemId id = Items::Find(k); id != ITEM_NONE) ctx.game->GiveItem(id, std::strncmp(k, "ingot", 5) == 0 ? 12 : 4, false);
        int extra = 0;
        for (int id = 1; id < Items::Count() && extra < 5; ++id)
        {
            const ItemDef& d = Items::Get(static_cast<ItemId>(id));
            if (d.sellPrice > 0 && (d.category == ItemCategory::Fish || d.category == ItemCategory::Crop || d.category == ItemCategory::Forage ||
                                    d.category == ItemCategory::Bug || d.key.rfind("drink.", 0) == 0 || d.key.rfind("bait.", 0) == 0))
                ctx.game->GiveItem(static_cast<ItemId>(id), 3, false), ++extra;
        }
    }
    if (m_frame == 40 && m_demoKind != "museum_displays")
    {
        Shops::Kind k = Shops::Kind::General;
        if (!Shops::KindFromName(m_demoKind, k)) k = Shops::Kind::General;
        Shops::Session s;
        s.kind = k;
        bool found = false;
        for (const Village& v : m_villages)
            for (const ShopSpot& sp : v.spots)
                if (sp.kind == k && !found)
                {
                    s = SessionFor(ctx, v, k);
                    found = true;
                }
        if (!found) FillKeeper(ctx, s);
        s.hearts = std::max(s.hearts, 6);
        if (const char* t = std::getenv("VOXEL_SHOP_TAB")) s.startTab = std::atoi(t);
        OpenFor(ctx, s);
        m_demoDone = true;
    }
}
