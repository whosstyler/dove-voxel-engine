// Fishing: cast with the rod (hold to charge, release to throw), a bobber that floats and nibbles, a bite, a cozy
// reel minigame, the catch reveal card and a living water: ripples and the dark shadows of fish circling nearby.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>

#include "audio/SoundCue.h"
#include "game/Game.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Rig.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "game/catching/CatchCommon.h"
#include "game/catching/CatchTables.h"
#include "game/catching/CatchWorld.h"
#include "game/cozy/ToolsSystem.h"
#include "ui/Screen.h"
#include "ui/Widgets.h"
#include "world/World.h"

using namespace Catch;

namespace
{
constexpr float BITE_WINDOW = 1.25f;

uint32_t LineColor() { return RGBA8(236, 240, 244); }

// ---------------------------------------------------------------------------------------------
// Reel minigame
// ---------------------------------------------------------------------------------------------
struct ReelState
{
    int fish = 0;
    ItemId item = ITEM_NONE;
    float difficulty = 0.4f;
    float zoneH = 0.28f;
    float zone = 0.25f, zoneV = 0.0f;   // bottom of the catch zone (0..1 - zoneH) and its speed
    float fishPos = 0.5f, fishVel = 0.0f, target = 0.5f, hopT = 0.6f, dart = 0.0f;
    float progress = 0.3f;
    float t = 0.0f, inZone = 0.0f, total = 0.0f;
    bool finished = false, success = false, perfect = false, closed = false;
    bool autoplay = false; // debug: plays itself
    bool held = false;
    float resultT = 0.0f;
    Rng rng{7};
};

void StepReel(ReelState& s, float dt, bool held)
{
    if (s.finished) return;
    s.t += dt;
    const float d = s.difficulty;
    // The fish: hops to a new spot every so often, darting when it is a hard one.
    s.hopT -= dt;
    if (s.hopT <= 0.0f)
    {
        s.hopT = s.rng.Range(0.8f - 0.4f * d, 1.8f - 0.8f * d);
        const float jump = s.rng.Range(0.12f, 0.3f + 0.5f * d);
        s.target = Clamp(s.fishPos + (s.rng.F() < 0.5f ? -jump : jump), 0.07f, 0.93f);
        if (s.fishPos < 0.2f) s.target = Clamp(s.fishPos + jump, 0.07f, 0.93f);
        if (s.fishPos > 0.8f) s.target = Clamp(s.fishPos - jump, 0.07f, 0.93f);
        s.dart = s.rng.F() < 0.3f * d ? 1.0f : 0.0f;
    }
    const float speed = 0.2f + 0.5f * d + s.dart * 0.7f * d;
    const float want = Clamp((s.target - s.fishPos) * 6.0f, -speed, speed);
    s.fishVel += (want - s.fishVel) * std::min(1.0f, dt * (6.0f + 8.0f * d));
    s.fishPos = Clamp(s.fishPos + s.fishVel * dt, 0.04f, 0.96f);

    // The catch zone: lifted while the button is held, sinks otherwise.
    s.zoneV += (held ? 3.0f : -2.7f) * dt;
    s.zoneV = Clamp(s.zoneV, -1.5f, 1.25f);
    s.zone += s.zoneV * dt;
    if (s.zone < 0.0f) s.zone = 0.0f, s.zoneV = -s.zoneV * 0.3f;
    if (s.zone > 1.0f - s.zoneH) s.zone = 1.0f - s.zoneH, s.zoneV = -s.zoneV * 0.2f;

    const bool in = s.fishPos >= s.zone - 0.015f && s.fishPos <= s.zone + s.zoneH + 0.015f;
    s.total += dt;
    if (in) s.inZone += dt;
    s.progress += (in ? (0.2f + 0.05f * (1.0f - d)) : -(0.11f + 0.06f * d)) * dt;
    if (s.progress >= 1.0f)
    {
        s.progress = 1.0f;
        s.finished = s.success = true;
        s.perfect = s.total > 0.1f && s.inZone / s.total > 0.82f;
    }
    else if (s.progress <= 0.0f)
    {
        s.progress = 0.0f;
        s.finished = true;
        s.success = false;
    }
}

class ReelScreen : public WidgetScreen
{
public:
    explicit ReelScreen(std::shared_ptr<ReelState> s) : m_s(std::move(s)) { backdrop = 0.0f; }
    const char* Name() const override { return "reel"; }
    void OnClose(GameContext& ctx) override
    {
        if (!m_s->finished) m_s->finished = true, m_s->success = false;
        m_s->closed = true;
        WidgetScreen::OnClose(ctx);
    }

protected:
    bool Build(GameContext& ctx, UiGui& g, float dt) override
    {
        using namespace UiTheme;
        ReelState& s = *m_s;
        dt = std::min(dt, 0.05f);
        bool held = g.lmbDown || g.rmbDown || g.KeyDown(0x20);
        if (s.autoplay) held = s.zone + s.zoneH * 0.5f < s.fishPos;
        s.held = held;
        StepReel(s, dt, held);
        m_time += dt;

        // A click-clack while the line is being cranked in.
        m_clickT -= dt;
        const bool inZone = s.fishPos >= s.zone && s.fishPos <= s.zone + s.zoneH;
        if (held && inZone && m_clickT <= 0.0f && !s.finished)
        {
            m_clickT = 0.28f;
            PostUiSound("fish.reel", 0.5f);
        }
        if (s.finished)
        {
            if (s.resultT == 0.0f) PostUiSound(s.success ? "ui.coin" : "ui.error", 0.7f);
            s.resultT += dt;
            if (s.resultT > 0.7f) return false;
        }

        const float W = g.Width(), H = g.Height();
        UiRect win{std::floor(W * 0.5f + 72.0f), std::floor(H * 0.5f - 120.0f), 158.0f, 244.0f};
        // The window shivers when the fish is about to escape.
        if (s.progress < 0.2f && !s.finished) win.x += std::sin(m_time * 55.0f) * 1.2f;
        g.Panel(win, "Reeling!");

        const UiRect track{win.x + 36.0f, win.y + 24.0f, 34.0f, 172.0f};
        const UiRect bar{track.Right() + 22.0f, track.y, 14.0f, track.h};

        // the water column
        g.Rect(track.Inset(-2), UiColor::Rgb(0x2A1A0C), 7);
        g.Rect(track, UiColor::Rgb(0x4FA6D8), 5, UiColor::Rgb(0x1E4E78), 1, UiColor::Rgb(0x2A6FA0));
        g.Clip(track);
        for (int i = 0; i < 9; ++i) // drifting light streaks
        {
            const float yy = track.y + std::fmod(static_cast<float>(i) * 21.7f + m_time * 14.0f, track.h);
            g.Rect({track.x + 3.0f + std::fmod(static_cast<float>(i) * 13.0f, 18.0f), yy, 8.0f, 1.0f}, UiColor::Rgb(0xFFFFFF, 46), 0);
        }
        for (int i = 0; i < 4; ++i) // bubbles
        {
            const float yy = track.Bottom() - std::fmod(m_time * (18.0f + i * 5.0f) + i * 40.0f, track.h);
            g.Rect({track.x + 5.0f + i * 7.0f + std::sin(m_time * 2.0f + i) * 2.0f, yy, 3.0f, 3.0f}, UiColor::Rgb(0xFFFFFF, 60), 2, UiColor::Rgb(0xFFFFFF, 90), 1);
        }

        // the catch zone
        const bool fishIn = s.fishPos >= s.zone && s.fishPos <= s.zone + s.zoneH;
        const float zt = track.y + track.h * (1.0f - (s.zone + s.zoneH));
        const UiRect zr{track.x + 1.0f, zt, track.w - 2.0f, track.h * s.zoneH};
        const float glow = 0.55f + 0.2f * std::sin(m_time * 8.0f);
        g.Rect(zr, UiColor::Alpha(fishIn ? UiColor::Rgb(0x9BE87A) : UiColor::Rgb(0x6FC9A0), fishIn ? glow + 0.25f : 0.5f), 4,
               fishIn ? UiColor::Rgb(0xE8FFB0) : UiColor::Rgb(0xBFF0D8), 1.5f);
        g.Rect({zr.x + 3.0f, zr.y + 2.0f, zr.w - 6.0f, 2.0f}, UiColor::Rgb(0xFFFFFF, 90), 1);

        // the fish
        const float fy = track.y + track.h * (1.0f - s.fishPos);
        const float fx = track.CenterX() + std::sin(m_time * 5.0f + s.fishPos * 9.0f) * 3.0f;
        g.Rect({fx - 9.0f, fy + 8.0f, 18.0f, 3.0f}, UiColor::Rgb(0x0E3050, 70), 2); // soft shadow in the water
        g.Item(fx - 10.0f, fy - 10.0f + std::sin(m_time * 9.0f) * 1.0f, 20.0f, s.item);
        g.Unclip();

        // progress bar
        g.Rect(bar.Inset(-2), UiColor::Rgb(0x2A1A0C), 7);
        g.Rect(bar, UiColor::Rgb(0x6A5238), 5, UiColor::Rgb(0x3E2C1A), 1);
        const float fh = (bar.h - 2.0f) * Saturate(s.progress);
        if (fh > 1.0f)
        {
            const uint32_t top = s.progress < 0.35f ? UiColor::Rgb(0xF08A78) : s.progress < 0.7f ? UiColor::Rgb(0xFFD66B) : UiColor::Rgb(0xA8E87A);
            g.Rect({bar.x + 1.0f, bar.Bottom() - 1.0f - fh, bar.w - 2.0f, fh}, top, 4, 0, 0, UiColor::Shade(top, 0.78f));
            g.Rect({bar.x + 3.0f, bar.Bottom() - 1.0f - fh + 1.0f, 3.0f, std::max(0.0f, fh - 3.0f)}, UiColor::Rgb(0xFFFFFF, 70), 1);
        }
        g.Label({bar.x - 8.0f, bar.Bottom() + 3.0f, bar.w + 16.0f, 10.0f}, "catch", 0.75f, UiColor::Rgb(0x6A4A2A), 1);

        if (s.finished)
        {
            const float k = EaseOutBack(s.resultT / 0.3f);
            const char* msg = s.success ? (s.perfect ? "Perfect!" : "Got it!") : "It got away...";
            const float tw = g.TextW(msg, 1.25f) + 22.0f;
            const UiRect pr{std::floor(win.CenterX() - tw * 0.5f), std::floor(win.y + 92.0f - (1.0f - k) * 10.0f), tw, 24.0f};
            g.Rect(pr.Inset(-1), UiColor::Rgb(0x2A1A0C), 9);
            g.Rect(pr, s.success ? UiColor::Rgb(0x6FC060) : UiColor::Rgb(0xD8685A), 8, UiColor::Rgb(0xFFFFFF, 160), 1.5f);
            g.TextIn(pr, msg, 1.25f, textLight, 1, textShadow);
        }
        else
        {
            const float pulse = 0.65f + 0.35f * std::sin(m_time * 5.0f);
            g.Label({win.x + 6.0f, win.Bottom() - 22.0f, win.w - 12.0f, 10.0f},
                    held ? "Reeling..." : "Hold click to lift", 1.0f, UiColor::Alpha(UiColor::Rgb(0x6A4A2A), pulse), 1);
        }
        (void)ctx;
        return true;
    }

private:
    std::shared_ptr<ReelState> m_s;
    float m_time = 0.0f, m_clickT = 0.0f;
};

// ---------------------------------------------------------------------------------------------
// Box models of a fish (the leap out of the water)
// ---------------------------------------------------------------------------------------------
void PushFishModel(std::vector<RenderBox>& out, const FishDef& f, const Mat34& root, float len, float flap, uint8_t extra)
{
    const uint32_t body = f.body, belly = f.belly, fin = f.fin, acc = f.accent;
    const uint8_t gf = static_cast<uint8_t>(extra | (f.glow ? BOX_EMISSIVE : BOX_NONE));
    auto push = [&](const Mat34& m, const Vec3& c, const Vec3& sz, uint32_t col, bool glowPart) {
        RenderBox& b = PushBox(out, m, c, sz, col, glowPart ? gf : extra);
        if (glowPart && f.glow) b.emissive = 90;
    };
    switch (f.shape)
    {
    case FishShape::Long:
    {
        Mat34 j = root * Mat34::Translate({0, 0, len * 0.42f});
        const float seg = len * 0.2f, th = len * 0.1f;
        for (int i = 0; i < 5; ++i)
        {
            const float a = std::sin(flap * 1.4f + static_cast<float>(i) * 0.9f) * 0.28f;
            j = j * Mat34::RotateY(a);
            const float t = static_cast<float>(i) / 4.0f;
            const float h = th * (i == 0 ? 1.1f : 1.0f - 0.45f * t);
            push(j, {0, 0, -seg * 0.5f}, {h * 1.1f, h * 1.8f, seg * 1.02f}, (i % 2 && f.pattern == FishPattern::Stripes) ? acc : body, false);
            push(j, {0, -h * 0.55f, -seg * 0.5f}, {h * 1.0f, h * 0.7f, seg * 0.98f}, belly, false);
            push(j, {0, h * 1.0f, -seg * 0.5f}, {h * 0.15f, h * 0.7f, seg * 0.9f}, fin, false);
            j = j * Mat34::Translate({0, 0, -seg});
        }
        push(root, {0, 0.0f, len * 0.46f}, {th * 1.0f, th * 1.4f, len * 0.1f}, ShadeColor(body, 1.1f), false);
        push(root, {th * 0.5f, th * 0.3f, len * 0.5f}, {th * 0.25f, th * 0.3f, th * 0.25f}, RGBA8(20, 16, 24), false);
        push(root, {-th * 0.5f, th * 0.3f, len * 0.5f}, {th * 0.25f, th * 0.3f, th * 0.25f}, RGBA8(20, 16, 24), false);
        break;
    }
    case FishShape::Flat:
    {
        push(root, {0, 0, 0}, {len * 0.95f, len * 0.09f, len * 0.7f}, body, false);
        push(root, {0, -len * 0.05f, 0}, {len * 0.8f, len * 0.05f, len * 0.6f}, belly, false);
        push(root, {0, 0.02f, len * 0.05f}, {len * 0.5f, len * 0.1f, len * 0.3f}, ShadeColor(body, 1.1f), false);
        const Mat34 tl = root * Mat34::Translate({0, 0, -len * 0.35f}) * Mat34::RotateY(flap * 0.3f);
        push(tl, {0, 0, -len * 0.25f}, {len * 0.05f, len * 0.04f, len * 0.5f}, ShadeColor(body, 0.8f), false);
        break;
    }
    case FishShape::Jelly:
    {
        push(root, {0, len * 0.1f, 0}, {len * 0.6f, len * 0.35f, len * 0.6f}, body, true);
        push(root, {0, len * 0.28f, 0}, {len * 0.4f, len * 0.12f, len * 0.4f}, ShadeColor(belly, 1.0f), true);
        for (int i = 0; i < 4; ++i)
        {
            const float a = static_cast<float>(i) * 1.5708f + 0.7f;
            const float sw = std::sin(flap * 1.2f + static_cast<float>(i)) * 0.08f * len;
            push(root, {std::cos(a) * len * 0.2f + sw, -len * 0.22f, std::sin(a) * len * 0.2f}, {len * 0.06f, len * 0.5f, len * 0.06f}, fin, true);
        }
        break;
    }
    default:
    {
        const bool tall = f.shape == FishShape::Tall, round = f.shape == FishShape::Round, ang = f.shape == FishShape::Angler;
        const float h = (tall ? 0.46f : round ? 0.62f : ang ? 0.5f : 0.3f) * len;
        const float w = (round ? 0.62f : tall ? 0.2f : 0.22f) * len;
        const float bl = (round ? 0.6f : 0.5f) * len;
        push(root, {0, 0, 0}, {w, h, bl}, body, false);
        push(root, {0, -h * 0.28f, 0.01f * len}, {w * 1.02f, h * 0.45f, bl * 0.94f}, belly, false);
        push(root, {0, h * 0.02f, bl * 0.58f}, {w * 0.9f, h * 0.85f, len * 0.2f}, ShadeColor(body, 1.06f), false);
        if (ang)
        {
            push(root, {0, -h * 0.1f, bl * 0.68f}, {w * 0.8f, h * 0.18f, len * 0.16f}, RGBA8(250, 240, 230), false);
            push(root, {0, h * 0.8f, bl * 0.4f}, {w * 0.08f, h * 0.7f, w * 0.08f}, ShadeColor(body, 0.8f), false);
            push(root, {0, h * 1.2f, bl * 0.45f}, {w * 0.28f, w * 0.28f, w * 0.28f}, acc, true);
        }
        for (int s = -1; s <= 1; s += 2)
        {
            push(root, {static_cast<float>(s) * w * 0.5f, h * 0.14f, bl * 0.66f}, {w * 0.1f, h * 0.2f, h * 0.2f}, RGBA8(18, 14, 22), false);
            push(root, {static_cast<float>(s) * w * 0.52f, -h * 0.1f, bl * 0.2f}, {w * 0.08f, h * 0.22f, len * 0.12f}, ShadeColor(fin, 0.95f), false);
        }
        if (f.pattern == FishPattern::Band || f.pattern == FishPattern::Stripes)
        {
            push(root, {0, 0, bl * 0.12f}, {w * 1.05f, h * 1.02f, len * 0.06f}, acc, true);
            if (f.pattern == FishPattern::Stripes) push(root, {0, 0, -bl * 0.12f}, {w * 1.05f, h * 1.02f, len * 0.05f}, acc, true);
        }
        push(root, {0, h * 0.64f, -bl * 0.05f}, {w * 0.12f, h * 0.42f, len * 0.24f}, fin, false);
        const Mat34 tl = root * Mat34::Translate({0, 0, -bl * 0.5f}) * Mat34::RotateY(flap * 0.5f);
        push(tl, {0, 0, -len * 0.06f}, {w * 0.5f, h * 0.45f, len * 0.16f}, ShadeColor(body, 0.92f), false);
        push(tl, {0, 0, -len * 0.18f}, {w * 0.14f, h * (tall ? 0.95f : 0.8f), len * 0.15f}, fin, true);
        break;
    }
    }
}

// ---------------------------------------------------------------------------------------------
// The system
// ---------------------------------------------------------------------------------------------
enum class FState : uint8_t { Idle, Charging, Flight, Floating, Bite, Reeling, Leap, Retract };

struct Ripple
{
    Vec3 c;
    float age = 0.0f, life = 1.2f, maxR = 1.0f, width = 0.04f;
};

struct FishShadow
{
    Vec3 anchor;
    float radius = 1.5f, phase = 0.0f, speed = 0.6f, scale = 1.0f, grow = 0.0f, surfY = 0.0f;
    bool dying = false;
};

class CatchingSystem : public GameSystem
{
public:
    const char* Name() const override { return "CatchingSystem"; }
    void RegisterContent() override { RegisterFishItems(); }
    void Init(GameContext&) override { ClearCatchCards(); }
    void OnDimensionChanged(GameContext& ctx) override
    {
        Reset(ctx, false);
        m_shadows.clear();
        m_ripples.clear();
        ClearCatchCards();
    }

    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

private:
    // ---- state ----
    FState m_state = FState::Idle;
    int m_button = 0;
    float m_t = 0.0f;       // time in the current state
    float m_power = 0.0f;
    Vec3 m_bobber, m_bobberVel, m_origin; // m_origin: where it landed
    float m_surfY = 0.0f;
    bool m_lava = false;
    uint32_t m_hab = H_PLAINS;
    float m_biteAt = 5.0f;
    float m_nibbleAt[3] = {-1, -1, -1};
    int m_nibblesDone = 0;
    float m_nibbleT = -1.0f;
    bool m_baited = false;
    int m_fish = 0;
    float m_size = 20.0f;
    bool m_perfect = false;
    std::shared_ptr<ReelState> m_reel;
    Vec3 m_leapFrom;
    float m_leapT = 0.0f;
    Vec3 m_retractFrom;

    bool m_holdingRod = false;
    int m_rodTier = 0;
    Rng m_rng{0x51F15Eu};
    int m_frame = 0;
    std::string m_hint;
    float m_hintT = 0.0f;
    bool m_nearWater = false;
    float m_nearT = 0.0f;
    std::vector<Ripple> m_ripples;
    std::vector<FishShadow> m_shadows;
    float m_shadowT = 0.0f;
    bool m_demoDone = false;
    bool m_demoFreezeBite = false;
    float m_biteWin = BITE_WINDOW;
    float m_splashT = 0.0f;

    // ---- persistent ----
    std::map<std::string, float> m_best;
    std::map<std::string, int> m_counts;

    // ---- helpers ----
    Vec3 RodTip(const GameContext& ctx) const;
    void Hint(const std::string& s, float seconds = 2.2f) { m_hint = s, m_hintT = seconds; }
    void Reset(GameContext& ctx, bool sound);
    void BeginCast(GameContext& ctx);
    void StartRetract(GameContext& ctx, float delay);
    void Splash(GameContext& ctx, const Vec3& p, float strength, bool big);
    void AddRipple(const Vec3& p, float maxR, float life = 1.3f, float width = 0.045f);
    int PickFish(const GameContext& ctx, bool baited);
    bool ConsumeBait(GameContext& ctx);
    void BeginBite(GameContext& ctx);
    void OpenReel(GameContext& ctx);
    void FinishReel(GameContext& ctx);
    void Deliver(GameContext& ctx);
    void UpdateShadows(GameContext& ctx, float dt);
    void UpdateFlight(GameContext& ctx, float dt);
    void RunDemo(GameContext& ctx);
    bool Probe(const World& w, const Vec3& p, float& surf, bool& lava) const;
    Vec3 LaunchVelocity(const Vec3& look, float power) const
    {
        const Vec3 d = Normalize(look + Vec3(0.0f, 0.38f, 0.0f));
        return d * (6.5f + 15.5f * power);
    }
};

// ---------------------------------------------------------------------------------------------
Vec3 CatchingSystem::RodTip(const GameContext& ctx) const
{
    const Vec3 eye = ctx.game ? ctx.game->EyePosition() : ctx.player->EyePosition();
    const float yaw = ctx.player->Yaw(), pitch = ctx.player->Pitch();
    const Vec3 fwd = ForwardFromYawPitch(yaw, pitch);
    const Vec3 right = Normalize(Vec3(std::cos(yaw), 0.0f, -std::sin(yaw)));
    const Vec3 up = Cross(fwd, right);
    // Held rod pose (mirrors ToolsSystem's idle pose): hand pivot, tilt, and the tip of the sprite.
    const Mat34 m = Mat34::Translate({0.40f, -0.31f, 0.58f}) * Mat34::RotateY(0.32f) * Mat34::RotateX(0.38f) * Mat34::RotateZ(1.5708f + 0.1f);
    const Vec3 tip = m.Point({0.2756f, 0.2756f, 0.0f});
    return eye + right * tip.x + up * tip.y + fwd * tip.z;
}

bool CatchingSystem::Probe(const World& w, const Vec3& p, float& surf, bool& lava) const
{
    // returns true when p is inside a liquid or a solid (a hit); surf < 0 for solids
    const int x = FloorToInt(p.x), y = FloorToInt(p.y), z = FloorToInt(p.z);
    if (!w.IsBlockLoaded(x, z)) return false;
    const BlockId b = w.GetBlock(x, y, z);
    if (b == BlockId::Water)
    {
        float s = static_cast<float>(y) + WaterSurfaceHeight(w.GetMeta(x, y, z));
        if (w.GetBlock(x, y + 1, z) == BlockId::Water) s = static_cast<float>(y) + 1.0f;
        if (p.y < s)
        {
            surf = s;
            lava = false;
            return true;
        }
        return false;
    }
    if (b == BlockId::Lava)
    {
        surf = static_cast<float>(y) + 1.0f;
        lava = true;
        return true;
    }
    if (GetBlockInfo(b).solid)
    {
        surf = -1.0f;
        return true;
    }
    return false;
}

void CatchingSystem::AddRipple(const Vec3& p, float maxR, float life, float width)
{
    if (m_ripples.size() > 10) m_ripples.erase(m_ripples.begin());
    Ripple r;
    r.c = p;
    r.maxR = maxR;
    r.life = life;
    r.width = width;
    m_ripples.push_back(r);
}

void CatchingSystem::Splash(GameContext& ctx, const Vec3& p, float strength, bool big)
{
    float col[4] = {0.82f, 0.93f, 1.0f, 0.95f};
    if (m_lava)
    {
        col[0] = 1.0f, col[1] = 0.55f, col[2] = 0.16f;
        ctx.particles->SpawnBurst(ParticleType::Ember, p, big ? 16 : 6, col, 2.6f, 0.09f, 1.0f, 2.5f, 0.15f);
        return;
    }
    ctx.particles->SpawnBurst(ParticleType::Droplet, p, big ? 22 : 8, col, big ? 3.4f : 2.0f, 0.07f, 0.8f, big ? 3.2f : 1.8f, 0.12f);
    float foam[4] = {1.0f, 1.0f, 1.0f, 0.8f};
    ctx.particles->SpawnBurst(ParticleType::Spray, p + Vec3(0, 0.05f, 0), big ? 6 : 2, foam, 0.9f, 0.3f, 0.8f, 0.8f, 0.2f);
    if (big) ctx.particles->SpawnSplash(p, strength);
}

void CatchingSystem::Reset(GameContext& ctx, bool sound)
{
    (void)sound;
    if (m_reel && ctx.ui && ctx.ui->Top() && std::strcmp(ctx.ui->Top()->Name(), "reel") == 0) ctx.ui->Close();
    m_reel.reset();
    m_state = FState::Idle;
    m_t = 0.0f;
}

bool CatchingSystem::ConsumeBait(GameContext& ctx)
{
    // Bait items belong to the shop's namespace: use whatever "bait.*" the bag holds.
    Inventory& inv = *ctx.inventory;
    for (int i = 0; i < Inventory::SLOTS; ++i)
    {
        const ItemStack& s = inv.Slot(i);
        if (s.Empty()) continue;
        if (Items::Get(s.id).key.rfind("bait.", 0) == 0)
        {
            const std::string nm = Items::Get(s.id).name;
            inv.Remove(s.id, 1);
            Hint(nm + " on the hook!");
            return true;
        }
    }
    return false;
}

void CatchingSystem::BeginCast(GameContext& ctx)
{
    const Vec3 tip = RodTip(ctx);
    const Vec3 look = ctx.player->LookDir();
    m_bobber = tip;
    m_bobberVel = LaunchVelocity(look, m_power);
    m_state = FState::Flight;
    m_t = 0.0f;
    m_baited = ConsumeBait(ctx);
    PostSound("fish.cast", tip, 0.8f, 0.9f + 0.3f * m_power);
    PostSound("tool.swing", tip, 0.5f, 1.1f);
    if (auto* tools = dynamic_cast<ToolsSystem*>(ctx.game->FindSystem("ToolsSystem")))
        tools->PlaySwing(Cozy::SwingKind::Chop, 0.45f);
    ctx.game->AddShake(0.04f);
    float col[4] = {1, 1, 1, 0.7f};
    ctx.particles->SpawnBurst(ParticleType::Sparkle, tip, 4, col, 0.8f, 0.12f, 0.45f, 0.2f, 0.1f);
}

void CatchingSystem::StartRetract(GameContext& ctx, float delay)
{
    (void)ctx;
    m_state = FState::Retract;
    m_t = -delay;
    m_retractFrom = m_bobber;
}

void CatchingSystem::UpdateFlight(GameContext& ctx, float dt)
{
    const World& w = *ctx.world;
    float left = dt;
    while (left > 0.0f && m_state == FState::Flight)
    {
        const float h = std::min(left, 0.02f);
        left -= h;
        m_bobberVel.y -= 17.0f * h;
        m_bobberVel = m_bobberVel * (1.0f - 0.12f * h);
        const Vec3 prev = m_bobber;
        m_bobber += m_bobberVel * h;
        float surf = -1.0f;
        bool lava = false;
        if (Probe(w, m_bobber, surf, lava))
        {
            if (surf > 0.0f)
            {
                m_bobber.y = surf;
                m_surfY = surf;
                m_lava = lava;
                m_origin = m_bobber;
                m_state = FState::Floating;
                m_t = 0.0f;
                // pick the habitat and schedule the nibbles
                const int bx = FloorToInt(m_bobber.x), by = FloorToInt(m_bobber.y), bz = FloorToInt(m_bobber.z);
                m_hab = lava ? H_MAGMA : HabitatMask(ctx.dimension, w.GetRegion(bx, by, bz));
                float wait = m_rng.Range(3.2f, 8.5f);
                if (ctx.weather && ctx.weather->Rain() > 0.3f && !ctx.weather->IsSnow()) wait *= 0.72f;
                const float hr = ctx.calendar->HourF();
                if ((hr > 5.0f && hr < 7.5f) || (hr > 17.0f && hr < 19.5f)) wait *= 0.82f;
                if (m_baited) wait *= 0.6f;
                wait *= 1.0f - 0.06f * static_cast<float>(m_rodTier);
                m_biteAt = std::max(2.2f, wait);
                m_nibblesDone = 0;
                m_nibbleT = -1.0f;
                const int nn = 1 + m_rng.Int(3);
                for (int i = 0; i < 3; ++i) m_nibbleAt[i] = i < nn ? m_biteAt * (0.25f + 0.5f * (static_cast<float>(i) + m_rng.F() * 0.8f) / static_cast<float>(nn)) : -1.0f;
                Splash(ctx, m_bobber, 0.4f, false);
                AddRipple(m_bobber, 1.1f, 1.4f);
                PostSound(lava ? "fish.lava" : "fish.splash", m_bobber, 0.7f, 1.0f);
                return;
            }
            // hit the ground / a wall: the lure plops down and returns
            m_bobber = prev;
            float col[4] = {0.7f, 0.65f, 0.5f, 0.6f};
            ctx.particles->SpawnBurst(ParticleType::DustMote, m_bobber, 5, col, 0.8f, 0.12f, 0.6f, 0.6f, 0.1f);
            PostSound("fish.plop", m_bobber, 0.5f, 1.2f);
            Hint("There's no water there...");
            StartRetract(ctx, 0.35f);
            return;
        }
    }
    if (m_t > 3.0f || m_bobber.y < -10.0f)
    {
        Hint("There's no water there...");
        StartRetract(ctx, 0.0f);
    }
}

int CatchingSystem::PickFish(const GameContext& ctx, bool baited)
{
    const float hour = ctx.calendar->HourF();
    const uint8_t sb = SeasonBit(ctx.calendar->season);
    const bool rain = ctx.weather && ctx.weather->Rain() > 0.3f && !ctx.weather->IsSnow();
    static const float rw[5] = {100.0f, 42.0f, 15.0f, 5.5f, 1.5f};
    int n = 0;
    const FishDef* t = FishTable(n);
    float w[FISH_MAX] = {};
    float total = 0.0f;
    for (int i = 0; i < n && i < FISH_MAX; ++i)
    {
        const FishDef& f = t[i];
        if (!(f.hab & m_hab)) continue;
        if (f.seasons && !(f.seasons & sb)) continue;
        if (!HourInWindow(hour, f.hour0, f.hour1)) continue;
        float wt = rw[std::min<int>(f.rarity, 4)];
        const int bits = std::popcount(f.hab);
        wt *= bits <= 2 ? 1.5f : bits >= 7 ? 0.8f : 1.0f;
        if (f.weather == WeatherPref::Rain) wt *= rain ? 3.0f : 0.5f;
        if (f.weather == WeatherPref::Clear) wt *= rain ? 0.15f : 1.0f;
        if (f.rarity >= 2) wt *= (baited ? 1.8f : 1.0f) * (1.0f + 0.12f * static_cast<float>(m_rodTier));
        w[i] = wt;
        total += wt;
    }
    if (total <= 0.0f) return 0;
    float r = m_rng.F() * total;
    for (int i = 0; i < n && i < FISH_MAX; ++i)
    {
        r -= w[i];
        if (r <= 0.0f && w[i] > 0.0f) return i;
    }
    return 0;
}

void CatchingSystem::BeginBite(GameContext& ctx)
{
    int n = 0;
    const FishDef* t = FishTable(n);
    m_fish = PickFish(ctx, m_baited);
    const FishDef& f = t[m_fish];
    if (ctx.inventory->RoomFor(f.item) <= 0)
    {
        Hint("Your bag is full!");
        PostUiSound("ui.error", 0.6f);
        StartRetract(ctx, 0.0f);
        return;
    }
    // size: mostly smallish, with the odd whopper; better rods find bigger fish
    const float k = std::pow(m_rng.F(), 1.6f - 0.1f * static_cast<float>(m_rodTier));
    m_size = f.sizeMin + (f.sizeMax - f.sizeMin) * k;
    m_biteWin = BITE_WINDOW - 0.4f * f.difficulty;
    m_state = FState::Bite;
    m_t = 0.0f;
    m_splashT = 0.0f;
    Splash(ctx, m_bobber, 0.9f, true);
    AddRipple(m_bobber, 1.8f, 1.5f, 0.06f);
    AddRipple(m_bobber, 1.0f, 1.0f, 0.05f);
    PostSound("fish.bite", m_bobber, 1.0f, 1.0f);
    ctx.game->AddShake(0.22f);
}

void CatchingSystem::OpenReel(GameContext& ctx)
{
    int n = 0;
    const FishDef* t = FishTable(n);
    const FishDef& f = t[m_fish];
    auto s = std::make_shared<ReelState>();
    s->fish = m_fish;
    s->item = f.item;
    s->difficulty = f.difficulty;
    s->zoneH = Clamp(0.31f - 0.11f * f.difficulty + 0.02f * static_cast<float>(m_rodTier), 0.16f, 0.42f);
    s->progress = 0.32f;
    s->fishPos = 0.5f;
    s->target = 0.5f;
    s->zone = 0.35f;
    s->rng = Rng(static_cast<uint32_t>(m_frame) * 31u + static_cast<uint32_t>(m_fish) + 11u);
    m_reel = s;
    m_state = FState::Reeling;
    m_t = 0.0f;
    m_splashT = 0.0f;
    PostSound("fish.hook", m_bobber, 0.8f, 1.0f);
    ctx.ui->Open(std::make_unique<ReelScreen>(s), ctx);
}

void CatchingSystem::FinishReel(GameContext& ctx)
{
    const bool ok = m_reel && m_reel->success;
    m_perfect = ok && m_reel->perfect;
    m_reel.reset();
    if (ok)
    {
        m_state = FState::Leap;
        m_t = 0.0f;
        m_leapFrom = m_bobber;
        PostSound("fish.catch", m_bobber, 0.9f, 1.0f);
        Splash(ctx, m_bobber, 1.0f, true);
        AddRipple(m_bobber, 2.0f, 1.6f, 0.06f);
    }
    else
    {
        Hint("It got away...");
        PostSound("fish.escape", m_bobber, 0.7f, 0.9f);
        StartRetract(ctx, 0.1f);
    }
}

void CatchingSystem::Deliver(GameContext& ctx)
{
    int n = 0;
    const FishDef* t = FishTable(n);
    const FishDef& f = t[m_fish];
    const float size = std::round(m_size * (m_perfect ? 1.1f : 1.0f) * 10.0f) / 10.0f;
    const bool isNew = !ctx.collections->IsDiscovered(f.key);
    const int left = ctx.game->GiveItem(f.item, 1, false);
    const Vec3 pp = ctx.player->Position() + Vec3(0.0f, 1.2f, 0.0f);
    if (left > 0)
    {
        ctx.Toast("Your bag is full!", 0xFF7A8AF0u);
        PostUiSound("ui.error", 0.6f);
    }
    else
    {
        const std::string key = f.key;
        const int cnt = ++m_counts[key];
        float& best = m_best[key];
        const bool record = best > 0.0f && size > best + 0.05f;
        best = std::max(best, size);
        ctx.Post(GameEventType::FishCaught, key, static_cast<int64_t>(std::lround(size)), f.item, 1);
        CatchCard card;
        card.item = f.item;
        card.size = size;
        card.isNew = isNew;
        card.record = record;
        card.count = cnt;
        PushCatchCard(card);
        const float col[4] = {1.0f, 0.9f, 0.45f, 1.0f};
        ctx.particles->SpawnBurst(ParticleType::Sparkle, pp, isNew || f.rarity >= 3 ? 18 : 8, col, 1.8f, 0.16f, 0.9f, 0.8f, 0.3f);
        PostUiSound(isNew ? "ui.quest" : "item.pickup", 0.8f);
    }
    m_state = FState::Idle;
    m_t = 0.0f;
}

void CatchingSystem::UpdateShadows(GameContext& ctx, float dt)
{
    const Vec3 pp = ctx.player->Position();
    for (FishShadow& s : m_shadows)
    {
        s.phase += dt * s.speed;
        s.grow = Clamp(s.grow + (s.dying ? -1.4f : 1.0f) * dt, 0.0f, 1.0f);
    }
    m_shadows.erase(std::remove_if(m_shadows.begin(), m_shadows.end(), [](const FishShadow& s) { return s.dying && s.grow <= 0.0f; }),
                    m_shadows.end());
    m_shadowT -= dt;
    if (m_shadowT > 0.0f) return;
    m_shadowT = 0.8f;
    const bool hide = ctx.player->IsInWater() || ctx.player->IsFlying();
    int active = 0;
    for (FishShadow& s : m_shadows)
    {
        const float dx = s.anchor.x - pp.x, dz = s.anchor.z - pp.z;
        if (hide || dx * dx + dz * dz > 26.0f * 26.0f) s.dying = true;
        if (!s.dying) ++active;
    }
    const int target = m_holdingRod ? 5 : 2;
    if (hide || active >= target) return;
    const World& w = *ctx.world;
    const float yaw = ctx.player->Yaw();
    for (int tries = 0; tries < 6; ++tries)
    {
        const float ang = m_rng.F() < 0.7f ? yaw + m_rng.Range(-1.2f, 1.2f) : m_rng.Range(0.0f, 6.283f);
        const float dist = m_rng.Range(4.5f, 15.0f);
        const int x = FloorToInt(pp.x + std::sin(ang) * dist), z = FloorToInt(pp.z + std::cos(ang) * dist);
        float surf = 0.0f;
        bool lava = false;
        if (!LiquidInColumn(w, x, z, FloorToInt(pp.y) + 4, FloorToInt(pp.y) - 9, surf, lava, 3) || lava) continue;
        // keep the whole circle over water: probe the neighbours
        bool ok = true;
        for (int k = 0; k < 4 && ok; ++k)
        {
            float s2;
            bool l2;
            ok = LiquidInColumn(w, x + (k == 0) - (k == 1) * 2, z + (k == 2) - (k == 3) * 2, FloorToInt(surf) + 2, FloorToInt(surf) - 4, s2, l2, 2);
        }
        if (!ok) continue;
        bool crowded = false;
        for (const FishShadow& s : m_shadows)
            if (std::fabs(s.anchor.x - static_cast<float>(x)) + std::fabs(s.anchor.z - static_cast<float>(z)) < 3.5f) crowded = true;
        if (crowded) continue;
        FishShadow s;
        s.anchor = Vec3(static_cast<float>(x) + 0.5f, surf, static_cast<float>(z) + 0.5f);
        s.surfY = surf;
        s.radius = m_rng.Range(0.7f, 1.5f);
        s.phase = m_rng.Range(0.0f, 6.283f);
        s.speed = m_rng.Range(0.45f, 0.9f) * (m_rng.F() < 0.5f ? 1.0f : -1.0f);
        s.scale = m_rng.Range(0.7f, 1.6f);
        m_shadows.push_back(s);
        break;
    }
}

void CatchingSystem::Update(GameContext& ctx, float dt)
{
    ++m_frame;
    UpdateCatchCards(dt);
    m_hintT -= dt;
    if (!ctx.input || !ctx.player || !ctx.world) return;
    const ItemStack& sel = ctx.inventory->Selected();
    const ItemDef& hd = Items::Get(sel.Empty() ? ITEM_NONE : sel.id);
    m_holdingRod = !sel.Empty() && hd.tool == ToolType::FishingRod;
    if (m_holdingRod) m_rodTier = hd.toolTier;

    for (Ripple& r : m_ripples) r.age += dt;
    m_ripples.erase(std::remove_if(m_ripples.begin(), m_ripples.end(), [](const Ripple& r) { return r.age >= r.life; }), m_ripples.end());
    UpdateShadows(ctx, dt);

    // Dropped the rod (or opened a menu) mid-cast: the line reels itself in.
    if (!m_holdingRod && m_state != FState::Idle && m_state != FState::Leap)
    {
        if (m_state != FState::Reeling && m_state != FState::Retract) Splash(ctx, m_bobber, 0.2f, false);
        Reset(ctx, false);
    }
    if (m_state == FState::Charging && (ctx.ui->IsOpen() || !ctx.input->captured)) m_state = FState::Idle;

    switch (m_state)
    {
    case FState::Idle: break;
    case FState::Charging:
    {
        m_t += dt;
        m_power = EaseInOut(std::min(1.0f, m_t / 1.15f));
        if (!ctx.input->mouseDown[m_button])
        {
            if (m_t < 0.1f) m_power = 0.3f;
            BeginCast(ctx);
        }
        break;
    }
    case FState::Flight:
        m_t += dt;
        UpdateFlight(ctx, dt);
        break;
    case FState::Floating:
    {
        m_t += dt;
        if (m_nibbleT >= 0.0f)
        {
            m_nibbleT += dt;
            if (m_nibbleT > 0.5f) m_nibbleT = -1.0f;
        }
        if (m_nibblesDone < 3 && m_nibbleAt[m_nibblesDone] >= 0.0f && m_t >= m_nibbleAt[m_nibblesDone])
        {
            ++m_nibblesDone;
            m_nibbleT = 0.0f;
            AddRipple(m_bobber, 0.7f, 0.9f, 0.035f);
            Splash(ctx, m_bobber, 0.2f, false);
            PostSound("fish.nibble", m_bobber, 0.4f, 1.0f + 0.2f * m_rng.F());
        }
        if (m_t >= m_biteAt && !m_demoFreezeBite) BeginBite(ctx);
        break;
    }
    case FState::Bite:
        m_t += dt;
        m_splashT -= dt;
        if (m_splashT <= 0.0f)
        {
            m_splashT = 0.32f;
            AddRipple(m_bobber, 1.2f, 0.9f, 0.04f);
            Splash(ctx, m_bobber, 0.3f, false);
        }
        if (m_t > m_biteWin && !m_demoFreezeBite)
        {
            Hint("It got away...");
            PostSound("fish.escape", m_bobber, 0.6f, 1.0f);
            m_state = FState::Floating;
            m_t = 0.0f;
            m_biteAt = m_rng.Range(3.0f, 6.0f);
            m_nibblesDone = 3;
            m_nibbleT = -1.0f;
        }
        break;
    case FState::Reeling:
        m_t += dt;
        if (m_reel && m_reel->closed) FinishReel(ctx);
        else if (m_reel)
        {
            m_splashT -= dt;
            if (m_splashT <= 0.0f)
            {
                m_splashT = 0.18f;
                Splash(ctx, m_bobber, 0.3f, false);
                if (m_reel->held) AddRipple(m_bobber, 1.0f, 0.7f, 0.035f);
            }
        }
        break;
    case FState::Leap:
    {
        m_t += dt;
        const float u = Saturate(m_t / 0.85f);
        const Vec3 pp = ctx.player->Position() + Vec3(0.0f, 1.0f, 0.0f);
        const Vec3 pos = Lerp(m_leapFrom, pp, EaseInOut(u)) + Vec3(0.0f, 1.8f * 4.0f * u * (1.0f - u), 0.0f);
        const float col[4] = {0.85f, 0.95f, 1.0f, 0.9f};
        if (u < 0.95f) ctx.particles->SpawnBurst(ParticleType::Droplet, pos, 1, col, 0.6f, 0.05f, 0.5f, 0.0f, 0.05f);
        if (m_t >= 0.85f) Deliver(ctx);
        break;
    }
    case FState::Retract:
        m_t += dt;
        if (m_t >= 0.4f) m_state = FState::Idle;
        break;
    }
    RunDemo(ctx);
}

bool CatchingSystem::OnUse(GameContext& ctx, UseAction& use)
{
    if (use.item == ITEM_NONE || Items::Get(use.item).tool != ToolType::FishingRod) return false;
    if (use.entity && use.entity->kind == EntityKind::Npc) return false;
    if (!use.pressed) return true; // holding the button must not mine or swing anything else
    switch (m_state)
    {
    case FState::Idle:
        if (ctx.player->IsInWater())
        {
            Hint("You can't fish while swimming.");
            PostUiSound("ui.error", 0.5f);
            break;
        }
        m_state = FState::Charging;
        m_button = use.button;
        m_t = 0.0f;
        m_power = 0.0f;
        break;
    case FState::Floating:
        Hint("Too early! Wait for the splash.");
        PostSound("fish.reel", m_bobber, 0.5f, 1.2f);
        StartRetract(ctx, 0.0f);
        break;
    case FState::Bite:
        OpenReel(ctx);
        break;
    default: break;
    }
    return true;
}

void CatchingSystem::RunDemo(GameContext& ctx)
{
    static const char* e = std::getenv("VOXEL_CATCH_DEMO");
    if (!e || m_demoDone) return;
    if (!std::strcmp(e, "card") || !std::strcmp(e, "bugcard"))
    {
        if (m_frame < 40) return;
        m_demoDone = true;
        CatchCard c;
        if (!std::strcmp(e, "card"))
        {
            int n = 0;
            const FishDef* t = FishTable(n);
            c.item = t[std::min(n - 1, 12)].item;
            c.size = 47.5f;
            c.record = true;
        }
        else
        {
            int n = 0;
            const BugDef* t = BugTable(n);
            c.item = t[std::min(n - 1, 2)].item;
            c.count = 3;
        }
        c.isNew = true;
        PushCatchCard(c);
        HoldCatchCards(true);
        return;
    }
    if (!std::strcmp(e, "icons")) // discover every fish and bug (for a look at the collection icons)
    {
        int n = 0;
        const FishDef* ft = FishTable(n);
        for (int i = 0; i < n; ++i) ctx.collections->Discover(ft[i].key);
        const BugDef* bt = BugTable(n);
        for (int i = 0; i < n; ++i) ctx.collections->Discover(bt[i].key);
        m_demoDone = true;
        return;
    }
    if (std::strcmp(e, "fish") && std::strcmp(e, "bite") && std::strcmp(e, "reel")) return;
    Inventory& inv = *ctx.inventory;
    if (m_frame == 20)
        for (int i = 0; i < Inventory::HOTBAR; ++i)
            if (!inv.Slot(i).Empty() && Items::Get(inv.Slot(i).id).tool == ToolType::FishingRod) inv.Select(i);
    if (m_frame < 45) return;
    m_demoDone = true;
    const World& w = *ctx.world;
    const Vec3 pp = ctx.player->Position();
    const float yaw = ctx.player->Yaw();
    bool found = false, lava = false;
    float surf = 0.0f;
    int fx = 0, fz = 0;
    for (int pass = 0; pass < 2 && !found; ++pass)
        for (int r = 6; r < 180 && !found; ++r)
            for (int k = 0; k < (pass == 0 ? 9 : 72) && !found; ++k)
            {
                const float ang = pass == 0 ? yaw + (static_cast<float>(k) - 4.0f) * 0.12f : static_cast<float>(k) * 0.0873f;
                const int x = FloorToInt(pp.x + std::sin(ang) * static_cast<float>(r)), z = FloorToInt(pp.z + std::cos(ang) * static_cast<float>(r));
                if (!w.IsBlockLoaded(x, z)) continue;
                const int sh = w.GetSurfaceHeight(x, z);
                if (sh < 0) continue;
                if (!LiquidInColumn(w, x, z, sh + 1, sh - 3, surf, lava, 2)) continue;
                // want a calm pond: the neighbours must be liquid at the same height (no waterfalls)
                bool calm = true;
                for (int dz = -3; dz <= 3 && calm; dz += 3)
                    for (int dx = -3; dx <= 3 && calm; dx += 3)
                    {
                        float s2 = 0.0f;
                        bool l2 = false;
                        const int sh2 = w.GetSurfaceHeight(x + dx, z + dz);
                        if (!LiquidInColumn(w, x + dx, z + dz, sh2 + 1, sh2 - 3, s2, l2, 2) || std::fabs(s2 - surf) > 0.05f) calm = false;
                    }
                if (calm) found = true, fx = x, fz = z;
            }
    if (!found)
    {
        std::printf("CATCH_DEMO: no water found near %.1f %.1f %.1f\n", static_cast<double>(pp.x), static_cast<double>(pp.y), static_cast<double>(pp.z));
        return;
    }
    std::printf("CATCH_DEMO: water at %d %.2f %d (lava=%d)\n", fx, static_cast<double>(surf), fz, lava ? 1 : 0);
    m_bobber = m_origin = Vec3(static_cast<float>(fx) + 0.5f, surf, static_cast<float>(fz) + 0.5f);
    m_surfY = surf;
    m_lava = lava;
    m_hab = lava ? H_MAGMA : HabitatMask(ctx.dimension, w.GetRegion(fx, FloorToInt(surf), fz));
    m_state = FState::Floating;
    m_t = 2.0f;
    m_biteAt = 1e9f;
    m_nibblesDone = 3;
    AddRipple(m_bobber, 1.2f, 3.0f);
    if (!std::strcmp(e, "bite") || !std::strcmp(e, "reel"))
    {
        m_demoFreezeBite = true;
        if (!std::strcmp(e, "reel"))
        {
            int n = 0;
            const FishDef* t = FishTable(n);
            int pick = 0;
            for (int i = 0; i < n; ++i)
                if ((t[i].hab & m_hab) && t[i].rarity >= 1) { pick = i; break; }
            BeginBite(ctx);
            m_fish = pick;
            OpenReel(ctx);
            m_reel->autoplay = true;
        }
        else
            BeginBite(ctx);
    }
}

namespace
{
void PushRing(std::vector<RenderBox>& out, const Vec3& c, float r, float th, uint32_t color)
{
    constexpr int N = 16;
    Vec3 prev = c + Vec3(r, 0, 0);
    for (int i = 1; i <= N; ++i)
    {
        const float a = static_cast<float>(i) / static_cast<float>(N) * 6.2831853f;
        const Vec3 p = c + Vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        PushSegment(out, prev, p, th, color, BOX_UNLIT | BOX_NO_SHADOW);
        prev = p;
    }
}

void PushLine(std::vector<RenderBox>& out, const Vec3& a, const Vec3& b, float sag, float minY, float th)
{
    constexpr int N = 14;
    Vec3 prev = a;
    for (int i = 1; i <= N; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(N);
        Vec3 p = Lerp(a, b, t);
        p.y -= sag * 4.0f * t * (1.0f - t);
        if (i < N) p.y = std::max(p.y, minY);
        PushSegment(out, prev, p, th, LineColor(), BOX_UNLIT | BOX_NO_SHADOW);
        prev = p;
    }
}

void PushBobber(std::vector<RenderBox>& out, const Vec3& pos, float spin, float tilt)
{
    const Mat34 root = Mat34::Translate(pos) * Mat34::RotateY(spin) * Mat34::RotateZ(tilt);
    PushBox(out, root, {0, 0.085f, 0}, {0.13f, 0.1f, 0.13f}, RGBA8(232, 62, 52));
    PushBox(out, root, {0, 0.0f, 0}, {0.14f, 0.07f, 0.14f}, RGBA8(250, 246, 238));
    PushBox(out, root, {0, -0.065f, 0}, {0.09f, 0.06f, 0.09f}, RGBA8(232, 62, 52));
    PushBox(out, root, {0, 0.16f, 0}, {0.025f, 0.07f, 0.025f}, RGBA8(250, 220, 90));
}
} // namespace

void CatchingSystem::CollectRender(const GameContext& ctx, RenderList& out)
{
    if (!ctx.player || !ctx.world) return;
    const float tm = ctx.time;
    auto& boxes = out.boxes;

    // ---- dark fish shadows circling under the surface ----
    for (const FishShadow& s : m_shadows)
    {
        if (s.grow <= 0.02f) continue;
        const float a = s.phase;
        const Vec3 p(s.anchor.x + std::cos(a) * s.radius, s.surfY - 0.55f + std::sin(a * 2.0f) * 0.05f, s.anchor.z + std::sin(a) * s.radius);
        const float sgn = s.speed < 0.0f ? -1.0f : 1.0f;
        const float yaw = std::atan2(-std::sin(a) * sgn, std::cos(a) * sgn);
        const float k = s.scale * EaseOutCubic(s.grow);
        const Mat34 root = Mat34::Translate(p) * Mat34::RotateY(yaw);
        const uint32_t col = RGBA8(10, 28, 42);
        const uint8_t fl = BOX_UNLIT | BOX_NO_SHADOW;
        PushBox(boxes, root, {0, 0, 0}, {0.2f * k, 0.07f * k, 0.36f * k}, col, fl).pixelDensity = 0.0f;
        PushBox(boxes, root, {0, 0, 0.24f * k}, {0.14f * k, 0.06f * k, 0.16f * k}, col, fl).pixelDensity = 0.0f;
        PushBox(boxes, root, {0, 0, -0.22f * k}, {0.1f * k, 0.05f * k, 0.16f * k}, col, fl).pixelDensity = 0.0f;
        const Mat34 tail = root * Mat34::Translate({0, 0, -0.3f * k}) * Mat34::RotateY(std::sin(tm * 7.0f + s.phase * 3.0f) * 0.55f);
        PushBox(boxes, tail, {0, 0, -0.07f * k}, {0.22f * k, 0.04f * k, 0.12f * k}, col, fl).pixelDensity = 0.0f;
    }

    // ---- ripples ----
    for (const Ripple& r : m_ripples)
    {
        const float u = r.age / r.life;
        const float rad = r.maxR * EaseOutCubic(u);
        const float th = r.width * (1.0f - u);
        if (th < 0.004f) continue;
        PushRing(boxes, Vec3(r.c.x, r.c.y + 0.03f, r.c.z), std::max(0.08f, rad), th, RGBA8(226, 244, 255));
    }

    // ---- aiming preview while charging ----
    const Vec3 tip = RodTip(ctx);
    if (m_state == FState::Charging && m_holdingRod)
    {
        Vec3 p = tip, v = LaunchVelocity(ctx.player->LookDir(), std::max(0.12f, m_power));
        const float step = 0.045f;
        int dots = 0;
        for (int i = 0; i < 70; ++i)
        {
            v.y -= 17.0f * step;
            v = v * (1.0f - 0.12f * step);
            p += v * step;
            float surf = -1.0f;
            bool lava = false;
            if (Probe(*ctx.world, p, surf, lava))
            {
                if (surf > 0.0f)
                {
                    const float pr = 0.55f + 0.1f * std::sin(tm * 6.0f);
                    PushRing(boxes, Vec3(p.x, surf + 0.03f, p.z), pr, 0.03f, lava ? RGBA8(255, 170, 60) : RGBA8(255, 255, 255));
                    PushRing(boxes, Vec3(p.x, surf + 0.03f, p.z), pr * 0.5f, 0.025f, lava ? RGBA8(255, 170, 60) : RGBA8(255, 255, 255));
                }
                break;
            }
            if (i % 3 == 2 && i > 3)
            {
                const float sz = 0.045f + 0.012f * std::sin(tm * 8.0f + static_cast<float>(dots));
                PushBox(boxes, Mat34::Translate(p), {0, 0, 0}, {sz, sz, sz}, RGBA8(255, 252, 235), BOX_UNLIT | BOX_NO_SHADOW).pixelDensity = 0.0f;
                ++dots;
            }
        }
    }

    // ---- line + bobber ----
    const bool showLine = m_holdingRod && (m_state == FState::Flight || m_state == FState::Floating || m_state == FState::Bite ||
                                           m_state == FState::Reeling || m_state == FState::Retract);
    if (showLine)
    {
        Vec3 bp = m_bobber;
        float sag = 0.0f, minY = -1e9f, tilt = 0.0f;
        float spin = tm * 0.6f;
        switch (m_state)
        {
        case FState::Flight:
            sag = 0.03f * Length(bp - tip);
            spin = tm * 9.0f;
            break;
        case FState::Floating:
        {
            float dip = 0.0f;
            if (m_nibbleT >= 0.0f) dip = 0.1f * std::sin(Saturate(m_nibbleT / 0.5f) * 3.14159f) * (1.0f + 0.4f * std::sin(m_nibbleT * 40.0f));
            bp = Vec3(m_origin.x + std::sin(tm * 0.7f) * 0.04f, m_surfY + 0.02f + std::sin(tm * 2.1f) * 0.018f - dip, m_origin.z + std::cos(tm * 0.6f) * 0.04f);
            sag = std::min(1.1f, 0.06f * Length(bp - tip) + 0.1f);
            minY = m_surfY + 0.06f;
            tilt = std::sin(tm * 1.7f) * 0.1f;
            break;
        }
        case FState::Bite:
        {
            const float k = EaseOutCubic(m_t / 0.12f);
            bp = Vec3(m_origin.x + std::sin(tm * 31.0f) * 0.035f, m_surfY - 0.2f * k + std::sin(tm * 17.0f) * 0.02f, m_origin.z + std::cos(tm * 27.0f) * 0.035f);
            sag = 0.02f * Length(bp - tip);
            minY = m_surfY + 0.04f;
            tilt = std::sin(tm * 25.0f) * 0.3f;
            break;
        }
        case FState::Reeling:
        {
            const float prog = m_reel ? m_reel->progress : 0.3f;
            const float diff = m_reel ? m_reel->difficulty : 0.4f;
            const Vec3 pf = ctx.player->Position();
            bp = Vec3(Lerp(m_origin.x, pf.x, 0.42f * prog), m_surfY - 0.04f, Lerp(m_origin.z, pf.z, 0.42f * prog));
            bp.x += std::sin(tm * 23.0f) * 0.07f * (0.4f + diff);
            bp.z += std::cos(tm * 19.0f) * 0.07f * (0.4f + diff);
            sag = 0.01f * Length(bp - tip);
            minY = m_surfY + 0.04f;
            tilt = std::sin(tm * 21.0f) * 0.4f;
            break;
        }
        case FState::Retract:
        {
            const float u = EaseInCubic(std::max(0.0f, m_t) / 0.4f);
            bp = Lerp(m_retractFrom, tip, u);
            if (m_t < 0.0f) bp.y += 0.0f;
            sag = 0.05f * (1.0f - u) * Length(bp - tip);
            spin = tm * 12.0f;
            break;
        }
        default: break;
        }
        if (m_state != FState::Retract || m_t < 0.36f)
        {
            PushLine(boxes, tip, bp, sag, minY, 0.02f);
            PushBobber(boxes, bp, spin, tilt);
        }
        if (m_state == FState::Bite)
        {
            // the "!" that pops up over the bobber
            const float k = EaseOutBack(m_t / 0.18f);
            const float bounce = 0.05f * std::sin(tm * 14.0f);
            const Vec3 mp = bp + Vec3(0.0f, 0.62f + bounce, 0.0f);
            const Mat34 r = Mat34::Translate(mp) * Mat34::RotateY(ctx.player->Yaw()) * Mat34::Scale({k, k, k});
            const uint8_t fl = BOX_EMISSIVE | BOX_NO_SHADOW;
            PushBox(boxes, r, {0, 0.1f, 0}, {0.13f, 0.27f, 0.13f}, RGBA8(110, 24, 20), fl).emissive = 120;
            PushBox(boxes, r, {0, -0.12f, 0}, {0.13f, 0.12f, 0.13f}, RGBA8(110, 24, 20), fl).emissive = 120;
            PushBox(boxes, r, {0, 0.1f, -0.01f}, {0.09f, 0.23f, 0.15f}, RGBA8(255, 214, 80), fl).emissive = 230;
            PushBox(boxes, r, {0, -0.12f, -0.01f}, {0.09f, 0.08f, 0.15f}, RGBA8(255, 214, 80), fl).emissive = 230;
            PointLight pl;
            pl.pos[0] = mp.x, pl.pos[1] = mp.y, pl.pos[2] = mp.z;
            pl.radius = 3.0f;
            pl.color[0] = 1.0f, pl.color[1] = 0.75f, pl.color[2] = 0.3f;
            out.lights.push_back(pl);
        }
    }

    // ---- the catch leaping out of the water ----
    if (m_state == FState::Leap)
    {
        int n = 0;
        const FishDef* t = FishTable(n);
        const FishDef& f = t[std::min(m_fish, n - 1)];
        const float u = Saturate(m_t / 0.85f);
        const Vec3 pp = ctx.player->Position() + Vec3(0.0f, 1.0f, 0.0f);
        const Vec3 pos = Lerp(m_leapFrom, pp, EaseInOut(u)) + Vec3(0.0f, 1.8f * 4.0f * u * (1.0f - u), 0.0f);
        const Vec3 pn = Lerp(m_leapFrom, pp, EaseInOut(std::min(1.0f, u + 0.03f))) + Vec3(0.0f, 1.8f * 4.0f * (u + 0.03f) * (1.0f - u - 0.03f), 0.0f);
        const Vec3 d = pn - pos;
        const float yaw = std::atan2(d.x, d.z);
        const float pitch = -std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z) + 1e-4f);
        const float len = Lerp(0.38f, 1.05f, Saturate(m_size / 140.0f));
        const Mat34 root = Mat34::Translate(pos) * Mat34::RotateY(yaw) * Mat34::RotateX(pitch) * Mat34::RotateZ(std::sin(tm * 14.0f) * 0.25f);
        PushFishModel(boxes, f, root, len, tm * 16.0f, BOX_NONE);
        if (f.glow)
        {
            PointLight pl;
            pl.pos[0] = pos.x, pl.pos[1] = pos.y, pl.pos[2] = pos.z;
            pl.radius = 4.0f;
            pl.color[0] = static_cast<float>(f.accent & 255u) / 255.0f, pl.color[1] = static_cast<float>((f.accent >> 8) & 255u) / 255.0f,
            pl.color[2] = static_cast<float>((f.accent >> 16) & 255u) / 255.0f;
            out.lights.push_back(pl);
        }
    }
}

void CatchingSystem::DrawHud(const GameContext& ctx, UiDrawList& ui)
{
    using namespace UiTheme;
    UiPainter p;
    p.Begin(&ui, ctx.screenW, ctx.screenH);
    DrawCatchCards(p, ctx.time);
    if (!m_holdingRod) return;
    const float W = p.Width(), H = p.Height();
    auto pill = [&](const std::string& s, float y, float scale, uint32_t col, float alpha) {
        const float w = p.TextW(s, scale) + 22.0f;
        const UiRect r{std::floor(W * 0.5f - w * 0.5f), std::floor(y), w, 8.0f * scale + 10.0f};
        p.Shadow(r, 8, 5, UiColor::Alpha(shadow, alpha), 2);
        p.Rect(r, UiColor::Alpha(plate, alpha), 8, UiColor::Alpha(plateLine, alpha), 1, UiColor::Alpha(plateBottom, alpha));
        p.TextIn(r, s, scale, UiColor::Alpha(col, alpha), 1, UiColor::Alpha(textShadow, alpha));
    };
    const float tm = ctx.time;
    switch (m_state)
    {
    case FState::Idle:
        if (m_hintT <= 0.0f && !m_shadows.empty())
            pill("Hold click to cast", H * 0.66f, 1.0f, textLight, 0.7f + 0.3f * std::sin(tm * 3.0f));
        break;
    case FState::Charging:
    {
        const UiRect bar{std::floor(W * 0.5f - 52.0f), H - 82.0f, 104.0f, 12.0f};
        p.Plate(bar.Inset(-4.0f), 9.0f);
        const uint32_t top = UiColor::Mix(leaf, coral, m_power), bot = UiColor::Shade(top, 0.78f);
        p.Bar(bar, m_power, top, bot);
        const std::string s = m_power > 0.92f ? "Release to cast!" : "Release to cast";
        p.TextIn({bar.x - 20.0f, bar.y - 16.0f, bar.w + 40.0f, 10.0f}, s, 1.0f, m_power > 0.92f ? textGold : textLight, 1, textShadow);
        break;
    }
    case FState::Floating:
    {
        const int dots = static_cast<int>(tm * 2.0f) % 4;
        std::string s = "Waiting";
        for (int i = 0; i < dots; ++i) s += '.';
        if (m_hintT <= 0.0f) pill(s, H * 0.66f, 1.0f, textLight, 0.55f);
        break;
    }
    case FState::Bite:
    {
        const float k = 1.0f + 0.08f * std::sin(tm * 16.0f);
        pill("! Click to reel !", H * 0.62f - 4.0f * k, 1.5f * k, textGold, 1.0f);
        break;
    }
    default: break;
    }
    if (m_hintT > 0.0f)
    {
        const float a = Saturate(m_hintT / 0.4f);
        pill(m_hint, H * 0.66f, 1.0f, textLight, a);
    }
}

void CatchingSystem::Save(SaveWriter& w) const
{
    w.U32(1);
    w.U32(static_cast<uint32_t>(m_counts.size()));
    for (const auto& kv : m_counts)
    {
        w.Str(kv.first);
        w.I32(kv.second);
        const auto it = m_best.find(kv.first);
        w.F32(it == m_best.end() ? 0.0f : it->second);
    }
}

void CatchingSystem::Load(SaveReader& r, GameContext& ctx)
{
    m_counts.clear();
    m_best.clear();
    Reset(ctx, false);
    if (r.U32() != 1) return;
    const uint32_t n = r.U32();
    for (uint32_t i = 0; i < n && i < 4096 && r.Ok(); ++i)
    {
        const std::string k = r.Str();
        const int c = r.I32();
        const float b = r.F32();
        if (!r.Ok()) break;
        m_counts[k] = c;
        m_best[k] = b;
    }
}

REGISTER_GAME_SYSTEM(CatchingSystem, SYS_ORDER_FISHING);
} // namespace
