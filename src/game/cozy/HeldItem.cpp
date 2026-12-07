#include "game/cozy/HeldItem.h"

#include <cmath>
#include <unordered_map>
#include <vector>

#include "game/Rig.h"
#include "render/TextureGen.h"
#include "world/Block.h"

namespace Cozy
{
namespace
{
constexpr float PIXEL = 0.026f; // metres per sprite pixel
constexpr int SPRITE = 16;

struct SpriteBox
{
    float x, y, w; // pixel coordinates (top-left origin), horizontal run of w pixels
    uint32_t color;
    bool bright;
};

struct SpriteModel
{
    std::vector<SpriteBox> boxes;
    float gripX = 8, gripY = 10; // sprite pixel held by the hand
    float rotZ = 0.0f;           // orientation in the view plane
    float tiltX = 0.0f, tiltY = 0.0f;
    float glow[3] = {0, 0, 0};   // light colour for glowing items
    bool diagonal = false;
};

SpriteModel BuildSprite(const ItemDef& def)
{
    SpriteModel m;
    uint32_t px[SPRITE * SPRITE] = {};
    def.paintIcon(px, SPRITE);
    double sum[3] = {};
    int nb = 0;
    for (int y = 0; y < SPRITE; ++y)
    {
        int x = 0;
        while (x < SPRITE)
        {
            const uint32_t c = px[y * SPRITE + x];
            if ((c >> 24) < 128)
            {
                ++x;
                continue;
            }
            int run = 1;
            while (x + run < SPRITE && px[y * SPRITE + x + run] == c) ++run;
            const float r = static_cast<float>(c & 255) / 255.0f, g = static_cast<float>((c >> 8) & 255) / 255.0f,
                        b = static_cast<float>((c >> 16) & 255) / 255.0f;
            const bool bright = (r + g + b) > 1.9f || (std::max(r, std::max(g, b)) > 0.85f && std::min(r, std::min(g, b)) < 0.55f);
            m.boxes.push_back({static_cast<float>(x), static_cast<float>(y), static_cast<float>(run), c, bright});
            if (bright)
            {
                sum[0] += r, sum[1] += g, sum[2] += b;
                ++nb;
            }
            x += run;
        }
    }
    if (nb > 0)
        for (int i = 0; i < 3; ++i) m.glow[i] = static_cast<float>(sum[i] / nb);

    switch (def.tool)
    {
    case ToolType::Pickaxe:
    case ToolType::Axe:
    case ToolType::Shovel:
    case ToolType::Hoe:
    case ToolType::Sword:
    case ToolType::FishingRod:
    case ToolType::BugNet:
        m.diagonal = true;
        m.gripX = 2.9f, m.gripY = 13.1f;
        m.rotZ = 1.5708f + 0.1f;
        m.tiltX = 0.38f, m.tiltY = 0.32f;
        break;
    case ToolType::WateringCan:
        m.gripX = 5.5f, m.gripY = 9.5f;
        m.rotZ = -0.1f;
        m.tiltX = 0.2f, m.tiltY = -0.45f;
        break;
    case ToolType::Bow:
        m.gripX = 5.0f, m.gripY = 8.0f;
        m.rotZ = 0.0f;
        m.tiltX = 0.0f, m.tiltY = 0.5f;
        break;
    default:
        m.gripX = 8.0f, m.gripY = 11.5f;
        m.rotZ = 0.12f;
        m.tiltX = 0.25f, m.tiltY = -0.25f;
        break;
    }
    return m;
}

const SpriteModel& GetSprite(ItemId id)
{
    static std::unordered_map<ItemId, SpriteModel> cache;
    auto it = cache.find(id);
    if (it == cache.end()) it = cache.emplace(id, BuildSprite(Items::Get(id))).first;
    return it->second;
}

// Smooth interpolation through (t, value) keyframes.
float Keys(float t, const float (*k)[2], int n)
{
    if (t <= k[0][0]) return k[0][1];
    for (int i = 0; i + 1 < n; ++i)
        if (t <= k[i + 1][0])
        {
            float u = (t - k[i][0]) / (k[i + 1][0] - k[i][0]);
            u = u * u * (3.0f - 2.0f * u);
            return k[i][1] + (k[i + 1][1] - k[i][1]) * u;
        }
    return k[n - 1][1];
}

struct ArmAnim
{
    float rotX = 0, rotZ = 0;
    Vec3 off;
};

ArmAnim AnimateSwing(SwingKind kind, float t)
{
    ArmAnim a;
    if (t < 0.0f) return a;
    switch (kind)
    {
    case SwingKind::Chop:
    {
        static const float rx[][2] = {{0.0f, 0.0f}, {0.3f, -0.62f}, {0.5f, 0.72f}, {0.7f, 0.36f}, {1.0f, 0.0f}};
        static const float rz[][2] = {{0.0f, 0.0f}, {0.3f, 0.18f}, {0.5f, -0.22f}, {1.0f, 0.0f}};
        a.rotX = Keys(t, rx, 5);
        a.rotZ = Keys(t, rz, 4);
        a.off = Vec3(-0.03f * std::sin(t * PI), 0.02f * std::sin(t * PI), 0.0f);
        break;
    }
    case SwingKind::Hoe:
    {
        static const float rx[][2] = {{0.0f, 0.0f}, {0.35f, -0.8f}, {0.55f, 0.95f}, {0.75f, 0.5f}, {1.0f, 0.0f}};
        a.rotX = Keys(t, rx, 5);
        a.off = Vec3(0.0f, 0.03f * std::sin(t * PI), 0.04f * std::sin(t * PI));
        break;
    }
    case SwingKind::Pour:
    {
        static const float rz[][2] = {{0.0f, 0.0f}, {0.25f, -0.55f}, {0.8f, -0.6f}, {1.0f, 0.0f}};
        static const float rx[][2] = {{0.0f, 0.0f}, {0.25f, 0.25f}, {0.8f, 0.28f}, {1.0f, 0.0f}};
        a.rotZ = Keys(t, rz, 4);
        a.rotX = Keys(t, rx, 4);
        a.off = Vec3(-0.06f * std::sin(t * PI), 0.04f * std::sin(t * PI), 0.0f);
        break;
    }
    case SwingKind::Eat:
    {
        static const float rx[][2] = {{0.0f, 0.0f}, {0.4f, -0.9f}, {0.6f, -0.95f}, {1.0f, 0.0f}};
        a.rotX = Keys(t, rx, 4);
        a.off = Vec3(-0.12f * std::sin(t * PI), 0.16f * std::sin(t * PI), 0.0f);
        break;
    }
    default:
    {
        static const float rx[][2] = {{0.0f, 0.0f}, {0.4f, 0.22f}, {1.0f, 0.0f}};
        a.rotX = Keys(t, rx, 3);
        a.off = Vec3(0.0f, 0.0f, 0.06f * std::sin(t * PI));
        break;
    }
    }
    return a;
}

constexpr uint32_t SKIN = RGBA8(240, 196, 156), SKIN_SHADE = RGBA8(214, 164, 126), SLEEVE = RGBA8(98, 146, 122),
                   CUFF = RGBA8(236, 226, 196);
} // namespace

void BuildHeldItem(const HeldPose& pose, ItemId item, RenderList& out, const Vec3& eye, float yaw, float pitch)
{
    const ItemDef& def = Items::Get(item);
    const uint8_t viewFlags = BOX_VIEW_SPACE | BOX_NO_SHADOW;

    // Arm group: swings around a shoulder pivot low and to the right of the view.
    const Vec3 shoulder(0.34f, -0.85f, -0.15f);
    const ArmAnim an = AnimateSwing(pose.kind, pose.swing);
    const float equip = pose.equip * pose.equip * (3.0f - 2.0f * pose.equip);
    const float bobX = std::cos(pose.bobPhase) * 0.012f * pose.bobAmp;
    const float bobY = std::fabs(std::sin(pose.bobPhase)) * -0.016f * pose.bobAmp + std::sin(pose.time * 1.7f) * 0.003f;
    const Vec3 base(0.0f + pose.swayX * 0.6f + bobX, -0.42f * (1.0f - equip) + bobY + pose.swayY * 0.6f, 0.0f);
    Mat34 arm = Mat34::Translate(base + an.off) * Mat34::Translate(shoulder) * Mat34::RotateX(an.rotX) *
                Mat34::RotateZ(an.rotZ) * Mat34::Translate(-shoulder);

    const Vec3 grip(0.40f, -0.31f, 0.58f);
    const Mat34 hand = arm * Mat34::Translate(grip);

    // ---- the item ----
    Vec3 glowPos = grip;
    bool glows = false;
    float glowCol[3] = {0, 0, 0};
    if (item != ITEM_NONE)
    {
        if (def.paintIcon)
        {
            const SpriteModel& s = GetSprite(item);
            const Mat34 it = hand * Mat34::RotateY(s.tiltY) * Mat34::RotateX(s.tiltX) * Mat34::RotateZ(s.rotZ);
            const bool glow = (def.flags & ITEMF_GLOWS) != 0;
            for (const SpriteBox& sb : s.boxes)
            {
                const Vec3 center((sb.x + sb.w * 0.5f - s.gripX) * PIXEL, -(sb.y + 0.5f - s.gripY) * PIXEL, 0.0f);
                RenderBox& b = PushBox(out.boxes, it, center, Vec3(sb.w * PIXEL, PIXEL, PIXEL * 1.6f), sb.color, viewFlags);
                b.pixelDensity = 0.0f;
                if (glow && sb.bright)
                {
                    b.flags |= BOX_EMISSIVE;
                    b.emissive = 150;
                }
            }
            if (glow)
            {
                glows = true;
                glowCol[0] = s.glow[0], glowCol[1] = s.glow[1], glowCol[2] = s.glow[2];
                glowPos = grip + Vec3(-0.12f, 0.12f, 0.1f);
            }
        }
        else if (def.iconBlock != BlockId::Air || def.placesBlock != BlockId::Air)
        {
            const BlockId bid = def.placesBlock != BlockId::Air ? def.placesBlock : def.iconBlock;
            const BlockInfo& bi = GetBlockInfo(bid);
            const Mat34 it = hand * Mat34::Translate(Vec3(-0.01f, 0.08f, 0.02f)) * Mat34::RotateX(0.32f) * Mat34::RotateY(0.62f);
            const bool plant = bi.render == RenderType::Cross || bi.render == RenderType::Flat;
            float avg[3];
            GetTextureAverageColor(static_cast<int>(bi.tex[FACE_POS_Z]), avg);
            if (plant)
            {
                // Flat cards cannot show cutout holes: a small tinted tile with the plant colour.
                auto enc = [](float v) { return static_cast<uint32_t>(std::pow(std::min(1.0f, v * 1.15f), 1.0f / 2.2f) * 255.0f); };
                const uint32_t col = enc(avg[0]) | (enc(avg[1]) << 8) | (enc(avg[2]) << 16) | 0xFF000000u;
                RenderBox& b = PushBox(out.boxes, it, Vec3(0, 0.04f, 0), Vec3(0.17f, 0.17f, 0.03f), col, viewFlags);
                b.pixelDensity = 14.0f;
            }
            else
            {
                RenderBox& b = PushBox(out.boxes, it, Vec3(0, 0.05f, 0), Vec3(0.20f, 0.20f, 0.20f), 0xFFFFFFFFu, viewFlags);
                b.texLayer = static_cast<uint16_t>(bi.tex[FACE_POS_Z]);
                b.pixelDensity = 0.0f;
                if (bi.emission > 0)
                {
                    b.flags |= BOX_EMISSIVE;
                    b.emissive = static_cast<uint8_t>(bi.emission * 9);
                    glows = true;
                    glowCol[0] = avg[0] * 1.5f, glowCol[1] = avg[1] * 1.5f, glowCol[2] = avg[2] * 1.5f;
                    glowPos = grip + Vec3(0, 0.1f, 0.1f);
                }
            }
        }
        else
        {
            const Mat34 it = hand * Mat34::Translate(Vec3(0, 0.06f, 0)) * Mat34::RotateX(0.3f) * Mat34::RotateY(-0.3f);
            RenderBox& b = PushBox(out.boxes, it, Vec3(0, 0, 0), Vec3(0.17f, 0.17f, 0.04f), def.iconColor, viewFlags);
            b.pixelDensity = 12.0f;
        }
    }

    // ---- fist and forearm ----
    RenderBox& fist = PushBox(out.boxes, hand, Vec3(0.0f, -0.005f, 0.0f), Vec3(0.085f, 0.09f, 0.10f), SKIN, viewFlags);
    fist.pixelDensity = 10.0f;
    PushBox(out.boxes, hand, Vec3(-0.032f, 0.05f, 0.005f), Vec3(0.035f, 0.05f, 0.04f), SKIN, viewFlags).pixelDensity = 10.0f;
    PushBox(out.boxes, hand, Vec3(0.0f, 0.0f, -0.052f), Vec3(0.082f, 0.085f, 0.014f), SKIN_SHADE, viewFlags).pixelDensity = 10.0f;
    const Mat34 fa = hand * Mat34::RotateX(0.55f) * Mat34::RotateZ(0.33f);
    PushBox(out.boxes, fa, Vec3(0.0f, -0.14f, 0.0f), Vec3(0.088f, 0.20f, 0.088f), SKIN, viewFlags).pixelDensity = 10.0f;
    PushBox(out.boxes, fa, Vec3(0.0f, -0.255f, 0.0f), Vec3(0.12f, 0.035f, 0.12f), CUFF, viewFlags).pixelDensity = 10.0f;
    PushBox(out.boxes, fa, Vec3(0.0f, -0.52f, 0.0f), Vec3(0.125f, 0.50f, 0.125f), SLEEVE, viewFlags).pixelDensity = 8.0f;

    if (glows)
    {
        // The glow follows the arm roughly; transform the view-space position into the world.
        const Vec3 fwd = ForwardFromYawPitch(yaw, pitch);
        const Vec3 right = Normalize(Vec3(std::cos(yaw), 0.0f, -std::sin(yaw)));
        const Vec3 up = Cross(fwd, right);
        const Vec3 gp = arm.Point(glowPos);
        PointLight l;
        const Vec3 wp = eye + right * gp.x + up * gp.y + fwd * gp.z;
        l.pos[0] = wp.x, l.pos[1] = wp.y, l.pos[2] = wp.z;
        l.radius = 5.5f;
        const float pulse = 0.9f + 0.1f * std::sin(pose.time * 3.0f);
        for (int i = 0; i < 3; ++i) l.color[i] = glowCol[i] * 0.9f * pulse;
        l.flicker = 0.0f;
        out.lights.push_back(l);
    }
}
} // namespace Cozy
