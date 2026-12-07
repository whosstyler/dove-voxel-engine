// The always-on HUD: hotbar, health / energy, clock + weather, minimap, region banner. Also owns the explored-map
// cache, remembers discovered landmarks and registers the standard screens (see GameScreens.cpp).
#include "ui/HudSystem.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "ui/GameScreens.h"
#include "ui/UiSprites.h"
#include "ui/Widgets.h"
#include "world/World.h"

using UiColor::Rgb;

REGISTER_GAME_SYSTEM(HudSystem, SYS_ORDER_HUD);

namespace
{
constexpr int MINI_N = 96;           // minimap texels (= blocks at 1 block per texel)
constexpr float MINI_DIAMETER = 80;  // logical px
constexpr float DISCOVER_RADIUS = 56.0f;

std::string SettingsPath() { return SaveDirectory() + "settings.cfg"; }

const std::vector<float>& MiniMask()
{
    static std::vector<float> mask = [] {
        std::vector<float> m(static_cast<size_t>(MINI_N) * MINI_N);
        for (int j = 0; j < MINI_N; ++j)
            for (int i = 0; i < MINI_N; ++i)
            {
                const float dx = i + 0.5f - MINI_N * 0.5f, dy = j + 0.5f - MINI_N * 0.5f;
                const float d = std::sqrt(dx * dx + dy * dy);
                m[static_cast<size_t>(j) * MINI_N + i] = std::max(0.0f, std::min(1.0f, (MINI_N * 0.5f - d) * 0.8f));
            }
        return m;
    }();
    return mask;
}

float Daylight(float tod)
{
    return SmoothStep(0.2f, 0.3f, tod) * (1.0f - SmoothStep(0.76f, 0.86f, tod));
}

// ---- debug demo items (VOXEL_UI_DEMO=1): sprite icons for testing the atlas, collections, tooltips ----
struct Spr
{
    uint32_t* px;
    int n;
    void Set(int x, int y, uint32_t c)
    {
        if (x >= 0 && y >= 0 && x < n && y < n) px[y * n + x] = c;
    }
    void Ellipse(float cx, float cy, float rx, float ry, uint32_t c)
    {
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
            {
                const float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
                if (dx * dx + dy * dy <= 1.0f) Set(x, y, c);
            }
    }
    void Box(int x0, int y0, int x1, int y1, uint32_t c)
    {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) Set(x, y, c);
    }
    void Outline(uint32_t c)
    {
        std::vector<uint32_t> out(px, px + n * n);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if ((px[y * n + x] >> 24) == 0)
                {
                    auto a = [&](int xx, int yy) { return xx >= 0 && yy >= 0 && xx < n && yy < n && (px[yy * n + xx] >> 24) != 0; };
                    if (a(x + 1, y) || a(x - 1, y) || a(x, y + 1) || a(x, y - 1)) out[static_cast<size_t>(y * n + x)] = c;
                }
        std::copy(out.begin(), out.end(), px);
    }
};

template <uint32_t C> void PaintDemoFish(uint32_t* px, int size)
{
    Spr s{px, size};
    const uint32_t body = UiColor::Rgb(C);
    s.Ellipse(14, 16, 10, 6.5f, body);
    for (int i = 0; i < 9; ++i) s.Box(23 + i / 2, 16 - i, 23 + i / 2 + 1, 16 + i, body); // tail fin
    s.Ellipse(14, 19, 8, 3, UiColor::Mix(body, 0xFFFFFFFFu, 0.45f));                      // belly
    s.Box(9, 10, 18, 11, UiColor::Shade(body, 0.75f));                                    // back stripe
    s.Set(8, 14, 0xFF202020u), s.Set(8, 13, 0xFFFFFFFFu);
    s.Outline(UiColor::Shade(body, 0.35f));
}

template <uint32_t C> void PaintDemoBug(uint32_t* px, int size)
{
    Spr s{px, size};
    const uint32_t body = UiColor::Rgb(C);
    for (int i = 0; i < 3; ++i) s.Box(7, 12 + i * 5, 24, 12 + i * 5, 0xFF302820u); // legs
    s.Ellipse(16, 17, 8, 10, body);
    s.Box(15, 8, 16, 26, UiColor::Shade(body, 0.6f));
    s.Ellipse(16, 8, 4, 3.5f, 0xFF302820u);
    s.Set(11, 13, 0xFF202020u), s.Set(20, 18, 0xFF202020u), s.Set(12, 21, 0xFF202020u), s.Set(21, 12, 0xFF202020u);
    s.Outline(0xFF1A1410u);
}

void PaintDemoVase(uint32_t* px, int size)
{
    Spr s{px, size};
    const uint32_t gold = UiColor::Rgb(0xE8B64A);
    s.Ellipse(16, 18, 8, 9, gold);
    s.Box(12, 5, 20, 11, gold);
    s.Box(10, 4, 22, 5, UiColor::Shade(gold, 1.1f));
    s.Box(11, 26, 21, 28, UiColor::Shade(gold, 0.8f));
    s.Box(9, 17, 23, 18, UiColor::Rgb(0xB8863A));
    s.Ellipse(12, 14, 2, 4, UiColor::Mix(gold, 0xFFFFFFFFu, 0.5f));
    s.Outline(UiColor::Rgb(0x5E3E10));
}

void PaintDemoPickaxe(uint32_t* px, int size)
{
    Spr s{px, size};
    for (int i = 0; i < 20; ++i) s.Box(8 + i, 24 - i, 9 + i, 25 - i, UiColor::Rgb(0x9A6A38)); // handle
    for (int i = -8; i <= 8; ++i)
    {
        const int y = 7 + (i * i) / 14;
        s.Box(20 + i, y, 20 + i + 1, y + 2, UiColor::Rgb(0xC3CAD3));
    }
    s.Box(16, 8, 24, 9, UiColor::Rgb(0xE6EBF0));
    s.Outline(UiColor::Rgb(0x3A2A1C));
}

void RegisterDemoItems()
{
    auto reg = [](const char* key, const char* name, const char* desc, ItemCategory cat, void (*paint)(uint32_t*, int),
                  uint32_t color, int rarity, int sell) {
        ItemDef d;
        d.key = key;
        d.name = name;
        d.description = desc;
        d.category = cat;
        d.paintIcon = paint;
        d.iconColor = color;
        d.rarity = static_cast<uint8_t>(rarity);
        d.sellPrice = sell;
        d.maxStack = cat == ItemCategory::Tool ? 1 : 99;
        d.flags = ITEMF_GIFTABLE | ITEMF_DONATABLE;
        Items::Register(d);
    };
    reg("demo.fish.koi", "Koi", "A shimmering pond fish that loves calm water.", ItemCategory::Fish, PaintDemoFish<0xFF8A3C>, 0, 2, 300);
    reg("demo.fish.carp", "Carp", "Common and cheerful. Found in rivers.", ItemCategory::Fish, PaintDemoFish<0x7FA8C9>, 0, 0, 60);
    reg("demo.fish.trout", "Trout", "Likes cold, fast water.", ItemCategory::Fish, PaintDemoFish<0xA8C97F>, 0, 1, 120);
    reg("demo.bug.beetle", "Emerald Beetle", "Gleams in the afternoon sun.", ItemCategory::Bug, PaintDemoBug<0x4CB86A>, 0, 1, 150);
    reg("demo.bug.ladybug", "Ladybug", "Good luck, they say.", ItemCategory::Bug, PaintDemoBug<0xE8483C>, 0, 0, 40);
    reg("demo.relic.vase", "Golden Vase", "A relic from a forgotten age.", ItemCategory::Relic, PaintDemoVase, 0, 3, 900);
    reg("demo.relic.tablet", "Stone Tablet", "Covered in tiny carvings.", ItemCategory::Relic, nullptr, 0xA9A39A, 2, 500);
    reg("demo.tool.pickaxe", "Copper Pickaxe", "Digs through stone a bit faster.", ItemCategory::Tool, PaintDemoPickaxe, 0, 0, 80);
    reg("demo.gem", "Moonstone", "Glows softly in the dark.", ItemCategory::Gem, nullptr, 0x9CB8FF, 4, 700);
    const ItemId pick = Items::Find("demo.tool.pickaxe");
    (void)pick;
}

bool DemoEnabled()
{
    const char* e = std::getenv("VOXEL_UI_DEMO");
    return e && e[0] == '1';
}
} // namespace

// ---------------------------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------------------------
void HudSystem::RegisterContent()
{
    if (DemoEnabled()) RegisterDemoItems();
}

void HudSystem::Init(GameContext& ctx)
{
    // Persisted user settings.
    if (FILE* f = std::fopen(SettingsPath().c_str(), "r"))
    {
        char line[128];
        while (std::fgets(line, sizeof(line), f))
        {
            float v = 0;
            if (std::sscanf(line, "volume=%f", &v) == 1) settings.volume = std::max(0.0f, std::min(1.0f, v));
            else if (std::sscanf(line, "music=%f", &v) == 1) settings.music = std::max(0.0f, std::min(1.0f, v));
            else if (std::sscanf(line, "sfx=%f", &v) == 1) settings.sfx = std::max(0.0f, std::min(1.0f, v));
            else if (std::sscanf(line, "hudScale=%f", &v) == 1) settings.hudScale = std::max(0.75f, std::min(1.5f, v));
        }
        std::fclose(f);
    }
    ApplySettings(ctx);
    RegisterGameScreens(ctx, this);
    if (const char* t = std::getenv("VOXEL_OPEN_TAB")) debugTab = std::atoi(t);
}

void HudSystem::ApplySettings(GameContext& ctx)
{
    SetUiUserScale(settings.hudScale);
    if (ctx.game)
    {
        ctx.game->masterVolume = settings.volume;
        ctx.game->musicVolume = settings.music;
        ctx.game->sfxVolume = settings.sfx;
    }
}

void HudSystem::SaveSettings() const
{
    std::error_code ec;
    std::filesystem::create_directories(SaveDirectory(), ec);
    if (FILE* f = std::fopen(SettingsPath().c_str(), "w"))
    {
        std::fprintf(f, "volume=%.2f\nmusic=%.2f\nsfx=%.2f\nhudScale=%.2f\n", settings.volume, settings.music, settings.sfx,
                     settings.hudScale);
        std::fclose(f);
    }
}

void HudSystem::OnNewGame(GameContext& ctx)
{
    m_map.Clear();
    m_landmarks.clear();
    if (DemoEnabled())
    {
        const char* gifts[] = {"demo.fish.koi", "demo.fish.carp", "demo.bug.beetle", "demo.relic.vase", "demo.tool.pickaxe", "demo.gem"};
        const int counts[] = {3, 12, 1, 1, 1, 5};
        for (int i = 0; i < 6; ++i) ctx.game->GiveItem(Items::Find(gifts[i]), counts[i], false);
        ctx.collections->donated.insert("demo.fish.koi");
    }
}

void HudSystem::OnDimensionChanged(GameContext&)
{
    m_miniRevision = 0xFFFFFFFFu;
    m_scanTimer = 0.0f;
    m_shownRegion = Region::Count; // announce the new place
}

void HudSystem::Remember(const StructureInfo& s, Dimension d)
{
    for (KnownLandmark& k : m_landmarks)
        if (k.id == s.id && k.dim == static_cast<int>(d))
        {
            k.name = s.name;
            return;
        }
    KnownLandmark k;
    k.id = s.id, k.name = s.name, k.type = s.type, k.dim = static_cast<int>(d), k.x = s.x, k.y = s.y, k.z = s.z;
    m_landmarks.push_back(std::move(k));
}

void HudSystem::ScanStructures(GameContext& ctx, int x, int z, int radius)
{
    if (!ctx.world) return;
    std::vector<StructureInfo> found;
    ctx.world->FindStructures(x - radius, z - radius, x + radius, z + radius, found);
    for (const StructureInfo& s : found) Remember(s, ctx.dimension);
}

void HudSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.world || !ctx.player || !ctx.inventory) return;
    ++m_frame;

    // ---- debug: open a screen a few frames after start (screenshots) ----
    if (!m_debugOpened && m_frame == 8)
    {
        m_debugOpened = true;
        if (const char* e = std::getenv("VOXEL_OPEN_SCREEN"))
        {
            // demo_dialogue / demo_confirm show the toolkit's dialogue box and confirm dialog.
            if (!std::strcmp(e, "demo_dialogue"))
                OpenDialogue(ctx, "Mayor Tom", {"Welcome to Willowbrook! The river is full of koi this season.", "Would you like to see the museum?"},
                             {"Yes please", "Maybe later"}, [](int) {});
            else if (!std::strcmp(e, "demo_confirm"))
                OpenConfirm(ctx, "Sell everything?", "Sell all 12 Carp for 600 coins?", [](bool) {}, "Sell", "Keep");
            else if (*e)
                ctx.ui->OpenByName(e, ctx);
            ctx.Toast("Picked up Koi x2", 0xFFFFE9A8u);
        }
    }

    // ---- hotbar name popup ----
    const int sel = ctx.inventory->SelectedIndex();
    const ItemStack& st = ctx.inventory->Selected();
    const ItemId item = st.Empty() ? ITEM_NONE : st.id;
    if (sel != m_lastSlot || item != m_lastItem)
    {
        m_popupTime = m_lastSlot < 0 ? 99.0f : 0.0f;
        m_lastSlot = sel;
        m_lastItem = item;
    }
    m_popupTime += dt;

    // ---- region banner: announce a place after standing in it for a moment ----
    if (ctx.region != m_candidate || ctx.dimension != m_candidateDim)
    {
        m_candidate = ctx.region;
        m_candidateDim = ctx.dimension;
        m_candidateTime = 0.0f;
    }
    else
        m_candidateTime += dt;
    if ((m_candidate != m_shownRegion || m_candidateDim != m_shownDim) &&
        (m_candidateTime > 1.2f || m_shownRegion == Region::Count))
    {
        m_shownRegion = m_candidate;
        m_shownDim = m_candidateDim;
        m_bannerTime = 0.0f;
        m_bannerText = RegionName(m_shownRegion);
        m_bannerSub = m_shownDim == Dimension::Surface ? "" : DimensionName(m_shownDim);
    }
    m_bannerTime += dt;

    // ---- map + minimap ----
    const Vec3 pos = ctx.player->Position();
    const MapCache::Mode mode = MapCache::ModeFor(ctx.dimension, ctx.region);
    m_map.Update(*ctx.world, ctx.dimension, mode, pos, ctx.time);
    UpdateMinimap(ctx);

    // ---- structures: remember what is around, discover what is close ----
    m_scanTimer -= dt;
    if (m_scanTimer <= 0.0f)
    {
        m_scanTimer = 1.5f;
        const int px = FloorToInt(pos.x), pz = FloorToInt(pos.z);
        ScanStructures(ctx, px, pz, 160);
        for (const KnownLandmark& k : m_landmarks)
        {
            if (k.dim != static_cast<int>(ctx.dimension) || ctx.collections->landmarks.count(k.id)) continue;
            const float dx = static_cast<float>(k.x) - pos.x, dz = static_cast<float>(k.z) - pos.z;
            if (dx * dx + dz * dz > DISCOVER_RADIUS * DISCOVER_RADIUS) continue;
            ctx.collections->landmarks.insert(k.id);
            ctx.Post(GameEventType::LandmarkDiscovered, k.name, static_cast<int64_t>(k.id));
            ctx.Toast("Discovered: " + k.name, 0xFF6BD6FFu);
            PostUiSound("ui.quest", 0.7f);
        }
    }
}

void HudSystem::OnEvent(GameContext&, const GameEvent&) {}

void HudSystem::UpdateMinimap(GameContext& ctx)
{
    if (m_mini.width != MINI_N)
    {
        m_mini.width = m_mini.height = MINI_N;
        m_mini.pixels.assign(static_cast<size_t>(MINI_N) * MINI_N, 0);
    }
    const Vec3 pos = ctx.player->Position();
    const int px = FloorToInt(pos.x), pz = FloorToInt(pos.z);
    const MapCache::Mode mode = MapCache::ModeFor(ctx.dimension, ctx.region);
    const int dim = static_cast<int>(ctx.dimension), md = static_cast<int>(mode);
    if (px == m_miniX && pz == m_miniZ && m_map.Revision() == m_miniRevision && dim == m_miniDim && md == m_miniMode) return;
    m_miniX = px, m_miniZ = pz, m_miniRevision = m_map.Revision(), m_miniDim = dim, m_miniMode = md;

    m_map.Compose(m_mini, ctx.dimension, mode, px - MINI_N / 2, pz + MINI_N / 2, 1, 0u);
    const std::vector<float>& mask = MiniMask();
    for (size_t i = 0; i < m_mini.pixels.size(); ++i)
    {
        uint32_t c = m_mini.pixels[i];
        if ((c >> 24) == 0) continue;
        const uint32_t a = static_cast<uint32_t>(255.0f * mask[i]);
        m_mini.pixels[i] = (c & 0x00FFFFFFu) | (a << 24);
    }
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------
void HudSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    if (!ctx.inventory || !ctx.stats || !ctx.calendar) return;
    ui.replacesHotbar = true;
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    DrawMinimap(ctx, p);
    DrawClock(ctx, p);
    DrawHotbar(ctx, p);
    DrawBars(ctx, p);
    DrawRegionBanner(ctx, p);
}

void HudSystem::DrawMinimap(const GameContext& ctx, UiPainter& p)
{
    using namespace UiTheme;
    if (!ctx.player) return;
    const float D = MINI_DIAMETER;
    const UiRect r{9.0f, 9.0f, D, D};
    const float rad = D * 0.5f;
    const float cx = r.CenterX(), cy = r.CenterY();

    p.Shadow(r.Inset(-3), rad + 3, 6, shadow, 2);
    p.Rect(r.Inset(-3), woodDark, rad + 3);
    p.Rect(r.Inset(-2), woodMid, rad + 2, 0, 0, woodBottom);
    p.Rect(r, Rgb(0x2B2118), rad, woodDark, 1);

    // Day/night tint on the map itself.
    float f = 1.0f;
    if (ctx.dimension == Dimension::Surface && ctx.region != Region::Caves) f = 0.55f + 0.45f * Daylight(ctx.calendar->timeOfDay);
    const uint32_t g = static_cast<uint32_t>(f * 255.0f);
    p.Image(r, &m_mini, 0xFF000000u | (g << 16) | (g << 8) | g);
    p.Rect(r, 0, rad, UiColor::Rgb(0xFFF2D0, 120), 1); // inner light line (drawn as a ring)

    // Landmarks of this dimension: icons at their place, clamped to the rim.
    const Vec3 pos = ctx.player->Position();
    const float sc = D / static_cast<float>(MINI_N);
    for (const KnownLandmark& k : m_landmarks)
    {
        if (k.dim != static_cast<int>(ctx.dimension)) continue;
        if (!ctx.collections->landmarks.count(k.id) && k.type != StructureType::PlayerHome) continue;
        float dx = (static_cast<float>(k.x) + 0.5f - pos.x) * sc, dy = -(static_cast<float>(k.z) + 0.5f - pos.z) * sc;
        float len = std::sqrt(dx * dx + dy * dy);
        const float maxLen = rad - 5.0f;
        float alpha = 1.0f;
        if (len > maxLen)
        {
            dx *= maxLen / len, dy *= maxLen / len;
            alpha = 0.75f;
        }
        const UiRect ir{cx + dx - 5.0f, cy + dy - 5.0f, 10.0f, 10.0f};
        p.Image(ir, UiSpriteImage(UiMarkerFor(k.type)), UiColor::Alpha(0xFFFFFFFFu, alpha));
    }
    // Player arrow (rotates with the view direction; north is up, +Z is north).
    p.Image({cx - 5.5f, cy - 5.5f, 11.0f, 11.0f}, UiSpriteImage(UiSprite::Arrow), 0xFFFFFFFFu, ctx.player->Yaw());

    // North badge + coordinates.
    const UiRect nb{cx - 5.5f, r.y - 4.0f, 11.0f, 10.0f};
    p.Rect(nb, plate, 3, plateLine, 1, plateBottom);
    p.TextIn(nb, "N", 0.75f, textGold, 1, textShadow);
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%d, %d", FloorToInt(pos.x), FloorToInt(pos.z));
    const float tw = p.TextW(buf, 0.75f) + 10.0f;
    const UiRect cb{cx - tw * 0.5f, r.Bottom() + 1.0f, tw, 11.0f};
    p.Plate(cb, 4);
    p.TextIn(cb, buf, 0.75f, Rgb(0xE8D5B0), 1, textShadow);
}

void HudSystem::DrawClock(const GameContext& ctx, UiPainter& p)
{
    using namespace UiTheme;
    const Calendar& cal = *ctx.calendar;
    const float W = 132.0f, H = 64.0f;
    const UiRect r{p.Width() - W - 8.0f, 8.0f, W, H};
    p.Plate(r, 6);

    // Row 1: sun / moon, time, weather.
    const bool night = cal.IsNight();
    p.Image({r.x + 6, r.y + 5, 16, 16}, UiSpriteImage(night ? UiSprite::Moon : UiSprite::Sun));
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", cal.Hour(), cal.Minute());
    p.Text(r.x + 27, r.y + 7, buf, 1.5f, textLight, 0, textShadow);

    const bool surface = ctx.dimension == Dimension::Surface && ctx.region != Region::Caves;
    if (surface && ctx.weather)
    {
        const bool cold = ctx.region == Region::Snow || ctx.region == Region::SnowyPeaks || ctx.region == Region::Taiga ||
                          cal.season == Season::Winter;
        const float rain = ctx.weather->Rain();
        const float tod = cal.timeOfDay;
        UiSprite icon = UiSprite::Count;
        if (ctx.weather->Kind() == WeatherKind::Storm && rain > 0.2f) icon = UiSprite::Storm;
        else if (rain > 0.08f) icon = cold ? UiSprite::Snow : UiSprite::Rain;
        else if (ctx.region == Region::Swamp || (tod > 0.2f && tod < 0.31f)) icon = UiSprite::Fog;
        else if (ctx.weather->CloudCover() > 0.6f) icon = UiSprite::Cloud;
        if (icon != UiSprite::Count) p.Image({r.Right() - 22, r.y + 5, 16, 16}, UiSpriteImage(icon));
    }

    // Row 2: weekday, season + day.
    const int season = static_cast<int>(cal.season);
    std::snprintf(buf, sizeof(buf), "%s ", cal.WeekdayName());
    p.Text(r.x + 7, r.y + 26, buf, 1.0f, Rgb(0xD9C7A4), 0, textShadow);
    std::snprintf(buf, sizeof(buf), "%s %d", SeasonName(cal.season), cal.day);
    p.Text(r.x + 7 + 32, r.y + 26, buf, 1.0f, SeasonColor(season), 0, textShadow);

    // Row 3: day progress (6:00 .. 6:00): gold daytime, blue night, a knob for now.
    const UiRect tr{r.x + 7, r.y + 38, r.w - 14, 4};
    p.Rect(tr, Rgb(0x4B5A92), 2);
    p.Rect({tr.x, tr.y, tr.w * 0.6f, tr.h}, Rgb(0xF2C75C), 2);
    float t = cal.timeOfDay - 0.25f;
    if (t < 0) t += 1.0f;
    p.Rect({tr.x + tr.w * t - 2.0f, tr.y - 1.5f, 4.0f, 7.0f}, Rgb(0xFFFFFF), 2, Rgb(0x5C3A1E), 1);

    // Row 4: coins.
    p.Image({r.x + 6, r.y + 46, 13, 13}, UiSpriteImage(UiSprite::Coin));
    std::snprintf(buf, sizeof(buf), "%d", ctx.stats->coins);
    p.Text(r.x + 23, r.y + 49, buf, 1.0f, textGold, 0, textShadow);
}

void HudSystem::DrawHotbar(const GameContext& ctx, UiPainter& p)
{
    using namespace UiTheme;
    const float slot = 22.0f, gap = 2.0f, pad = 4.0f;
    const float w = 9 * slot + 8 * gap + 2 * pad, h = slot + 2 * pad;
    const UiRect bar{std::floor((p.Width() - w) * 0.5f), p.Height() - h - 5.0f, w, h};
    p.Plate(bar, 6);
    const int sel = ctx.inventory->SelectedIndex();
    const float bob = std::sin(ctx.time * 3.0f) * 0.6f;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < Inventory::HOTBAR; ++i)
        {
            const bool isSel = i == sel;
            if (isSel != (pass == 1)) continue;
            UiRect s{bar.x + pad + static_cast<float>(i) * (slot + gap), bar.y + pad, slot, slot};
            if (isSel) s = s.Inset(-1.5f);
            const ItemStack& st = ctx.inventory->Slot(i);
            if (isSel)
            {
                p.Shadow(s.Inset(-1), 5, 5, UiColor::Alpha(gold, 0.6f));
                p.Rect(s, UiColor::Rgb(0xFFF1CF, 78), 4, gold, 1.5f, UiColor::Rgb(0xFFE3A8, 52));
            }
            else
                p.Rect(s, UiColor::Rgb(0xFFF1CF, 30), 3, UiColor::Rgb(0xFFF1CF, 36), 1);
            if (!st.Empty())
            {
                const float off = isSel ? bob : 0.0f;
                p.Item(s.x + 2, s.y + 2 + off, s.w - 4, st.id, st.count);
            }
            const char key[2] = {static_cast<char>('1' + i), 0};
            p.Text(s.x + 2.0f, s.y + 1.5f, key, 0.5f, UiColor::Rgb(0xFFF1CF, isSel ? 230 : 120), 0, 0);
        }

    // Item name popup above the bars.
    const ItemStack& cur = ctx.inventory->Selected();
    if (!cur.Empty() && m_popupTime < 2.3f)
    {
        const ItemDef& d = Items::Get(cur.id);
        const float a = 1.0f - SmoothStep(1.5f, 2.3f, m_popupTime);
        const float rise = (1.0f - SmoothStep(0.0f, 0.18f, m_popupTime)) * 4.0f;
        const uint32_t col = d.rarity > 0 ? RarityColor(d.rarity) : textLight;
        const float tw = p.TextW(d.name, 1.0f) + 16.0f;
        const UiRect nr{std::floor(bar.CenterX() - tw * 0.5f), bar.y - 41.0f + rise, tw, 14.0f};
        p.Rect(nr, UiColor::Alpha(Rgb(0x3A2818, 200), a), 5, UiColor::Alpha(plateLine, a), 1, UiColor::Alpha(Rgb(0x2A1B0E, 200), a));
        p.TextIn(nr, d.name, 1.0f, UiColor::Alpha(col, a), 1, UiColor::Alpha(textShadow, a));
    }
}

void HudSystem::DrawBars(const GameContext& ctx, UiPainter& p)
{
    using namespace UiTheme;
    const PlayerStats& s = *ctx.stats;
    const float slot = 22.0f, gap = 2.0f, pad = 4.0f;
    const float w = 9 * slot + 8 * gap + 2 * pad, h = slot + 2 * pad;
    const float x0 = std::floor((p.Width() - w) * 0.5f), y0 = p.Height() - h - 5.0f - 19.0f;

    // Hearts: one per 20 hp, filled left to right.
    const int hearts = std::max(1, std::min(10, static_cast<int>(std::ceil(s.maxHealth / 20.0f))));
    const float perHeart = s.maxHealth / static_cast<float>(hearts);
    const bool low = s.health < s.maxHealth * 0.3f;
    const float beat = low ? std::max(0.0f, std::sin(ctx.time * 8.0f)) : 0.0f;
    for (int i = 0; i < hearts; ++i)
    {
        const float frac = std::max(0.0f, std::min(1.0f, (s.health - static_cast<float>(i) * perHeart) / perHeart));
        const UiRect hr{x0 + static_cast<float>(i) * 15.0f, y0 - beat * 1.0f, 16.0f, 16.0f};
        p.Image(hr, UiSpriteImage(UiSprite::HeartEmpty));
        if (frac > 0.0f)
        {
            // Half-heart steps look more like a game than a smooth sliver.
            const float q = frac >= 0.99f ? 1.0f : (frac > 0.5f ? 0.75f : (frac > 0.2f ? 0.5f : 0.3f));
            const uint32_t tint = s.hurtFlash > 0.0f ? UiColor::Mix(0xFFFFFFFFu, UiColor::Rgb(0xFF9090), s.hurtFlash) : 0xFFFFFFFFu;
            p.ImageUV({hr.x, hr.y, 16.0f * q, 16.0f}, UiSpriteImage(UiSprite::HeartFull), 0, 0, q, 1, tint);
        }
    }

    // Energy: bolt + bar on the right.
    const float bw = 96.0f;
    const UiRect bolt{x0 + w - bw - 18.0f, y0 + 1.0f, 14.0f, 14.0f};
    p.Image(bolt, UiSpriteImage(UiSprite::Bolt));
    const float ef = s.maxEnergy > 0 ? s.energy / s.maxEnergy : 0.0f;
    uint32_t top = Rgb(0xB6EE7A), bottom = Rgb(0x6EBE4A);
    if (ef < 0.3f) top = Rgb(0xFFC15A), bottom = Rgb(0xE8892E);
    p.Bar({bolt.Right() + 3.0f, y0 + 4.0f, bw, 8.0f}, ef, top, bottom);
}

void HudSystem::DrawRegionBanner(const GameContext&, UiPainter& p)
{
    using namespace UiTheme;
    const float t = m_bannerTime;
    if (t > 4.4f || m_bannerText.empty()) return;
    const float a = SmoothStep(0.0f, 0.8f, t) * (1.0f - SmoothStep(3.3f, 4.4f, t));
    const float slide = (1.0f - SmoothStep(0.0f, 0.9f, t)) * 5.0f;
    const float y = 44.0f - slide;
    const float tw = p.TextW(m_bannerText, 2.0f);
    const float cx = p.Width() * 0.5f;
    p.Text(cx, y, m_bannerText, 2.0f, UiColor::Alpha(textLight, a), 1, UiColor::Alpha(Rgb(0x2A1608, 230), a));
    // Ornament: a thin line with a diamond under the title.
    const float ly = y + 21.0f;
    p.Rect({cx - tw * 0.5f - 6.0f, ly, tw + 12.0f, 1.0f}, UiColor::Alpha(Rgb(0xFFE9B8, 190), a), 0.5f);
    p.Rect({cx - 2.5f, ly - 2.0f, 5.0f, 5.0f}, UiColor::Alpha(gold, a), 1.0f, UiColor::Alpha(woodDark, a), 1);
    if (!m_bannerSub.empty()) p.Text(cx, y - 11.0f, m_bannerSub, 0.75f, UiColor::Alpha(Rgb(0xE8D5B0), a), 1, UiColor::Alpha(textShadow, a));
}

// ---------------------------------------------------------------------------------------------
// Save / load: explored map and the landmarks we know the names of.
// ---------------------------------------------------------------------------------------------
void HudSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    m_map.Save(w);
    w.I32(static_cast<int32_t>(m_landmarks.size()));
    for (const KnownLandmark& k : m_landmarks)
    {
        w.U32(k.id), w.Str(k.name), w.U8(static_cast<uint8_t>(k.type));
        w.I32(k.dim), w.I32(k.x), w.I32(k.y), w.I32(k.z);
    }
}

void HudSystem::Load(SaveReader& r, GameContext&)
{
    if (r.U32() != 1) return;
    m_map.Load(r);
    m_landmarks.clear();
    const int n = r.I32();
    for (int i = 0; i < n && r.Ok(); ++i)
    {
        KnownLandmark k;
        k.id = r.U32();
        k.name = r.Str();
        k.type = static_cast<StructureType>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(StructureType::Count) - 1));
        k.dim = r.I32(), k.x = r.I32(), k.y = r.I32(), k.z = r.I32();
        if (r.Ok()) m_landmarks.push_back(std::move(k));
    }
    m_miniRevision = 0xFFFFFFFFu;
}
