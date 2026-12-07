#include "game/Weather.h"

#include <algorithm>
#include <cmath>

namespace
{
float TargetRain(WeatherKind k) { return k == WeatherKind::Clear ? 0.0f : k == WeatherKind::Rain ? 0.7f : 1.0f; }
float TargetCloud(WeatherKind k) { return k == WeatherKind::Clear ? 0.3f : k == WeatherKind::Rain ? 0.8f : 0.97f; }

float Approach(float v, float target, float maxStep)
{
    if (v < target) return std::min(v + maxStep, target);
    return std::max(v - maxStep, target);
}
} // namespace

Weather::Weather(uint32_t seed) : m_rng(seed * 2654435761u + 12345u)
{
    m_changeTimer = 180.0f + 300.0f * Random01();
}

float Weather::Random01()
{
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0xFFFFFF) / 16777216.0f;
}

const char* Weather::Name() const
{
    switch (m_kind)
    {
    case WeatherKind::Rain: return "Rain";
    case WeatherKind::Storm: return "Storm";
    default: return "Clear";
    }
}

void Weather::Set(WeatherKind kind, bool instant)
{
    m_kind = kind;
    m_changeTimer = 180.0f + 300.0f * Random01();
    m_lightningTimer = 2.0f + 4.0f * Random01();
    if (instant)
    {
        m_rain = TargetRain(kind);
        m_cloud = TargetCloud(kind);
        m_wetness = kind == WeatherKind::Clear ? 0.0f : 0.85f;
    }
}

void Weather::Cycle()
{
    Set(m_kind == WeatherKind::Clear ? WeatherKind::Rain
        : m_kind == WeatherKind::Rain ? WeatherKind::Storm
                                      : WeatherKind::Clear,
        false);
}

void Weather::Update(float dt)
{
    // Automatic changes.
    m_changeTimer -= dt;
    if (m_changeTimer <= 0.0f)
    {
        float r = Random01();
        Set(r < 0.60f ? WeatherKind::Clear : r < 0.88f ? WeatherKind::Rain : WeatherKind::Storm, false);
    }

    // Clouds gather before the rain starts and linger after it stops.
    const float targetCloud = TargetCloud(m_kind);
    m_cloud = Approach(m_cloud, targetCloud, dt / 30.0f);
    const float targetRain = TargetRain(m_kind);
    const bool cloudsReady = targetRain <= m_rain || m_cloud > 0.6f;
    if (cloudsReady) m_rain = Approach(m_rain, targetRain, dt / 20.0f);

    // Wetness soaks in with rain and dries slowly.
    if (m_rain > 0.05f) m_wetness = std::min(1.0f, m_wetness + m_rain * dt / 40.0f);
    else m_wetness = std::max(0.0f, m_wetness - dt / 150.0f);

    // Lightning: fast-decaying flashes, sometimes a quick double flash.
    m_lightning *= std::exp(-dt * 9.0f);
    if (m_lightning < 0.002f) m_lightning = 0.0f;
    if (m_secondFlash >= 0.0f)
    {
        m_secondFlash -= dt;
        if (m_secondFlash < 0.0f) m_lightning = std::max(m_lightning, 0.8f);
    }
    if (m_kind == WeatherKind::Storm && m_rain > 0.6f)
    {
        m_lightningTimer -= dt;
        if (m_lightningTimer <= 0.0f)
        {
            m_lightning = 1.0f;
            m_lightningTimer = 4.0f + 11.0f * Random01();
            if (Random01() < 0.4f) m_secondFlash = 0.12f + 0.1f * Random01();
        }
    }
}
