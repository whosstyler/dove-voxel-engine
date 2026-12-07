// Puzzles at "puzzle:<kind>:<n>" anchors. Solving one opens the room's sealed rune doors (DungeonSystem::UpdateDoors
// sinks them with dust, rumble and shake). Elements sit at the room corners (+-3, +-3) around the centre pedestals.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/dungeon/DungeonSystem.h"
#include "world/World.h"

using namespace dungeon;

namespace
{
constexpr float PLATE_LATCH = 9.0f;
constexpr float SHOW_STEP = 0.75f;
// corner order (a ring: LightsOut neighbours are i +- 1)
constexpr int CORNER_X[4] = {-3, 3, 3, -3};
constexpr int CORNER_Z[4] = {-3, -3, 3, 3};

int Cell(float v) { return FloorToInt(v); }
} // namespace

void DungeonSystem::BuildPuzzle(const Site& s, const Room& r, const std::string& kind, int n, Puzzle& p) const
{
    p.room = r.index;
    p.n = n;
    p.kindName = kind;
    const float fy = static_cast<float>(r.fy);
    p.center = Vec3(r.cx + 0.5f, fy, r.cz + 0.5f);
    p.bx0 = r.minX, p.bx1 = r.maxX, p.bz0 = r.minZ, p.bz1 = r.maxZ;
    uint32_t h = Hash32(s.info.id ^ (static_cast<uint32_t>(n) * 0x9E3779B1u) ^ (static_cast<uint32_t>(r.index) << 20));
    auto corners = [&]() {
        for (int i = 0; i < 4; ++i)
        {
            PuzzleElem e;
            e.pos = Vec3(r.cx + CORNER_X[i] + 0.5f, fy, r.cz + CORNER_Z[i] + 0.5f);
            p.elems.push_back(e);
        }
    };

    if (kind == "plates")
    {
        p.kind = PuzzleKind::Plates;
        p.style = Fx::Rock;
        corners();
    }
    else if (kind == "levers")
    {
        p.kind = PuzzleKind::Levers;
        p.style = Fx::Steel;
        p.target = 1 + static_cast<int>(h % 14u); // never all down / all up
        corners();
    }
    else if (kind == "braziers" || kind == "winds" || kind == "stars")
    {
        p.kind = PuzzleKind::LightsOut;
        p.style = kind == "winds" ? Fx::Gust : kind == "stars" ? Fx::Star : Fx::Fire;
        corners();
        int lit = 0;
        for (int i = 0; i < 4; ++i)
        {
            p.elems[static_cast<size_t>(i)].state = static_cast<int>((h >> (4 + i)) & 1u);
            lit += p.elems[static_cast<size_t>(i)].state;
        }
        if (lit == 4) p.elems[0].state = 0, p.elems[2].state = 0;
        for (PuzzleElem& e : p.elems) e.anim = static_cast<float>(e.state);
    }
    else if (kind == "mirrors")
    {
        p.kind = PuzzleKind::Mirrors;
        p.style = Fx::Star;
        const int mx[3] = {3, 3, -3}, mz[3] = {-3, 3, 0}, st[3] = {1, 0, 0};
        for (int i = 0; i < 3; ++i)
        {
            PuzzleElem e;
            e.pos = Vec3(r.cx + mx[i] + 0.5f, fy, r.cz + mz[i] + 0.5f);
            e.state = st[i];
            e.anim = static_cast<float>(st[i]);
            p.elems.push_back(e);
        }
        p.emitter = Vec3(static_cast<float>(r.minX) + 0.5f, fy + 1.0f, r.cz - 3 + 0.5f);
        p.receiver = Vec3(r.cx - 3 + 0.5f, fy, r.cz + 3 + 0.5f);
        TraceBeam(p);
    }
    else
    {
        // crystals / glyphs: touch them in the order they light up
        p.kind = PuzzleKind::Sequence;
        p.style = kind == "glyphs" ? Fx::Prism : Fx::Crystal;
        corners();
        for (int i = 3; i > 0; --i)
        {
            h = Hash32(h + 0x51u);
            const int j = static_cast<int>(h % static_cast<uint32_t>(i + 1));
            std::swap(p.order[i], p.order[j]);
        }
    }
}

void DungeonSystem::TraceBeam(Puzzle& p) const
{
    p.beam.clear();
    p.beamHits = false;
    int x = Cell(p.emitter.x), z = Cell(p.emitter.z), dx = 1, dz = 0;
    const float y = p.emitter.y;
    const int rx = Cell(p.receiver.x), rz = Cell(p.receiver.z);
    p.beam.push_back(Vec3(static_cast<float>(x) + 0.1f, y, z + 0.5f));
    for (int step = 0; step < 64; ++step)
    {
        x += dx, z += dz;
        if (x < p.bx0 || x > p.bx1 || z < p.bz0 || z > p.bz1)
        {
            p.beam.push_back(Vec3(x + 0.5f - dx * 0.5f, y, z + 0.5f - dz * 0.5f)); // the wall
            return;
        }
        if (x == rx && z == rz)
        {
            p.beam.push_back(Vec3(x + 0.5f, y, z + 0.5f));
            p.beamHits = true;
            return;
        }
        for (const PuzzleElem& e : p.elems)
            if (Cell(e.pos.x) == x && Cell(e.pos.z) == z)
            {
                p.beam.push_back(Vec3(x + 0.5f, y, z + 0.5f));
                const int ox = dx, oz = dz;
                if (e.state == 0) dx = oz, dz = ox;   // '/'
                else dx = -oz, dz = -ox;              // '\'
                break;
            }
    }
    p.beam.push_back(Vec3(x + 0.5f, y, z + 0.5f));
}

void DungeonSystem::UpdatePuzzle(GameContext& ctx, Site& s, int si, Puzzle& p, float dt)
{
    (void)si;
    for (PuzzleElem& e : p.elems)
    {
        e.glow = std::max(0.0f, e.glow - dt * 1.6f);
        e.anim += (static_cast<float>(e.state) - e.anim) * std::min(1.0f, dt * 8.0f);
        e.touchCd = std::max(0.0f, e.touchCd - dt);
    }
    if (p.solved)
    {
        p.solveT += dt;
        return;
    }
    const Vec3 pp = m_playerPos;
    const bool near = pp.x > static_cast<float>(p.bx0) - 0.5f && pp.x < static_cast<float>(p.bx1) + 1.5f && pp.z > static_cast<float>(p.bz0) - 0.5f &&
                      pp.z < static_cast<float>(p.bz1) + 1.5f && std::fabs(pp.y - p.center.y) < 4.0f;

    switch (p.kind)
    {
    case PuzzleKind::Plates:
    {
        int down = 0;
        for (PuzzleElem& e : p.elems)
        {
            const bool on = std::fabs(pp.x - e.pos.x) < 0.75f && std::fabs(pp.z - e.pos.z) < 0.75f && std::fabs(pp.y - e.pos.y) < 0.6f;
            if (on)
            {
                if (e.state == 0)
                {
                    e.state = 1;
                    e.glow = 1.0f;
                    PostSound("world.lever", e.pos, 0.8f, 1.25f);
                    Dust(ctx, e.pos + Vec3(0, 0.1f, 0), 6, 0xA89A88, 0.5f);
                }
                e.timer = PLATE_LATCH;
            }
            else if (e.state == 1)
            {
                const float before = e.timer;
                e.timer -= dt;
                if (before > 3.0f && e.timer <= 3.0f) PostSound("ui.coin", e.pos, 0.35f, 0.6f); // tick: about to pop
                if (e.timer <= 0.0f)
                {
                    e.state = 0;
                    PostSound("world.lever", e.pos, 0.7f, 0.75f);
                }
            }
            down += e.state;
        }
        if (down == 4) SolvePuzzle(ctx, s, p);
        break;
    }
    case PuzzleKind::Sequence:
    {
        if (!p.shown && near)
        {
            p.shown = true;
            p.showT = 0.0f;
        }
        if (p.failT > 0.0f)
        {
            p.failT -= dt;
            if (p.failT <= 0.0f) p.showT = 0.0f; // show the order again
        }
        if (p.showT >= 0.0f)
        {
            const int before = static_cast<int>(std::floor(p.showT / SHOW_STEP));
            if (p.showT == 0.0f) PostSound("ui.discover", p.center, 0.4f, 1.2f);
            p.showT += dt;
            const int step = static_cast<int>(std::floor(p.showT / SHOW_STEP));
            if (step < 4)
            {
                PuzzleElem& e = p.elems[static_cast<size_t>(p.order[step])];
                e.glow = 1.0f;
                if (step != before || p.showT - dt <= 0.0f) PostSound("ui.coin", e.pos, 0.6f, 0.8f + 0.15f * static_cast<float>(step));
            }
            else if (p.showT > 4.0f * SHOW_STEP + 0.4f)
                p.showT = -1.0f;
        }
        break;
    }
    default: break;
    }
}

void DungeonSystem::TouchElement(GameContext& ctx, Site& s, Puzzle& p, int i)
{
    if (i < 0 || i >= static_cast<int>(p.elems.size())) return;
    PuzzleElem& e = p.elems[static_cast<size_t>(i)];
    if (e.touchCd > 0.0f) return;
    e.touchCd = 0.25f;
    e.glow = 1.0f;
    if (p.solved)
    {
        PostSound("ui.coin", e.pos, 0.3f, 1.4f);
        return;
    }
    switch (p.kind)
    {
    case PuzzleKind::Levers:
    {
        e.state ^= 1;
        PostSound("world.lever", e.pos, 0.9f, e.state ? 1.1f : 0.9f);
        int bits = 0;
        for (size_t k = 0; k < p.elems.size(); ++k) bits |= p.elems[k].state << k;
        if (bits == p.target) SolvePuzzle(ctx, s, p);
        break;
    }
    case PuzzleKind::LightsOut:
    {
        const int n = static_cast<int>(p.elems.size());
        for (int d = -1; d <= 1; ++d)
        {
            PuzzleElem& t = p.elems[static_cast<size_t>((i + d + n) % n)];
            t.state ^= 1;
            t.glow = 1.0f;
            if (t.state && ctx.particles)
            {
                float c[4];
                ParticleColor(FxColor(p.style), 1.6f, 1.0f, c);
                ctx.particles->SpawnBurst(p.style == Fx::Fire ? ParticleType::Ember : ParticleType::Sparkle, t.pos + Vec3(0, 1.2f, 0), 8, c, 1.5f,
                                          0.08f, 0.8f, 1.5f, 0.2f);
            }
        }
        PostSound(p.style == Fx::Fire ? "mob.attack" : "ui.coin", e.pos, 0.6f, p.style == Fx::Fire ? 1.5f : 1.1f);
        int lit = 0;
        for (const PuzzleElem& t : p.elems) lit += t.state;
        if (lit == n) SolvePuzzle(ctx, s, p);
        break;
    }
    case PuzzleKind::Sequence:
    {
        if (p.showT >= 0.0f || p.failT > 0.0f) return; // still showing
        if (p.order[p.progress] == i)
        {
            ++p.progress;
            PostSound("ui.coin", e.pos, 0.8f, 0.8f + 0.15f * static_cast<float>(p.progress));
            if (p.progress >= 4) SolvePuzzle(ctx, s, p);
        }
        else
        {
            p.progress = 0;
            p.failT = 1.3f;
            PostSound("ui.error", e.pos, 0.7f);
            ctx.Toast("The runes flicker out... watch the order again.", 0xFFB0B0FFu);
            if (ctx.particles)
            {
                float c[4];
                ParticleColor(0xFF5A5A, 1.4f, 1.0f, c);
                ctx.particles->SpawnBurst(ParticleType::Smoke, e.pos + Vec3(0, 1.0f, 0), 8, c, 1.0f, 0.2f, 0.8f, 0.8f, 0.3f);
            }
        }
        break;
    }
    case PuzzleKind::Mirrors:
    {
        e.state ^= 1;
        PostSound("world.lever", e.pos, 0.7f, 1.4f);
        TraceBeam(p);
        if (p.beamHits) SolvePuzzle(ctx, s, p);
        break;
    }
    case PuzzleKind::Plates: break;
    }
}

void DungeonSystem::SolvePuzzle(GameContext& ctx, Site& s, Puzzle& p)
{
    if (p.solved) return;
    p.solved = true;
    p.solveT = 0.0f;
    p.showT = -1.0f;
    m_flags.insert(Flag(s, 'p', p.n));
    const int coins = 15 * (ThemeFor(ctx.dimension).tier + 1);
    if (ctx.stats) ctx.stats->coins += coins;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "Puzzle solved! A sealed door rumbles open...  (+%d coins)", coins);
    ctx.Toast(buf, 0xFF8CE8FFu);
    PostSound("ui.discover", p.center, 1.0f);
    PostSound("ui.coin", p.center, 0.7f, 1.2f);
    if (ctx.particles)
    {
        float c[4];
        ParticleColor(ThemeFor(ctx.dimension).glow, 1.8f, 1.0f, c);
        ctx.particles->SpawnBurst(ParticleType::Sparkle, p.center + Vec3(0, 1.5f, 0), 40, c, 3.0f, 0.1f, 1.6f, 2.0f, 0.8f);
        for (const PuzzleElem& e : p.elems) ctx.particles->SpawnBurst(ParticleType::Glow, e.pos + Vec3(0, 1.0f, 0), 10, c, 1.5f, 0.12f, 1.2f, 1.5f, 0.3f);
    }
    ctx.Post(GameEventType::Custom, std::string("dungeon:puzzle_solved:") + p.kindName);
}

// =============================================================================================
// Drawing
// =============================================================================================
void DungeonSystem::DrawPuzzle(const GameContext& ctx, const Puzzle& p, RenderList& out) const
{
    const LayerTheme& th = ThemeFor(ctx.dimension);
    switch (p.kind)
    {
    case PuzzleKind::Plates:
        for (const PuzzleElem& e : p.elems)
        {
            const Mat34 m = Mat34::Translate(e.pos);
            const float press = e.anim;
            PushBox(out.boxes, m, Vec3(0, 0.04f, 0), Vec3(1.3f, 0.08f, 1.3f), Col(0x5A544C));
            PushBox(out.boxes, m, Vec3(0, 0.1f - 0.05f * press, 0), Vec3(1.0f, 0.1f, 1.0f), Col(0x8A8174));
            // the rune glows while pressed and blinks when it is about to pop back up
            float g = 0.15f + 0.75f * press;
            if (e.state == 1 && e.timer < 3.0f) g *= 0.55f + 0.45f * std::sin(m_time * (10.0f + 6.0f * (3.0f - e.timer)));
            if (p.solved) g = 0.8f;
            PushGlow(out.boxes, m, Vec3(0, 0.16f - 0.05f * press, 0), Vec3(0.5f, 0.02f, 0.12f), th.glow, g);
            PushGlow(out.boxes, m, Vec3(0, 0.16f - 0.05f * press, 0), Vec3(0.12f, 0.02f, 0.5f), th.glow, g);
            if (press > 0.5f) PushLight(out, e.pos + Vec3(0, 0.6f, 0), 3.5f, LightRgb(th.glow, 1.0f * press));
        }
        break;
    case PuzzleKind::LightsOut:
    {
        // faint links between the neighbours that toggle together
        for (int i = 0; i < 4; ++i)
        {
            const Vec3 a = p.elems[static_cast<size_t>(i)].pos, b = p.elems[static_cast<size_t>((i + 1) % 4)].pos;
            const Vec3 mid = (a + b) * 0.5f;
            const Vec3 d = b - a;
            const Mat34 m = Mat34::Translate(mid) * Mat34::RotateY(std::atan2(d.x, d.z));
            PushGlow(out.boxes, m, Vec3(0, 0.02f, 0), Vec3(0.08f, 0.02f, Length(d) - 1.0f), FxColor(p.style), 0.3f, 0.5f);
        }
        break;
    }
    case PuzzleKind::Mirrors:
    {
        const uint32_t beam = 0xFFE7A0;
        // emitter: a crystal set into the wall
        const Mat34 em = Mat34::Translate(p.emitter) * Mat34::RotateZ(m_time * 0.5f);
        PushBox(out.boxes, Mat34::Translate(p.emitter), Vec3(-0.35f, 0, 0), Vec3(0.2f, 0.8f, 0.8f), Col(0x6E665C));
        PushGlow(out.boxes, em, Vec3(-0.1f, 0, 0), Vec3(0.3f, 0.36f, 0.36f), beam, 1.0f);
        PushLight(out, p.emitter + Vec3(0.5f, 0, 0), 4.0f, LightRgb(beam, 1.2f));
        // receiver: a pedestal with an orb that wakes up when the light reaches it
        const Mat34 rm = Mat34::Translate(p.receiver);
        PushBox(out.boxes, rm, Vec3(0, 0.4f, 0), Vec3(0.6f, 0.8f, 0.6f), Col(0x6E665C));
        PushBox(out.boxes, rm, Vec3(0, 0.82f, 0), Vec3(0.75f, 0.06f, 0.75f), Col(0xC9A774));
        const float hit = p.beamHits ? 1.0f : 0.2f + 0.1f * std::sin(m_time * 2.0f);
        PushGlow(out.boxes, rm * Mat34::RotateY(m_time), Vec3(0, 1.05f, 0), Vec3(0.34f, 0.34f, 0.34f), p.beamHits ? th.glow : 0x8A8AA0, hit);
        if (p.beamHits) PushLight(out, p.receiver + Vec3(0, 1.2f, 0), 6.0f, LightRgb(th.glow, 2.0f));
        // the beam
        const float pulse = 0.85f + 0.15f * std::sin(m_time * 12.0f);
        for (size_t k = 1; k < p.beam.size(); ++k)
        {
            const Vec3 a = p.beam[k - 1], b = p.beam[k];
            const Vec3 d = b - a;
            const float len = Length(d);
            if (len < 0.01f) continue;
            const Mat34 m = Mat34::Translate((a + b) * 0.5f) * Mat34::RotateY(std::atan2(d.x, d.z));
            PushGlow(out.boxes, m, Vec3(), Vec3(0.08f, 0.08f, len + 0.08f), 0xFFFFF0, 1.0f).pixelDensity = 0.0f;
            PushGlow(out.boxes, m, Vec3(), Vec3(0.26f * pulse, 0.26f * pulse, len + 0.1f), beam, 0.7f, 0.35f).pixelDensity = 0.0f;
        }
        break;
    }
    default: break;
    }

    // solved: a fanfare of rising rings, then a calm sigil on the floor
    if (p.solved)
    {
        const Mat34 c = Mat34::Translate(p.center);
        if (p.solveT < 2.5f)
            for (int r = 0; r < 3; ++r)
            {
                const float t = p.solveT - 0.25f * static_cast<float>(r);
                if (t < 0.0f) continue;
                const float k = Saturate(t / 2.0f);
                PushGlow(out.boxes, c * Mat34::RotateY(t * 2.0f), Vec3(0, 0.3f + 3.0f * k, 0), Vec3(1.0f + 3.0f * k, 0.06f, 1.0f + 3.0f * k), th.glow,
                         0.9f * (1.0f - k), 0.6f * (1.0f - k))
                    .pixelDensity = 0.0f;
            }
        PushGlow(out.boxes, c * Mat34::RotateY(PI * 0.25f + m_time * 0.2f), Vec3(0, 0.02f, 0), Vec3(1.2f, 0.02f, 1.2f), th.glow, 0.35f, 0.45f);
    }
}

void DungeonSystem::DrawElement(const GameContext& ctx, const Puzzle& p, int i, bool hl, RenderList& out) const
{
    if (i < 0 || i >= static_cast<int>(p.elems.size())) return;
    const LayerTheme& th = ThemeFor(ctx.dimension);
    const PuzzleElem& e = p.elems[static_cast<size_t>(i)];
    const uint8_t fl = hl ? BOX_OUTLINE : BOX_NONE;
    const Vec3 toC = p.center - e.pos;
    const float face = std::atan2(toC.x, toC.z);
    const Mat34 base = Mat34::Translate(e.pos);
    const Mat34 m = base * Mat34::RotateY(face);
    const uint32_t col = FxColor(p.style);

    switch (p.kind)
    {
    case PuzzleKind::Levers:
    {
        PushBox(out.boxes, m, Vec3(0, 0.18f, 0), Vec3(0.6f, 0.36f, 0.45f), Col(0x6E665C), fl);
        PushBox(out.boxes, m, Vec3(0, 0.37f, 0), Vec3(0.12f, 0.03f, 0.36f), Col(0x1A1816), fl);
        const Mat34 hm = m * Mat34::Translate(Vec3(0, 0.36f, 0)) * Mat34::RotateX(Lerp(-0.7f, 0.7f, e.anim));
        PushBox(out.boxes, hm, Vec3(0, 0.32f, 0), Vec3(0.08f, 0.64f, 0.08f), Col(0x7A5232), fl);
        PushBox(out.boxes, hm, Vec3(0, 0.68f, 0), Vec3(0.18f, 0.18f, 0.18f), Col(0xD84A3A), fl);
        // a floating rune arrow shows which way this lever wants to go (green once it is right)
        const int want = (p.target >> i) & 1;
        const bool ok = e.state == want || p.solved;
        const uint32_t ac = ok ? 0x8CFF9A : 0xFFD36B;
        const float s = want ? 1.0f : -1.0f;
        const Mat34 am = m * Mat34::Translate(Vec3(0, 1.55f + 0.06f * std::sin(m_time * 2.0f + static_cast<float>(i)), 0));
        PushGlow(out.boxes, am, Vec3(0, 0, -0.05f * s), Vec3(0.07f, 0.07f, 0.34f), ac, 0.8f);
        PushGlow(out.boxes, am, Vec3(0, 0, 0.14f * s), Vec3(0.32f, 0.07f, 0.07f), ac, 0.8f);
        PushGlow(out.boxes, am, Vec3(0, 0, 0.22f * s), Vec3(0.16f, 0.07f, 0.07f), ac, 0.8f);
        break;
    }
    case PuzzleKind::LightsOut:
    {
        const float lit = e.anim;
        if (p.style == Fx::Fire)
        {
            PushBox(out.boxes, base, Vec3(0, 0.35f, 0), Vec3(0.22f, 0.7f, 0.22f), Col(th.metal), fl);
            PushBox(out.boxes, base, Vec3(0, 0.04f, 0), Vec3(0.5f, 0.08f, 0.5f), Col(th.metal), fl);
            PushBox(out.boxes, base, Vec3(0, 0.8f, 0), Vec3(0.7f, 0.22f, 0.7f), Col(0x4A3E38), fl);
            PushBox(out.boxes, base, Vec3(0, 0.93f, 0), Vec3(0.8f, 0.06f, 0.8f), Col(th.metal), fl);
            PushGlow(out.boxes, base, Vec3(0, 0.93f, 0), Vec3(0.5f, 0.04f, 0.5f), 0xFF5A1A, 0.2f + 0.6f * lit);
            if (lit > 0.05f)
            {
                const float f = std::sin(m_time * 15.0f + e.pos.x);
                PushGlow(out.boxes, base * Mat34::RotateY(m_time * 2.0f), Vec3(0, 1.2f, 0), Vec3(0.5f * lit, 0.55f * lit, 0.5f * lit), 0xFF7A2A, 0.9f, 0.75f);
                PushGlow(out.boxes, base, Vec3(0.04f * f, 1.32f, 0), Vec3(0.26f * lit, 0.45f * lit, 0.26f * lit), 0xFFE08A, 1.0f, 0.9f);
                PushLight(out, e.pos + Vec3(0, 1.5f, 0), 6.0f, LightRgb(0xFF8A3A, 1.8f * lit), 0.35f);
            }
        }
        else if (p.style == Fx::Gust)
        {
            PushBox(out.boxes, base, Vec3(0, 0.6f, 0), Vec3(0.14f, 1.2f, 0.14f), Col(0x8A7A62), fl);
            const Mat34 hub = m * Mat34::Translate(Vec3(0, 1.3f, 0.12f)) * Mat34::RotateZ(m_time * (0.4f + 7.0f * lit));
            PushBox(out.boxes, hub, Vec3(), Vec3(0.14f, 0.14f, 0.14f), Col(0xC9A774), fl);
            for (int k = 0; k < 4; ++k)
            {
                const Mat34 bm = hub * Mat34::RotateZ(static_cast<float>(k) * PI * 0.5f);
                if (lit > 0.5f) PushGlow(out.boxes, bm, Vec3(0.3f, 0, 0), Vec3(0.5f, 0.16f, 0.04f), col, 0.5f * lit, 0.9f);
                else PushBox(out.boxes, bm, Vec3(0.3f, 0, 0), Vec3(0.5f, 0.16f, 0.04f), Col(0xD8CCB8), fl);
            }
            if (lit > 0.05f) PushLight(out, e.pos + Vec3(0, 1.4f, 0), 4.0f, LightRgb(col, 1.2f * lit));
        }
        else
        {
            PushBox(out.boxes, base, Vec3(0, 0.5f, 0), Vec3(0.14f, 1.0f, 0.14f), Col(0x5A5470), fl);
            PushBox(out.boxes, base, Vec3(0, 1.0f, 0), Vec3(0.5f, 0.06f, 0.5f), Col(0x8A80A8), fl);
            const Mat34 sm = base * Mat34::Translate(Vec3(0, 1.4f + 0.05f * std::sin(m_time * 2.0f + static_cast<float>(i)), 0)) * Mat34::RotateY(m_time) *
                             Mat34::RotateZ(PI * 0.25f);
            const uint32_t sc = lit > 0.5f ? col : 0x5A5470;
            PushGlow(out.boxes, sm, Vec3(), Vec3(0.5f, 0.14f, 0.14f), sc, 0.1f + 0.9f * lit);
            PushGlow(out.boxes, sm, Vec3(), Vec3(0.14f, 0.5f, 0.14f), sc, 0.1f + 0.9f * lit);
            if (lit > 0.05f) PushLight(out, e.pos + Vec3(0, 1.4f, 0), 5.0f, LightRgb(col, 1.5f * lit));
        }
        break;
    }
    case PuzzleKind::Sequence:
    {
        int rank = 0;
        for (int k = 0; k < 4; ++k)
            if (p.order[k] == i) rank = k;
        float g = 0.12f + 0.88f * e.glow;
        if (rank < p.progress) g = std::max(g, 0.5f);
        if (p.solved) g = 0.6f + 0.2f * std::sin(m_time * 2.0f + static_cast<float>(i));
        const uint32_t c = p.failT > 0.0f ? 0xFF5A5A : col;
        PushBox(out.boxes, base, Vec3(0, 0.1f, 0), Vec3(0.9f, 0.2f, 0.9f), Col(0x5A544C), fl);
        if (p.style == Fx::Crystal)
        {
            PushGlow(out.boxes, base * Mat34::RotateY(0.4f + static_cast<float>(i)), Vec3(0, 0.95f, 0), Vec3(0.42f, 1.5f, 0.42f), c, g);
            PushGlow(out.boxes, base * Mat34::Translate(Vec3(0.25f, 0.2f, 0.1f)) * Mat34::RotateZ(-0.45f), Vec3(0, 0.4f, 0), Vec3(0.24f, 0.8f, 0.24f), c, g * 0.8f);
            PushGlow(out.boxes, base * Mat34::Translate(Vec3(-0.22f, 0.2f, -0.12f)) * Mat34::RotateX(0.4f), Vec3(0, 0.35f, 0), Vec3(0.2f, 0.7f, 0.2f), c, g * 0.8f);
        }
        else
        {
            // a standing stone with its own glyph on the side facing the room
            PushBox(out.boxes, m, Vec3(0, 0.95f, 0), Vec3(0.75f, 1.5f, 0.35f), Col(0x6E6A78), fl);
            PushBox(out.boxes, m, Vec3(0, 1.75f, 0), Vec3(0.6f, 0.12f, 0.3f), Col(0x7E7A88), fl);
            const float gx[4] = {-0.15f, 0.15f, 0.0f, 0.0f}, gy[4] = {0.0f, 0.0f, 0.25f, -0.25f};
            PushGlow(out.boxes, m, Vec3(0, 1.05f, 0.18f), Vec3(0.08f, 0.6f, 0.03f), c, g);
            for (int k = 0; k < 2; ++k)
            {
                const int q = (i + k * 2) % 4;
                PushGlow(out.boxes, m, Vec3(gx[q], 1.05f + gy[q], 0.18f), Vec3(0.26f, 0.08f, 0.03f), c, g);
            }
        }
        if (g > 0.3f) PushLight(out, e.pos + Vec3(0, 1.2f, 0), 5.0f, LightRgb(c, 1.8f * g));
        break;
    }
    case PuzzleKind::Mirrors:
    {
        PushBox(out.boxes, base, Vec3(0, 0.1f, 0), Vec3(0.6f, 0.2f, 0.6f), Col(0x6E665C), fl);
        PushBox(out.boxes, base, Vec3(0, 0.5f, 0), Vec3(0.12f, 0.7f, 0.12f), Col(0xC9A774), fl);
        const Mat34 mm = Mat34::Translate(e.pos + Vec3(0, 1.0f, 0)) * Mat34::RotateY(Lerp(-PI * 0.25f, PI * 0.25f, e.anim));
        PushBox(out.boxes, mm, Vec3(), Vec3(1.1f, 0.9f, 0.1f), Col(0xC9A774), fl);
        PushGlow(out.boxes, mm, Vec3(), Vec3(0.95f, 0.75f, 0.13f), 0xCFE8FF, 0.3f + 0.4f * e.glow, 0.95f);
        break;
    }
    case PuzzleKind::Plates: break;
    }
}
