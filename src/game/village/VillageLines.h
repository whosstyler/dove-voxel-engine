#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "game/village/VillageTypes.h"

// ---------------------------------------------------------------------------------------------
// Villager dialogue pools (personality x time of day x weather x season x friendship x role x theme), gift
// reactions and the 2/4/6/8-heart story scenes. Lines may use the tokens {name} {village} {weather} {season}
// {role}; Fill() substitutes them.
// ---------------------------------------------------------------------------------------------
namespace village
{
enum class TimeSlot : uint8_t
{
    Morning,
    Afternoon,
    Evening,
    Night
};
enum class WeatherTalk : uint8_t
{
    Clear,
    Rain,
    Storm,
    Snow,
    Fog,
    Sandstorm,
    Cloudy
};

std::string Fill(const std::string& line, const NpcProfile& p, const char* weatherWord, const char* seasonName);

const char* GreetingLine(Personality p, TimeSlot t, uint32_t h);
const char* WeatherLine(WeatherTalk w, uint32_t h); // nullptr for unremarkable weather
const char* SeasonLine(int season, uint32_t h);
const char* FriendshipLine(Personality p, int hearts, uint32_t h);
const char* RoleLine(const std::string& role, bool sunday, uint32_t h);
const char* ThemeLine(Outfit o, uint32_t h);
const char* RepeatLine(Personality p, uint32_t h);   // talked already today
const char* SleepTalkLine(uint32_t h);               // talking to a sleeping villager
std::vector<std::string> IntroPages(Personality p);  // first meeting
const char* GiftLine(Personality p, int reaction, uint32_t h); // reaction -1..2
const char* AlreadyGiftedLine(Personality p);
const char* BirthdayLine(Personality p);
const char* BirthdayGiftLine(uint32_t h);
// Heart scene for level 0..3 (2, 4, 6, 8 hearts).
std::vector<std::string> HeartScene(Personality p, int level);
// Letter text sent with the 4 / 8 heart scenes.
std::string LetterText(Personality p, int level, const NpcProfile& npc);

int TotalLineCount(); // for the report / sanity checks
} // namespace village
