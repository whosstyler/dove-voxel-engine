#pragma once
#include <cstdint>

// Weather state machine: Clear / Rain / Storm. Values ease towards the state's targets; surface wetness
// lags the rain (soaks in while raining, dries slowly after); storms fire lightning flashes.
enum class WeatherKind
{
    Clear,
    Rain,
    Storm
};

class Weather
{
public:
    explicit Weather(uint32_t seed);

    void Update(float dt);
    void Set(WeatherKind kind, bool instant); // instant: jump straight to the targets
    void Cycle();                             // Clear -> Rain -> Storm -> Clear

    WeatherKind Kind() const { return m_kind; }
    const char* Name() const;
    float Rain() const { return m_rain; }
    float Wetness() const { return m_wetness; }
    float CloudCover() const { return m_cloud; }
    float Lightning() const { return m_lightning; }

private:
    float Random01();

    WeatherKind m_kind = WeatherKind::Clear;
    float m_rain = 0.0f, m_wetness = 0.0f, m_cloud = 0.3f, m_lightning = 0.0f;
    float m_changeTimer = 0.0f;    // seconds until the next automatic change
    float m_lightningTimer = 0.0f; // seconds until the next flash (storms)
    float m_secondFlash = -1.0f;   // pending double-flash delay
    uint32_t m_rng;
};
