#pragma once
#include <cstdint>

#include "world/Dimension.h"

// Weather state machine: Clear / Rain / Storm / Cloudy / Snow / Fog / Sandstorm. Values ease towards the state's
// targets; surface wetness lags the rain (soaks in while it falls, dries slowly after); storms fire lightning.
// Automatic changes are weighted by the season and the region the player stands in (SetClimate): showers in
// spring, thunderstorms in summer, fog and rain in autumn, snow in winter and in cold regions, sandstorms in
// deserts. The numeric values of the first three kinds are stable (they are written to saves).
enum class WeatherKind
{
    Clear,
    Rain,
    Storm,
    Cloudy,
    Snow,
    Fog,
    Sandstorm,
    Count
};

class Weather
{
public:
    explicit Weather(uint32_t seed);

    void Update(float dt);
    // Jump to / head for a kind. Used by the debug key, --weather and saves: a manually chosen kind is kept even
    // where it would not occur naturally, until the next automatic change.
    void Set(WeatherKind kind, bool instant); // instant: jump straight to the targets
    void Cycle();                             // Clear -> Cloudy -> Rain -> Storm -> Snow -> Fog -> Sandstorm -> Clear
    // Where the player is and when: steers the automatic transitions and turns weather that cannot happen here
    // (snow in a desert, a sandstorm in a forest) into the nearest plausible one. Call every frame.
    void SetClimate(Region region, float seasonPhase, Dimension dimension);

    WeatherKind Kind() const { return m_kind; }
    const char* Name() const;
    // Precipitation intensity 0..1 (rain, or snow when IsSnow()).
    float Rain() const { return m_rain; }
    float Precipitation() const { return m_rain; }
    // True when the precipitation falls as snow: the Snow kind, or any rain in a cold climate.
    bool IsSnow() const { return m_kind == WeatherKind::Snow || (m_snowClimate && m_rain > 0.0f); }
    float Wetness() const { return m_wetness; }
    float CloudCover() const { return m_cloud; }
    float Lightning() const { return m_lightning; }
    float Fog() const { return m_fog; }       // 0..1 extra fog density (Fog, Snow, Sandstorm)
    float Sand() const { return m_sand; }     // 0..1 blowing sand (Sandstorm)
    float Windiness() const { return m_windy; } // 0..~0.65 extra wind strength from the weather

private:
    float Random01();
    void Change(WeatherKind kind, bool instant, bool manual);
    WeatherKind PickNext();

    WeatherKind m_kind = WeatherKind::Clear;
    float m_rain = 0.0f, m_wetness = 0.0f, m_cloud = 0.3f, m_lightning = 0.0f;
    float m_fog = 0.0f, m_sand = 0.0f, m_windy = 0.0f;
    float m_changeTimer = 0.0f;    // seconds until the next automatic change
    float m_lightningTimer = 0.0f; // seconds until the next flash (storms)
    float m_secondFlash = -1.0f;   // pending double-flash delay
    bool m_manual = false;         // chosen by hand: do not convert it to suit the climate
    Region m_region = Region::Plains;
    float m_seasonPhase = 0.5f;
    Dimension m_dimension = Dimension::Surface;
    bool m_snowClimate = false;    // precipitation falls as snow here and now
    uint32_t m_rng;
};
