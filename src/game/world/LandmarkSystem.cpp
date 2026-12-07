#include "game/world/LandmarkSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/GameState.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "render/RenderBox.h"
#include "ui/Screen.h"
#include "world/Block.h"
#include "world/World.h"

REGISTER_GAME_SYSTEM(LandmarkSystem, SYS_ORDER_VILLAGE + 10);

namespace
{
// sRGB 0xRRGGBB -> linear colour scaled by intensity.
void LinearColor(int rgb, float intensity, float out[3])
{
    for (int i = 0; i < 3; ++i)
    {
        const float c = static_cast<float>((rgb >> (16 - 8 * i)) & 0xFF) / 255.0f;
        out[i] = std::pow(c, 2.2f) * intensity;
    }
}

bool StartsWith(const std::string& s, const char* prefix) { return s.compare(0, std::strlen(prefix), prefix) == 0; }

// ---- Lore: the Aurai, who sank their cities into the layers when their star, the Hearthstar, began to fade ----
struct LoreEntry
{
    StructureType type;
    const char* text[2];
};
const LoreEntry LORE[] = {
    {StructureType::Temple,
     {"Carved above the altar: \"When the Hearthstar dimmed, the Aurai did not weep. They folded their cities like "
      "letters and posted them into the deep earth, where the old warmth still sleeps.\"",
      "The murals show a sun with a crack across its face, and long lines of people carrying lanterns down stairways "
      "into the ground. The last panel is blank, as if the carver meant to come back and finish it."}},
    {StructureType::GiantTree,
     {"Roots older than any map. A tablet tucked between them reads: \"We planted the Elders to hold up the sky while "
      "we went below. Water them, if you find them. They remember the light.\"",
      "Scratched into the bark beneath the moss: tally marks for a great many winters, and a little drawing of a star "
      "with a smiling face. Someone waited here for a very long time."}},
    {StructureType::CrystalSpire,
     {"The crystal hums when you touch it, warm as a teacup. Faint letters swim inside: \"Stored light, for the long "
      "night. Take a little if you need it. Leave a little for the next one.\"",
      "The Aurai grew these spires to drink starlight and carry it down to their sunken cities. Deep below, they say, "
      "crystal veins still glow along the old roads."}},
    {StructureType::RuinedTower,
     {"A watchkeeper's log, mostly crumbled: \"...the star flickered again tonight. The Council says the lower halls "
      "are ready. I will keep the lamp lit until the last family has gone down.\"",
      "Star charts cover the walls, each a little dimmer than the last. Beneath the final chart, in a hurried hand: "
      "\"Follow the warmth downward. Follow it all the way to the dream.\""}},
    {StructureType::Shrine,
     {"Fresh-looking offerings, though no one has lived here for ages. The plaque reads: \"For safe travels between "
      "the layers. Ring once for the sky, twice for the deep.\"",
      "\"Rest here, traveller. The Aurai left a kettle in every shrine, so that no one who walks the long road down "
      "need walk it cold.\""}},
    {StructureType::Statue,
     {"The statue holds a lantern up to a sky that isn't quite there anymore. The plinth says only: \"The "
      "Lamplighter. Last to leave the surface, first to return.\"",
      "A stone figure kneels, planting something small. The inscription reads: \"When the star returns, so shall we. "
      "Until then, tend the garden.\""}},
    {StructureType::Lighthouse,
     {"The keeper's plaque reads: \"This light was never meant for ships. It was lit so the Aurai beneath the sea "
      "could look up through the water and know the surface still had a friend.\"",
      "Salt-stained notes pinned by the stairs: \"Lit the lamp. Saw the answering glow far out under the waves "
      "again tonight. They are still down there. They are still waiting.\""}},
    {StructureType::Rift,
     {"Runes ring the hollow, glowing a soft violet: \"Here the Aurai went down. The layers below hold crystal, roots, "
      "fire and dream. Bring a lantern. Bring a friend.\"",
      "The stones whisper when the wind slips over the hole. Lean close and it almost sounds like singing, very far "
      "beneath your feet."}},
};

// Word-wraps `text` into lines of at most `maxChars` characters.
void WrapText(const std::string& text, size_t maxChars, std::vector<std::string>& lines)
{
    std::string line, word;
    auto flushWord = [&] {
        if (word.empty()) return;
        if (!line.empty() && line.size() + 1 + word.size() > maxChars)
        {
            lines.push_back(line);
            line.clear();
        }
        if (!line.empty()) line += ' ';
        line += word;
        word.clear();
    };
    for (char ch : text)
    {
        if (ch == ' ')
            flushWord();
        else
            word += ch;
    }
    flushWord();
    if (!line.empty()) lines.push_back(line);
}

// A parchment panel with the monument's name and its lore; the text writes itself in like a slow reader.
class LoreScreen final : public Screen
{
public:
    LoreScreen(std::string title, const char* text) : m_title(std::move(title)), m_text(text) {}
    const char* Name() const override { return "lore"; }
    void OnOpen(GameContext& ctx) override
    {
        (void)ctx;
        PostUiSound("ui.open", 0.5f);
    }
    bool Update(GameContext& ctx, const InputState& input, float dt) override
    {
        (void)ctx;
        m_time += dt;
        const bool click = input.mousePressed[0] || input.mousePressed[1] || input.keyPressed['E'] || input.keyPressed[' '] ||
                           input.keyPressed[0x0D];
        if (!click || m_time < 0.2f) return true;
        if (m_time * CHARS_PER_SECOND < static_cast<float>(m_text.size()))
        {
            m_time = static_cast<float>(m_text.size()) / CHARS_PER_SECOND; // first click: show everything
            return true;
        }
        PostUiSound("ui.close", 0.5f);
        return false;
    }
    void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height) override
    {
        (void)ctx;
        const float scale = width >= 1400 ? 2.0f : 1.5f;
        const float glyph = 8.0f * scale, lineH = glyph + 8.0f * scale * 0.6f;
        const float panelW = std::min(static_cast<float>(width) - 40.0f, 56.0f * glyph + 2.0f * 28.0f);
        const float pad = 28.0f;
        if (m_lines.empty() || m_wrapW != panelW)
        {
            m_lines.clear();
            m_wrapW = panelW;
            WrapText(m_text, static_cast<size_t>((panelW - 2.0f * pad) / glyph), m_lines);
        }
        const float titleScale = scale * 1.25f;
        const float panelH = pad * 2.0f + 8.0f * titleScale + 18.0f + static_cast<float>(m_lines.size()) * lineH + 28.0f;
        const float x = (static_cast<float>(width) - panelW) * 0.5f, y = (static_cast<float>(height) - panelH) * 0.5f;

        ui.Rect(0, 0, static_cast<float>(width), static_cast<float>(height), 0x66100C08u);
        ui.Rect(x + 6, y + 8, panelW, panelH, 0x50000000u, 14.0f); // soft drop shadow
        ui.Rect(x, y, panelW, panelH, 0xF2C8E6F1u, 14.0f, 0xFF4A6A8Cu, 3.0f, 0xF2A8CCDCu); // parchment (ABGR)
        ui.Rect(x + 10, y + 10, panelW - 20, panelH - 20, 0x00000000u, 10.0f, 0x664A6A8Cu, 1.5f);

        ui.Text(x + panelW * 0.5f, y + pad, m_title.c_str(), titleScale, 0xFF2A3E5Cu, 1, 0x30FFFFFFu);
        const float divY = y + pad + 8.0f * titleScale + 8.0f;
        ui.Rect(x + panelW * 0.25f, divY, panelW * 0.5f, 2.0f, 0x804A6A8Cu);

        // Reveal the text letter by letter.
        size_t budget = static_cast<size_t>(m_time * CHARS_PER_SECOND);
        float ty = divY + 12.0f;
        for (const std::string& line : m_lines)
        {
            if (budget == 0) break;
            const size_t n = std::min(budget, line.size());
            m_scratch.assign(line, 0, n);
            ui.Text(x + pad, ty, m_scratch.c_str(), scale, 0xFF243447u, 0, 0x20FFFFFFu);
            budget -= n;
            ty += lineH;
        }
        const bool done = m_time * CHARS_PER_SECOND >= static_cast<float>(m_text.size());
        if (done)
        {
            const float blink = 0.6f + 0.4f * std::sin(m_time * 4.0f);
            const uint32_t a = static_cast<uint32_t>(blink * 200.0f) << 24;
            ui.Text(x + panelW - pad, y + panelH - pad - 4.0f, "click to close", scale * 0.75f, a | 0x004A6A8Cu, 2, 0);
        }
    }

private:
    static constexpr float CHARS_PER_SECOND = 55.0f;
    std::string m_title;
    std::string m_text;
    std::vector<std::string> m_lines;
    std::string m_scratch;
    float m_wrapW = 0.0f;
    float m_time = 0.0f;
};
} // namespace

const char* LandmarkSystem::LoreText(int loreParam)
{
    const StructureType type = static_cast<StructureType>(loreParam / 10);
    const int variant = (loreParam % 10) & 1;
    for (const LoreEntry& e : LORE)
        if (e.type == type) return e.text[variant];
    return "The carving is worn smooth. Only a small star, with a crack across it, can still be made out.";
}

void LandmarkSystem::OnDimensionChanged(GameContext& ctx)
{
    m_nearby.clear();
    m_lights.clear();
    m_lightOrder.clear();
    m_dimension = ctx.dimension;
    m_scanTimer = 0.0f; // rescan on the next update
}

void LandmarkSystem::Scan(GameContext& ctx)
{
    const Vec3 p = ctx.player->Position();
    const int px = static_cast<int>(std::floor(p.x)), pz = static_cast<int>(std::floor(p.z));
    m_nearby.clear();
    ctx.world->FindStructures(px - SCAN_RADIUS, pz - SCAN_RADIUS, px + SCAN_RADIUS, pz + SCAN_RADIUS, m_nearby);

    m_lights.clear();
    for (const StructureInfo& s : m_nearby)
        for (const StructureAnchor& a : s.anchors)
        {
            const bool lamp = StartsWith(a.name, "lamp:");
            if (!lamp && !StartsWith(a.name, "light:")) continue;
            LightSource l{};
            l.x = a.x, l.y = a.y, l.z = a.z;
            l.lamp = lamp;
            const int r = (a.param >> 16) & 0xFF, g = (a.param >> 8) & 0xFF, b = a.param & 0xFF;
            const bool warm = r > 200 && r > b + 60; // flames flicker; crystals and runes glow steadily
            LinearColor(a.param, lamp ? 2.4f : 2.0f, l.color);
            l.radius = lamp ? 9.0f : 10.0f;
            l.flicker = warm ? 0.35f : 0.05f;
            (void)g;
            m_lights.push_back(l);
        }
    m_lightOrder.reserve(m_lights.size());

    // Discovery: inside the structure's footprint (plus a small margin).
    for (const StructureInfo& s : m_nearby)
    {
        if (s.type == StructureType::PlayerHome || m_discovered.count(s.id)) continue;
        constexpr int MARGIN = 8;
        if (px < s.minX - MARGIN || px > s.maxX + MARGIN || pz < s.minZ - MARGIN || pz > s.maxZ + MARGIN) continue;
        if (p.y < static_cast<float>(s.minY - 24) || p.y > static_cast<float>(s.maxY + 32)) continue;
        m_discovered.insert(s.id);
        ctx.Post(GameEventType::LandmarkDiscovered, s.name, static_cast<int64_t>(s.id));
        ctx.Toast("Discovered: " + s.name, 0xFF8FE6FFu);
        LogInfo("Landmark: discovered '%s'", s.name.c_str());
        PostUiSound("ui.discover");
    }
}

void LandmarkSystem::Update(GameContext& ctx, float dt)
{
    if (!ctx.world || !ctx.player) return;
    if (ctx.dimension != m_dimension)
    {
        m_nearby.clear();
        m_lights.clear();
        m_dimension = ctx.dimension;
        m_scanTimer = 0.0f;
    }
    m_scanTimer -= dt;
    if (m_scanTimer > 0.0f) return;
    m_scanTimer = SCAN_INTERVAL;
    Scan(ctx);
}

bool LandmarkSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.button != 1 || !use.pressed || !use.hasBlock || !ctx.world || !ctx.ui) return false;
    const int bx = use.block[0], by = use.block[1], bz = use.block[2];
    if (ctx.world->GetBlock(bx, by, bz) != BlockId::LoreTablet) return false;

    // The structure the tablet belongs to (normally among the nearby ones; else ask the generator).
    const StructureInfo* owner = nullptr;
    std::vector<StructureInfo> found;
    auto search = [&](const std::vector<StructureInfo>& list) {
        for (const StructureInfo& s : list)
            if (bx >= s.minX && bx <= s.maxX && bz >= s.minZ && bz <= s.maxZ && s.FindAnchor("lore")) return &s;
        return static_cast<const StructureInfo*>(nullptr);
    };
    owner = search(m_nearby);
    if (!owner)
    {
        ctx.world->FindStructures(bx, bz, bx, bz, found);
        owner = search(found);
    }
    std::string title = "Ancient Tablet";
    int loreParam = -1;
    if (owner)
    {
        title = owner->name;
        // The tablet the player is looking at (structures have one; take the closest "lore" anchor to be safe).
        int best = INT32_MAX;
        for (const StructureAnchor& a : owner->anchors)
        {
            if (a.name != "lore") continue;
            const int d = std::abs(a.x - bx) + std::abs(a.y - by) + std::abs(a.z - bz);
            if (d < best)
            {
                best = d;
                loreParam = a.param;
            }
        }
    }
    ctx.ui->Open(std::make_unique<LoreScreen>(title, LoreText(loreParam)), ctx);
    return true;
}

void LandmarkSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (m_lights.empty() || !ctx.world || !ctx.player || !ctx.calendar) return;
    const Vec3 p = ctx.player->Position();
    const bool night = ctx.calendar->IsNight();
    m_lightOrder.clear();
    for (LightSource& l : m_lights)
    {
        if (l.lamp && !night) continue;
        const float dx = static_cast<float>(l.x) + 0.5f - p.x, dy = static_cast<float>(l.y) + 0.5f - p.y,
                    dz = static_cast<float>(l.z) + 0.5f - p.z;
        l.dist2 = dx * dx + dy * dy + dz * dz;
        if (l.dist2 < LIGHT_RANGE * LIGHT_RANGE) m_lightOrder.push_back(&l);
    }
    const size_t n = std::min(m_lightOrder.size(), static_cast<size_t>(MAX_LIGHTS));
    std::partial_sort(m_lightOrder.begin(), m_lightOrder.begin() + static_cast<std::ptrdiff_t>(n), m_lightOrder.end(),
                      [](const LightSource* a, const LightSource* b) { return a->dist2 < b->dist2; });
    for (size_t i = 0; i < n; ++i)
    {
        const LightSource& l = *m_lightOrder[i];
        if (ctx.world->GetBlock(l.x, l.y, l.z) == BlockId::Air) continue; // the lamp was taken down
        PointLight pl;
        pl.pos[0] = static_cast<float>(l.x) + 0.5f;
        pl.pos[1] = static_cast<float>(l.y) + 0.5f;
        pl.pos[2] = static_cast<float>(l.z) + 0.5f;
        pl.radius = l.radius;
        for (int k = 0; k < 3; ++k) pl.color[k] = l.color[k];
        pl.flicker = l.flicker;
        out.lights.push_back(pl);
    }
}

void LandmarkSystem::Save(SaveWriter& w) const
{
    w.U32(static_cast<uint32_t>(m_discovered.size()));
    for (uint32_t id : m_discovered) w.U32(id);
}

void LandmarkSystem::Load(SaveReader& r, GameContext& ctx)
{
    (void)ctx;
    m_discovered.clear();
    const uint32_t n = r.U32();
    for (uint32_t i = 0; i < n && r.Ok(); ++i) m_discovered.insert(r.U32());
    m_scanTimer = 0.0f;
}
