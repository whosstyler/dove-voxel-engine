#include "game/Entity.h"

#include <algorithm>

#include "game/GameSystem.h"

void Entity::OnHit(GameContext& ctx, const DamageInfo& dmg)
{
    (void)ctx;
    health -= dmg.amount;
    hitFlash = 1.0f;
    Vec3 away = pos - dmg.from;
    away.y = 0.0f;
    away = Normalize(away);
    vel += away * dmg.knockback + Vec3(0.0f, dmg.knockback * 0.4f, 0.0f);
    if (health <= 0.0f) alive = false;
}

Entity* EntityManager::Add(std::unique_ptr<Entity> e)
{
    if (!e) return nullptr;
    e->id = m_nextId++;
    if (m_nextId == 0) m_nextId = 1;
    m_entities.push_back(std::move(e));
    return m_entities.back().get();
}

Entity* EntityManager::Get(uint32_t id) const
{
    for (const auto& e : m_entities)
        if (e->id == id) return e.get();
    return nullptr;
}

void EntityManager::Update(GameContext& ctx, const Vec3& playerPos, float dt)
{
    // Index loop: Update may Add entities (projectiles, drops); new ones start next frame.
    const size_t n = m_entities.size();
    for (size_t i = 0; i < n; ++i)
    {
        Entity& e = *m_entities[i];
        if (!e.alive) continue;
        Vec3 d = e.pos - playerPos;
        float dist2 = d.x * d.x + d.z * d.z;
        if (!e.persistent && dist2 > e.despawnDistance * e.despawnDistance)
        {
            e.alive = false;
            continue;
        }
        e.sleeping = !e.persistent && dist2 > ACTIVE_RADIUS * ACTIVE_RADIUS;
        if (e.sleeping) continue;
        e.age += dt;
        e.hitFlash = std::max(0.0f, e.hitFlash - dt * 5.0f);
        e.Update(ctx, dt);
    }
    m_entities.erase(std::remove_if(m_entities.begin(), m_entities.end(),
                                    [](const std::unique_ptr<Entity>& e) { return !e->alive; }),
                     m_entities.end());
}

void EntityManager::CollectRender(const GameContext& ctx, const Vec3& eye, const Vec3& forward, float cosHalfFov,
                                  float maxDist, RenderList& out) const
{
    const float sinHalf = std::sqrt(std::max(0.0f, 1.0f - cosHalfFov * cosHalfFov));
    for (const auto& ep : m_entities)
    {
        const Entity& e = *ep;
        if (!e.alive) continue;
        Vec3 c = e.Center();
        Vec3 d = c - eye;
        float dist = Length(d);
        float r = std::max(e.radius, e.height * 0.5f) * 1.5f + 0.5f;
        if (dist - r > maxDist) continue;
        if (dist > r)
        {
            // Sphere vs cone: angle test padded by the sphere's angular radius.
            float along = Dot(d, forward);
            float perp = std::sqrt(std::max(0.0f, dist * dist - along * along));
            if (along * sinHalf - perp * cosHalfFov < -r) continue;
        }
        e.Draw(ctx, out);
    }
}

Entity* EntityManager::Raycast(const Vec3& o, const Vec3& dir, float maxDist, uint32_t kindMask, float* tOut) const
{
    Entity* best = nullptr;
    float bestT = maxDist;
    for (const auto& ep : m_entities)
    {
        Entity& e = *ep;
        if (!e.alive || !(kindMask & KindBit(e.kind))) continue;
        float mn[3] = {e.pos.x - e.radius, e.pos.y, e.pos.z - e.radius};
        float mx[3] = {e.pos.x + e.radius, e.pos.y + e.height, e.pos.z + e.radius};
        float oo[3] = {o.x, o.y, o.z}, dd[3] = {dir.x, dir.y, dir.z};
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a)
        {
            if (std::fabs(dd[a]) < 1e-8f)
            {
                if (oo[a] < mn[a] || oo[a] > mx[a]) hit = false;
                continue;
            }
            float inv = 1.0f / dd[a];
            float ta = (mn[a] - oo[a]) * inv, tb = (mx[a] - oo[a]) * inv;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT)
        {
            bestT = t0;
            best = &e;
        }
    }
    if (best && tOut) *tOut = bestT;
    return best;
}

void EntityManager::Query(const Vec3& center, float radius, std::vector<Entity*>& out, uint32_t kindMask) const
{
    const float r2 = radius * radius;
    for (const auto& ep : m_entities)
    {
        if (!ep->alive || !(kindMask & KindBit(ep->kind))) continue;
        Vec3 d = ep->pos - center;
        if (Dot(d, d) <= r2) out.push_back(ep.get());
    }
}

int EntityManager::CountSpecies(const std::string& species) const
{
    int n = 0;
    for (const auto& ep : m_entities)
        if (ep->alive && ep->species == species) ++n;
    return n;
}

void EntityManager::ForEach(const std::function<void(Entity&)>& fn)
{
    for (size_t i = 0; i < m_entities.size(); ++i)
        if (m_entities[i]->alive) fn(*m_entities[i]);
}

void EntityManager::Clear()
{
    m_entities.clear();
}
