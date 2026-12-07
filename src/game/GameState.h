#pragma once
#include <cstdint>
#include <set>
#include <string>

// ---------------------------------------------------------------------------------------------
// Calendar, player stats and collections: small shared game state owned by Game.
// ---------------------------------------------------------------------------------------------
enum class Season : uint8_t
{
    Spring,
    Summer,
    Autumn,
    Winter
};

inline const char* SeasonName(Season s)
{
    switch (s)
    {
    case Season::Spring: return "Spring";
    case Season::Summer: return "Summer";
    case Season::Autumn: return "Autumn";
    default: return "Winter";
    }
}
inline uint8_t SeasonBit(Season s) { return static_cast<uint8_t>(1u << static_cast<int>(s)); }

// One in-game day = DAY_LENGTH_SECONDS real seconds (timeOfDay 0..1; 0 = midnight, 0.25 = 6:00, 0.5 noon).
// A new day starts at 6:00 (timeOfDay 0.25) so the morning is "day start"; `day` counts from 1.
struct Calendar
{
    static constexpr int DAYS_PER_SEASON = 12;
    static constexpr float DAY_LENGTH_SECONDS = 1200.0f;

    int day = 1;   // 1..DAYS_PER_SEASON within the season
    Season season = Season::Spring;
    int year = 1;
    float timeOfDay = 0.30f;

    int TotalDays() const { return (year - 1) * 4 * DAYS_PER_SEASON + static_cast<int>(season) * DAYS_PER_SEASON + day - 1; }
    int Weekday() const { return TotalDays() % 7; } // 0 = Monday
    const char* WeekdayName() const
    {
        static const char* N[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        return N[Weekday()];
    }
    int Hour() const { return static_cast<int>(timeOfDay * 24.0f) % 24; }
    int Minute() const { return static_cast<int>(timeOfDay * 1440.0f) % 60; }
    float HourF() const { return timeOfDay * 24.0f; }
    bool IsNight() const { return timeOfDay < 0.25f || timeOfDay > 0.8125f; } // before 6:00 or after 19:30
    // 0..4 continuous: season index + blend that ramps over the last 2 days of a season into the next.
    float SeasonPhase() const
    {
        float s = static_cast<float>(season);
        float d = static_cast<float>(day - 1) + (timeOfDay >= 0.25f ? timeOfDay - 0.25f : timeOfDay + 0.75f);
        float blendStart = static_cast<float>(DAYS_PER_SEASON - 2);
        float t = d > blendStart ? (d - blendStart) / 2.0f : 0.0f;
        float p = s + (t > 1.0f ? 1.0f : t);
        return p >= 4.0f ? p - 4.0f : p;
    }
    // Advances to the next day (wraps season / year).
    void NextDay()
    {
        if (++day > DAYS_PER_SEASON)
        {
            day = 1;
            int s = static_cast<int>(season) + 1;
            if (s > 3)
            {
                s = 0;
                ++year;
            }
            season = static_cast<Season>(s);
        }
    }
};

struct PlayerStats
{
    float health = 100.0f, maxHealth = 100.0f;
    float energy = 100.0f, maxEnergy = 100.0f;
    int coins = 500;
    float invuln = 0.0f;   // seconds of invulnerability left after a hit / dodge
    bool fainted = false;  // set when health hits 0; Game handles the faint (sends home, penalty)
    float hurtFlash = 0.0f; // 0..1 decaying red flash (FrameParams::damageFlash)
};

// Collections log (keys are item keys / landmark structure ids as strings).
struct Collections
{
    std::set<std::string> discovered; // items ever obtained (fish, bugs, relics, recipes "recipe.<key>", ...)
    std::set<std::string> donated;    // items donated to the museum
    std::set<uint32_t> landmarks;     // StructureInfo::id of discovered landmarks / villages

    bool Discover(const std::string& key) { return discovered.insert(key).second; }
    bool IsDiscovered(const std::string& key) const { return discovered.count(key) != 0; }
};
