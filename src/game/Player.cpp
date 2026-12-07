// First-person player: look, movement, collision, swimming, flying, block interaction.
#include "game/Player.h"

#include <cmath>

#include "game/Particles.h"
#include "world/Chunk.h"
#include "world/World.h"

namespace
{
// Win32 virtual-key codes (avoid including windows.h).
constexpr int KEY_SHIFT = 0x10;
constexpr int KEY_CONTROL = 0x11;
constexpr int KEY_SPACE = 0x20;

constexpr float MOUSE_SENS = 0.0022f;
constexpr float MAX_PITCH = 89.0f * PI / 180.0f;
constexpr float BASE_FOV = 70.0f * PI / 180.0f;
constexpr float SPRINT_FOV_BONUS = 10.0f * PI / 180.0f;

constexpr float HALF_W = 0.3f;     // AABB half width (0.6 wide)
constexpr float HEIGHT = 1.8f;
constexpr float EYE_HEIGHT = 1.62f;
constexpr float EPS = 1e-3f;

constexpr float WALK_SPEED = 4.5f;
constexpr float SPRINT_SPEED = 6.0f;
constexpr float SNEAK_SPEED = 1.6f;
constexpr float SWIM_SPEED = 2.4f;
constexpr float FLY_SPEED = 12.0f;
constexpr float FLY_SPRINT_SPEED = 30.0f;
constexpr float GRAVITY = 28.0f;
constexpr float TERMINAL_VELOCITY = -78.0f;
constexpr float JUMP_VELOCITY = 8.4f;
constexpr float REACH = 6.0f;
constexpr float REPEAT_DELAY = 0.25f;

// Default hotbar (Player.h has no storage for it; there is a single player).
BlockId g_hotbar[9] = {BlockId::Stone,  BlockId::Cobblestone, BlockId::Planks,
                       BlockId::OakLog, BlockId::Glass,       BlockId::Glowstone,
                       BlockId::Sand,   BlockId::Water,       BlockId::OakLeaves};

bool IsSolidAt(const World& world, int x, int y, int z)
{
    if (!world.IsBlockLoaded(x, z)) return true; // unloaded chunks are walls
    if (y < 0) return true;
    return GetBlockInfo(world.GetBlock(x, y, z)).solid;
}

// True if the player AABB with feet at p overlaps any solid block.
bool Collides(const World& world, const Vec3& p)
{
    int x0 = FloorToInt(p.x - HALF_W), x1 = FloorToInt(p.x + HALF_W);
    int y0 = FloorToInt(p.y), y1 = FloorToInt(p.y + HEIGHT);
    int z0 = FloorToInt(p.z - HALF_W), z1 = FloorToInt(p.z + HALF_W);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (IsSolidAt(world, x, y, z)) return true;
    return false;
}

// Moves along one axis (0=x,1=y,2=z); on contact snaps flush against the blocking face.
// Returns true if blocked.
bool MoveAxis(const World& world, Vec3& pos, int axis, float delta)
{
    if (delta == 0.0f) return false;
    float* c = (axis == 0) ? &pos.x : (axis == 1) ? &pos.y : &pos.z;
    float half = (axis == 1) ? 0.0f : HALF_W;       // extent towards -axis
    float top = (axis == 1) ? HEIGHT : HALF_W;      // extent towards +axis
    float old = *c;
    *c = old + delta;
    if (!Collides(world, pos)) return false;
    if (delta > 0.0f)
        *c = std::floor(*c + top) - top - EPS;
    else
        *c = std::floor(*c - half) + 1.0f + half + EPS;
    // Never move backwards relative to the attempted direction (numerical safety).
    if ((delta > 0.0f && *c < old) || (delta < 0.0f && *c > old)) *c = old;
    return true;
}

// Top y (world units) of the water in cell (x,y,z), or -1e9 if the cell has no water.
float WaterTopY(const World& world, int x, int y, int z)
{
    if (world.GetBlock(x, y, z) != BlockId::Water) return -1e9f;
    uint8_t meta = world.GetMeta(x, y, z);
    if (world.GetBlock(x, y + 1, z) == BlockId::Water) return static_cast<float>(y + 1);
    return static_cast<float>(y) + WaterSurfaceHeight(meta);
}

// Approximate flow direction of the water in a cell: towards neighbours with a higher level
// (= further from the source); falling water flows straight down.
Vec3 WaterFlow(const World& world, int x, int y, int z)
{
    uint8_t meta = world.GetMeta(x, y, z);
    if (WaterIsFalling(meta)) return Vec3(0.0f, -1.0f, 0.0f);
    static const int D[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int level = WaterLevel(meta);
    Vec3 f;
    for (const auto& d : D)
    {
        int nx = x + d[0], nz = z + d[1];
        if (world.GetBlock(nx, y, nz) != BlockId::Water) continue;
        uint8_t nm = world.GetMeta(nx, y, nz);
        int nl = WaterIsFalling(nm) ? 0 : WaterLevel(nm);
        float w = static_cast<float>(nl - level);
        f.x += w * d[0];
        f.z += w * d[1];
    }
    return Normalize(f);
}

struct WaterState
{
    bool touching = false; // body overlaps water
    bool swimming = false; // water reaches at least waist height
    float topY = 0.0f;     // highest water surface touching the body
    Vec3 flow;             // summed flow of overlapping cells
};

WaterState QueryWater(const World& world, const Vec3& p)
{
    WaterState s;
    int x0 = FloorToInt(p.x - HALF_W), x1 = FloorToInt(p.x + HALF_W);
    int y0 = FloorToInt(p.y), y1 = FloorToInt(p.y + HEIGHT);
    int z0 = FloorToInt(p.z - HALF_W), z1 = FloorToInt(p.z + HALF_W);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                float top = WaterTopY(world, x, y, z);
                if (top <= p.y + 0.01f) continue;
                if (!s.touching) s.topY = top;
                s.touching = true;
                s.topY = std::max(s.topY, top);
                s.flow += WaterFlow(world, x, y, z);
                if (top >= p.y + 0.7f && static_cast<float>(y) <= p.y + 0.7f) s.swimming = true;
            }
    return s;
}

struct RayHit
{
    bool hit = false;
    int cell[3] = {};
    int normal[3] = {};
};

// Amanatides-Woo voxel traversal. Skips air and water; plants count as targets.
RayHit Raycast(const World& world, const Vec3& origin, const Vec3& dir, float maxDist)
{
    RayHit r;
    int cell[3] = {FloorToInt(origin.x), FloorToInt(origin.y), FloorToInt(origin.z)};
    float o[3] = {origin.x, origin.y, origin.z};
    float d[3] = {dir.x, dir.y, dir.z};
    int step[3];
    float tMax[3], tDelta[3];
    for (int i = 0; i < 3; ++i)
    {
        if (d[i] > 0.0f)
        {
            step[i] = 1;
            tDelta[i] = 1.0f / d[i];
            tMax[i] = (static_cast<float>(cell[i] + 1) - o[i]) / d[i];
        }
        else if (d[i] < 0.0f)
        {
            step[i] = -1;
            tDelta[i] = -1.0f / d[i];
            tMax[i] = (o[i] - static_cast<float>(cell[i])) / -d[i];
        }
        else
        {
            step[i] = 0;
            tDelta[i] = tMax[i] = 1e30f;
        }
    }
    int normal[3] = {0, 0, 0};
    float t = 0.0f;
    for (int iter = 0; iter < 64 && t <= maxDist; ++iter)
    {
        BlockId id = world.GetBlock(cell[0], cell[1], cell[2]);
        if (id != BlockId::Air && id != BlockId::Water)
        {
            r.hit = true;
            for (int i = 0; i < 3; ++i)
            {
                r.cell[i] = cell[i];
                r.normal[i] = normal[i];
            }
            return r;
        }
        int a = (tMax[0] < tMax[1]) ? ((tMax[0] < tMax[2]) ? 0 : 2) : ((tMax[1] < tMax[2]) ? 1 : 2);
        t = tMax[a];
        cell[a] += step[a];
        tMax[a] += tDelta[a];
        normal[0] = normal[1] = normal[2] = 0;
        normal[a] = -step[a];
    }
    return r;
}

float Approach(float cur, float target, float rate, float dt)
{
    return cur + (target - cur) * (1.0f - std::exp(-rate * dt));
}

bool IsTreeOrHazard(BlockId id)
{
    return id == BlockId::OakLeaves || id == BlockId::BirchLeaves || id == BlockId::SpruceLeaves ||
           id == BlockId::Cactus || id == BlockId::Ice;
}

// Finds the standing y (feet) for dry land in column (x,z); false if unsuitable.
bool FindStandY(const World& world, int x, int z, int& outY)
{
    if (!world.IsBlockLoaded(x, z)) return false;
    int y = world.GetSurfaceHeight(x, z);
    if (y < 0) return false;
    while (y > 0)
    {
        BlockId id = world.GetBlock(x, y, z);
        const BlockInfo& bi = GetBlockInfo(id);
        if (bi.solid || id == BlockId::Water) break;
        --y; // air or plant
    }
    BlockId ground = world.GetBlock(x, y, z);
    if (!GetBlockInfo(ground).solid || IsTreeOrHazard(ground) || y < SEA_LEVEL) return false;
    if (IsSolidAt(world, x, y + 1, z) || IsSolidAt(world, x, y + 2, z)) return false;
    outY = y + 1;
    return true;
}
} // namespace

void Player::Spawn(const World& world, int x, int z)
{
    int standY = 0;
    int fx = x, fz = z;
    bool found = false;
    for (int r = 0; r <= 64 && !found; ++r)
    {
        for (int dx = -r; dx <= r && !found; ++dx)
        {
            int step = (std::abs(dx) == r) ? 1 : 2 * r;
            if (step == 0) step = 1;
            for (int dz = -r; dz <= r; dz += step)
            {
                if (FindStandY(world, x + dx, z + dz, standY))
                {
                    fx = x + dx;
                    fz = z + dz;
                    found = true;
                    break;
                }
            }
        }
    }

    m_vel = Vec3();
    m_pitch = -0.1f;
    m_onGround = false;
    m_inWater = false;
    if (found)
    {
        m_pos = Vec3(fx + 0.5f, static_cast<float>(standY) + EPS, fz + 0.5f);
        m_flying = false;
        // Face towards the lowest terrain / water within ~20 blocks.
        float bestH = 1e9f;
        float bestYaw = 0.0f;
        for (int i = 0; i < 8; ++i)
        {
            float a = static_cast<float>(i) * (PI / 4.0f);
            int sx = fx + static_cast<int>(std::lround(std::sin(a) * 20.0f));
            int sz = fz + static_cast<int>(std::lround(std::cos(a) * 20.0f));
            if (!world.IsBlockLoaded(sx, sz)) continue;
            float h = static_cast<float>(world.GetSurfaceHeight(sx, sz));
            if (h < bestH)
            {
                bestH = h;
                bestYaw = a;
            }
        }
        m_yaw = bestYaw;
    }
    else
    {
        int h = world.GetSurfaceHeight(x, z);
        m_pos = Vec3(x + 0.5f, static_cast<float>(std::max(h, SEA_LEVEL) + 20), z + 0.5f);
        m_flying = true;
    }
}

void Player::SetPose(const Vec3& feet, float yaw, float pitch, bool flying)
{
    m_pos = feet;
    m_yaw = yaw;
    m_pitch = Clamp(pitch, -MAX_PITCH, MAX_PITCH);
    m_flying = flying;
    m_vel = Vec3();
}

void Player::PushEvent(PlayerEventType type, BlockId block, const Vec3& pos, float strength)
{
    PlayerEvent& e = m_events[m_eventCount % EVENT_RING];
    e.type = type;
    e.block = block;
    e.pos = pos;
    e.strength = strength;
    ++m_eventCount;
}

int Player::CopyEventsSince(uint32_t& cursor, PlayerEvent* out, int maxCount) const
{
    if (m_eventCount - cursor > static_cast<uint32_t>(EVENT_RING)) cursor = m_eventCount - EVENT_RING;
    int n = 0;
    while (cursor != m_eventCount && n < maxCount)
        out[n++] = m_events[cursor++ % EVENT_RING];
    return n;
}

BlockId Player::HeldBlock() const { return g_hotbar[m_slot]; }
BlockId Player::HotbarBlock(int slot) const { return g_hotbar[(slot % 9 + 9) % 9]; }

Vec3 Player::EyePosition() const
{
    Vec3 eye = m_pos + Vec3(0.0f, EYE_HEIGHT, 0.0f);
    if (m_bobAmount > 0.001f)
    {
        Vec3 right(std::cos(m_yaw), 0.0f, -std::sin(m_yaw));
        eye.y += std::sin(m_bobPhase * 2.0f) * 0.035f * m_bobAmount;
        eye += right * (std::cos(m_bobPhase) * 0.04f * m_bobAmount);
    }
    eye.y -= m_landDip;
    return eye;
}

bool Player::IsEyeUnderwater(const World& world) const
{
    Vec3 eye = m_pos + Vec3(0.0f, EYE_HEIGHT, 0.0f);
    int x = FloorToInt(eye.x), y = FloorToInt(eye.y), z = FloorToInt(eye.z);
    return eye.y < WaterTopY(world, x, y, z);
}

void Player::Update(World& world, ParticleSystem& particles, const InputState& input, float dt)
{
    dt = Clamp(dt, 0.0f, 0.25f);
    m_time += dt;

    // ---- Look ----
    if (input.captured)
    {
        m_yaw += input.mouseDX * MOUSE_SENS;
        m_pitch = Clamp(m_pitch - input.mouseDY * MOUSE_SENS, -MAX_PITCH, MAX_PITCH);
        if (m_yaw > PI) m_yaw -= 2.0f * PI;
        if (m_yaw < -PI) m_yaw += 2.0f * PI;
    }

    // ---- Hotbar ----
    for (int i = 0; i < 9; ++i)
        if (input.keyPressed['1' + i]) m_slot = i;
    if (input.wheelSteps != 0) m_slot = FloorMod(m_slot - input.wheelSteps, 9);

    // ---- Fly toggle: F, or double-tap space ----
    if (input.keyPressed['F']) m_flying = !m_flying;
    if (input.keyPressed[KEY_SPACE])
    {
        if (m_time - m_lastJumpPress < 0.3f)
        {
            m_flying = !m_flying;
            m_lastJumpPress = -10.0f;
        }
        else
            m_lastJumpPress = m_time;
    }

    // ---- Wish direction ----
    bool sneak = input.keyDown[KEY_SHIFT];
    bool space = input.keyDown[KEY_SPACE];
    float fwd = (input.keyDown['W'] ? 1.0f : 0.0f) - (input.keyDown['S'] ? 1.0f : 0.0f);
    float strafe = (input.keyDown['D'] ? 1.0f : 0.0f) - (input.keyDown['A'] ? 1.0f : 0.0f);
    float sy = std::sin(m_yaw), cy = std::cos(m_yaw);
    Vec3 wish(sy * fwd + cy * strafe, 0.0f, cy * fwd - sy * strafe);
    bool moving = (fwd != 0.0f || strafe != 0.0f);
    if (moving) wish = Normalize(wish);
    m_sprinting = input.keyDown[KEY_CONTROL] && moving && (!sneak || m_flying);

    // ---- Physics (skipped while our own column hasn't streamed in) ----
    const float vyStart = m_vel.y; // falling speed going into this frame (for landing sounds)
    bool columnLoaded = world.IsBlockLoaded(FloorToInt(m_pos.x), FloorToInt(m_pos.z));
    if (!columnLoaded)
    {
        m_vel = Vec3();
    }
    else
    {
        float speedNow = Length(m_vel);
        int steps = static_cast<int>(std::ceil(std::max(dt / 0.025f, speedNow * dt / 0.35f)));
        steps = std::max(1, std::min(steps, 40));
        float h = dt / static_cast<float>(steps);
        bool blockedH = false;

        for (int s = 0; s < steps; ++s)
        {
            WaterState ws = QueryWater(world, m_pos);
            bool swimming = ws.swimming && !m_flying;

            if (m_flying)
            {
                float speed = m_sprinting ? FLY_SPRINT_SPEED : FLY_SPEED;
                float vy = (space ? 1.0f : 0.0f) - (sneak ? 1.0f : 0.0f);
                m_vel.x = Approach(m_vel.x, wish.x * speed, 9.0f, h);
                m_vel.z = Approach(m_vel.z, wish.z * speed, 9.0f, h);
                m_vel.y = Approach(m_vel.y, vy * speed * 0.7f, 9.0f, h);
            }
            else
            {
                float speed = swimming ? SWIM_SPEED : sneak ? SNEAK_SPEED : m_sprinting ? SPRINT_SPEED : WALK_SPEED;
                float rate;
                if (m_onGround) rate = 11.0f;
                else if (swimming) rate = 3.5f;
                else rate = moving ? 4.0f : 0.4f; // limited air control, momentum is kept
                m_vel.x = Approach(m_vel.x, wish.x * speed, rate, h);
                m_vel.z = Approach(m_vel.z, wish.z * speed, rate, h);

                if (swimming)
                {
                    m_vel.y -= 6.0f * h;                 // reduced gravity
                    m_vel.y *= std::exp(-2.5f * h);      // drag -> gentle sinking
                    if (space) m_vel.y = Approach(m_vel.y, 4.0f, 6.0f, h);
                    else if (sneak) m_vel.y = Approach(m_vel.y, -3.5f, 5.0f, h);
                    // Climb out of the water onto a ledge.
                    if (space && blockedH && ws.topY < m_pos.y + 1.5f) m_vel.y = std::max(m_vel.y, 7.0f);
                }
                else
                {
                    m_vel.y = std::max(m_vel.y - GRAVITY * h, TERMINAL_VELOCITY);
                    if (ws.touching) m_vel.y *= std::exp(-1.5f * h); // wading
                    if (space && m_onGround) // held space re-jumps like Minecraft
                    {
                        m_vel.y = JUMP_VELOCITY;
                        m_onGround = false;
                    }
                }
                if (ws.touching)
                {
                    // Flowing water pushes the body; falling water pushes down.
                    Vec3 fl = Normalize(Vec3(ws.flow.x, 0.0f, ws.flow.z));
                    m_vel.x += fl.x * 9.0f * h;
                    m_vel.z += fl.z * 9.0f * h;
                    if (ws.flow.y < -0.5f) m_vel.y -= 16.0f * h;
                }
            }

            // Splash on entering water at speed.
            if (ws.touching && !m_inWater && !m_flying && m_vel.y < -3.0f)
            {
                particles.SpawnSplash(Vec3(m_pos.x, ws.topY, m_pos.z), Saturate(-m_vel.y / 14.0f));
                PushEvent(PlayerEventType::Splash, BlockId::Water, Vec3(m_pos.x, ws.topY, m_pos.z),
                          Saturate(-m_vel.y / 14.0f));
            }
            m_inWater = ws.touching;

            // ---- Collision: Y, then X, then Z ----
            bool hitY = MoveAxis(world, m_pos, 1, m_vel.y * h);
            if (hitY)
            {
                if (m_vel.y < 0.0f) m_onGround = true;
                m_vel.y = 0.0f;
            }
            else
                m_onGround = false;

            blockedH = false;
            bool wasGround = m_onGround;
            bool edgeGuard = sneak && wasGround && !m_flying;
            for (int axis = 0; axis < 3; axis += 2)
            {
                float* c = (axis == 0) ? &m_pos.x : &m_pos.z;
                float* v = (axis == 0) ? &m_vel.x : &m_vel.z;
                float before = *c;
                if (MoveAxis(world, m_pos, axis, *v * h))
                {
                    *v = 0.0f;
                    blockedH = true;
                }
                else if (edgeGuard && !Collides(world, Vec3(m_pos.x, m_pos.y - 0.05f, m_pos.z)))
                {
                    *c = before; // sneaking: don't walk off edges
                    *v = 0.0f;
                }
            }
        }
    }

    // ---- FOV / bobbing ----
    float hspeed = std::sqrt(m_vel.x * m_vel.x + m_vel.z * m_vel.z);
    float fovTarget = BASE_FOV + ((m_sprinting && hspeed > 1.0f) ? SPRINT_FOV_BONUS : 0.0f);
    m_fov = Approach(m_fov, fovTarget, fovTarget > m_fov ? 5.0f : 3.5f, dt); // eases in faster than out

    bool bobbing = m_onGround && !m_flying && !m_inWater && hspeed > 0.5f;
    m_bobAmount = Approach(m_bobAmount, bobbing ? Saturate(hspeed / 4.5f) : 0.0f, 10.0f, dt);
    if (bobbing) m_bobPhase += hspeed * dt * 2.2f;
    if (m_bobPhase > 2000.0f * PI) m_bobPhase -= 2000.0f * PI;

    // ---- Sound events: footsteps, landing ----
    if (columnLoaded)
    {
        bool grounded = m_onGround && !m_flying;
        if (grounded && !m_prevOnGround && vyStart < -4.5f)
        {
            float s = Saturate((-vyStart - 4.5f) / 16.0f);
            m_landDip = std::max(m_landDip, 0.05f + 0.16f * s);
            PushEvent(PlayerEventType::Land, BlockId::Air, m_pos, 0.25f + 0.75f * s);
        }
        bool wading = m_inWater && !m_flying && hspeed > 0.4f;
        if ((grounded && !m_inWater && hspeed > 0.5f) || wading)
        {
            m_stepAccum += hspeed * dt;
            float stride = wading ? 1.3f : sneak ? 2.0f : m_sprinting ? 1.9f : 1.6f;
            if (m_stepAccum >= stride)
            {
                m_stepAccum -= stride;
                BlockId under = wading ? BlockId::Water
                                       : world.GetBlock(FloorToInt(m_pos.x), FloorToInt(m_pos.y - 0.2f), FloorToInt(m_pos.z));
                PushEvent(PlayerEventType::Footstep, under, m_pos, sneak ? 0.5f : m_sprinting ? 1.0f : 0.8f);
            }
        }
        else if (hspeed <= 0.5f)
            m_stepAccum = 0.5f * 1.6f; // first step after standing still comes a little sooner
        m_prevOnGround = grounded;
    }
    m_landDip = Approach(m_landDip, 0.0f, 7.0f, dt);

    // ---- Targeting ----
    Vec3 eye = EyePosition();
    Vec3 look = ForwardFromYawPitch(m_yaw, m_pitch);
    RayHit hit = Raycast(world, eye, look, REACH);
    m_hasTarget = hit.hit;
    if (hit.hit)
        for (int i = 0; i < 3; ++i)
        {
            m_target[i] = hit.cell[i];
            m_targetNormal[i] = hit.normal[i];
        }

    // ---- Interaction ----
    m_breakCooldown = std::max(0.0f, m_breakCooldown - dt);
    m_placeCooldown = std::max(0.0f, m_placeCooldown - dt);
    if (!input.captured || !hit.hit) return;

    int tx = hit.cell[0], ty = hit.cell[1], tz = hit.cell[2];
    BlockId targetId = world.GetBlock(tx, ty, tz);

    if (input.mousePressed[0] || (input.mouseDown[0] && m_breakCooldown <= 0.0f))
    {
        if (targetId != BlockId::Bedrock)
        {
            world.SetBlock(tx, ty, tz, BlockId::Air);
            particles.SpawnBlockBreak(tx, ty, tz, targetId);
            PushEvent(PlayerEventType::Break, targetId, Vec3(tx + 0.5f, ty + 0.5f, tz + 0.5f), 1.0f);
        }
        m_breakCooldown = REPEAT_DELAY;
        return; // the target changed; wait for the next frame's raycast
    }

    if (input.mousePressed[2])
    {
        if (targetId != BlockId::Bedrock) g_hotbar[m_slot] = targetId;
        return;
    }

    if (input.mousePressed[1] || (input.mouseDown[1] && m_placeCooldown <= 0.0f))
    {
        m_placeCooldown = REPEAT_DELAY;
        bool hasNormal = hit.normal[0] || hit.normal[1] || hit.normal[2];
        int px = tx + hit.normal[0], py = ty + hit.normal[1], pz = tz + hit.normal[2];
        BlockId held = HeldBlock();
        if (!hasNormal || py < 0 || py >= CHUNK_HEIGHT || !world.IsBlockLoaded(px, pz)) return;
        BlockId cur = world.GetBlock(px, py, pz);
        RenderType rt = GetBlockInfo(cur).render;
        if (cur != BlockId::Air && cur != BlockId::Water && rt != RenderType::Cross) return;
        if (GetBlockInfo(held).solid)
        {
            // Must not intersect the player's AABB.
            bool overlap = m_pos.x - HALF_W < px + 1 && m_pos.x + HALF_W > px &&
                           m_pos.y < py + 1 && m_pos.y + HEIGHT > py &&
                           m_pos.z - HALF_W < pz + 1 && m_pos.z + HALF_W > pz;
            if (overlap) return;
        }
        world.SetBlock(px, py, pz, held, 0); // water is placed as a source (meta 0)
        PushEvent(PlayerEventType::Place, held, Vec3(px + 0.5f, py + 0.5f, pz + 0.5f), 1.0f);
    }
}
