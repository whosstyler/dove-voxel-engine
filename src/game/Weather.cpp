#include "game/Weather.h"

#include <algorithm>
#include <cmath>

namespace
{
struct Targets
{
    float precip, cloud, fog, sand, wind;
};

Targets TargetsOf(WeatherKind k)
{
    switch (k)
    {
    case WeatherKind::Cloudy: return {0.0f, 0.70f, 0.05f, 0.0f, 0.10f};
    case WeatherKind::Rain: return {0.7f, 0.80f, 0.10f, 0.0f, 0.35f};
    case WeatherKind::Storm: return {1.0f, 0.97f, 0.15f, 0.0f, 0.65f};
    case WeatherKind::Snow: return {0.65f, 0.80f, 0.22f, 0.0f, 0.30f};
    case WeatherKind::Fog: return {0.0f, 0.55f, 0.80f, 0.0f, 0.0f};
    case WeatherKind::Sandstorm: return {0.0f, 0.50f, 0.85f, 1.0f, 0.60f};
    default: return {0.0f, 0.30f, 0.0f, 0.0f, 0.0f};
    }
}

float Approach(float v, float target, float maxStep)
{
    if (v < target) return std::min(v + maxStep, target);
    return std::max(v - maxStep, target);
}

bool IsColdRegion(Region r) { return r == Region::Snow || r == Region::SnowyPeaks || r == Region::Taiga; }
bool IsDryRegion(Region r) { return r == Region::Desert || r == Region::Savanna; }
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
    case WeatherKind::Cloudy: return "Cloudy";
    case WeatherKind::Snow: return "Snow";
    case WeatherKind::Fog: return "Fog";
    case WeatherKind::Sandstorm: return "Sandstorm";
    default: return "Clear";
    }
}

void Weather::Change(WeatherKind kind, bool instant, bool manual)
{
    m_kind = kind;
    m_manual = manual;
    // Fair weather lasts longer than the bad kind.
    m_changeTimer = kind == WeatherKind::Clear ? 180.0f + 240.0f * Random01() : 120.0f + 200.0f * Random01();
    m_lightningTimer = 2.0f + 4.0f * Random01();
    if (instant)
    {
        const Targets t = TargetsOf(kind);
        m_rain = t.precip;
        m_cloud = t.cloud;
        m_fog = t.fog;
        m_sand = t.sand;
        m_windy = t.wind;
        m_wetness = t.precip > 0.0f && kind != WeatherKind::Snow ? 0.85f : 0.0f;
    }
}

void Weather::Set(WeatherKind kind, bool instant) { Change(kind, instant, true); }

void Weather::Cycle()
{
    static const WeatherKind ORDER[] = {WeatherKind::Clear, WeatherKind::Cloudy, WeatherKind::Rain, WeatherKind::Storm,
                                        WeatherKind::Snow,  WeatherKind::Fog,    WeatherKind::Sandstorm};
    int i = 0;
    for (int k = 0; k < 7; ++k)
        if (ORDER[k] == m_kind) i = k;
    Change(ORDER[(i + 1) % 7], false, true);
}

void Weather::SetClimate(Region region, float seasonPhase, Dimension dimension)
{
    m_region = region;
    m_seasonPhase = seasonPhase;
    m_dimension = dimension;
    const bool surface = dimension == Dimension::Surface;
    const bool winter = seasonPhase >= 2.9f && seasonPhase < 3.9f;
    m_snowClimate = surface && (IsColdRegion(region) || winter);
    if (m_manual || !surface || region == Region::Caves) return;

    // Weather that cannot happen here turns into its nearest plausible neighbour.
    if (m_kind == WeatherKind::Snow && !m_snowClimate && region != Region::Mountains)
        Change(WeatherKind::Rain, false, false);
    else if (m_kind == WeatherKind::Sandstorm && region != Region::Desert)
        Change(WeatherKind::Cloudy, false, false);
}

WeatherKind Weather::PickNext()
{
    if (m_dimension != Dimension::Surface) return WeatherKind::Clear;
    // weights: Clear, Rain, Storm, Cloudy, Snow, Fog, Sandstorm
    float w[7];
    switch (static_cast<int>(m_seasonPhase + 0.5f) & 3)
    {
    case 0: { const float s[7] = {40, 32, 5, 18, 0, 5, 0}; std::copy(s, s + 7, w); break; }   // spring: showers
    case 1: { const float s[7] = {45, 10, 25, 15, 0, 2, 0}; std::copy(s, s + 7, w); break; }   // summer: storms
    case 2: { const float s[7] = {30, 24, 6, 22, 0, 18, 0}; std::copy(s, s + 7, w); break; }   // autumn: fog and rain
    default: { const float s[7] = {28, 4, 4, 18, 38, 8, 0}; std::copy(s, s + 7, w); break; }  // winter: snow
    }
    switch (m_region)
    {
    case Region::Desert:
        w[1] *= 0.2f, w[2] *= 0.25f, w[5] *= 0.2f, w[4] = 0.0f, w[6] = 16.0f;
        break;
    case Region::Savanna:
        w[1] *= 0.5f, w[2] *= 0.5f, w[5] *= 0.3f, w[4] = 0.0f;
        break;
    case Region::Snow:
    case Region::SnowyPeaks:
    case Region::Taiga:
        w[4] = std::max(w[4], 34.0f), w[1] *= 0.4f, w[2] *= 0.5f, w[5] += 6.0f;
        break;
    case Region::Swamp:
        w[1] *= 1.5f, w[5] *= 2.5f, w[2] *= 1.1f;
        break;
    case Region::Jungle:
    case Region::BambooJungle:
        w[1] *= 1.7f, w[2] *= 1.3f, w[5] *= 1.4f;
        break;
    case Region::Ocean:
    case Region::Beach:
        w[2] *= 1.3f, w[5] *= 1.3f;
        break;
    case Region::Mountains:
        w[5] *= 1.6f;
        if (w[4] == 0.0f) w[4] = 6.0f;
        break;
    default: break;
    }
    float total = 0.0f;
    for (float v : w) total += v;
    float r = Random01() * total;
    static const WeatherKind KINDS[7] = {WeatherKind::Clear, WeatherKind::Rain, WeatherKind::Storm, WeatherKind::Cloudy,
                                         WeatherKind::Snow,  WeatherKind::Fog,  WeatherKind::Sandstorm};
    for (int i = 0; i < 7; ++i)
    {
        r -= w[i];
        if (r < 0.0f) return KINDS[i];
    }
    return WeatherKind::Clear;
}

void Weather::Update(float dt)
{
    // Automatic changes.
    m_changeTimer -= dt;
    if (m_changeTimer <= 0.0f) Change(PickNext(), false, false);

    // Clouds gather before the rain starts and linger after it stops.
    const Targets t = TargetsOf(m_kind);
    m_cloud = Approach(m_cloud, t.cloud, dt / 30.0f);
    const bool cloudsReady = t.precip <= m_rain || m_cloud > 0.6f;
    if (cloudsReady) m_rain = Approach(m_rain, t.precip, dt / 20.0f);
    m_fog = Approach(m_fog, t.fog, dt / 25.0f);
    m_sand = Approach(m_sand, t.sand, dt / 15.0f);
    m_windy = Approach(m_windy, t.wind, dt / 20.0f);

    // Wetness soaks in with rain (snow stays dry) and dries slowly.
    if (m_rain > 0.05f && m_kind != WeatherKind::Snow) m_wetness = std::min(1.0f, m_wetness + m_rain * dt / 40.0f);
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
