#pragma once
#include <string>
#include <vector>

#include "game/shops/ShopCommon.h"
#include "ui/Widgets.h"

// ---------------------------------------------------------------------------------------------
// Shared UI pieces of the shop and museum screens: keeper portrait, biome-tinted header with an awning, animated
// coin counter with flying coins / pops / sparkles, typewriter speech bubble, quantity stepper, price tags.
// ---------------------------------------------------------------------------------------------
namespace ShopUi
{
uint32_t ThemeTint(Region r); // 0xAABBGGRR

void DrawPortrait(UiGui& g, const UiRect& r, uint32_t seed, Shops::Kind kind, float time);
void DrawHearts(UiGui& g, float x, float y, int hearts);

// Draws the header band; returns the free area on its right (for the coin counter / donation meter).
UiRect DrawHeader(UiGui& g, const UiRect& r, const Shops::Session& s, const std::string& subtitle, float time,
                  bool hearts);

// Small price tag centred on cx at y (coin icon + number); returns its width.
float DrawPriceTag(UiGui& g, float cx, float y, int price, bool affordable);

// Floating effects layer: coin counter, flying coins, "+12" pops, sparkle bursts.
class Fx
{
public:
    void Tick(float dt, int coins);
    // Draws the counter plate in r (coin sprite + animated number).
    void DrawCoinCounter(UiGui& g, const UiRect& r);
    void Pop(float x, float y, const std::string& text, uint32_t color);
    // Coins arc from (x0,y0) to (x1,y1). toCounter: arrival makes the counter flash.
    void FlyCoins(float x0, float y0, float x1, float y1, int n, bool toCounter);
    void Burst(float x, float y, uint32_t color, int n);
    float CounterX() const { return m_cx; }
    float CounterY() const { return m_cy; }
    void Draw(UiGui& g); // call last (on top)

private:
    struct PopT { std::string text; float x, y, age; uint32_t color; };
    struct CoinT { float x0, y0, x1, y1, t, delay; bool toCounter; };
    struct SparkT { float x, y, vx, vy, life, max; uint32_t color; };
    std::vector<PopT> m_pops;
    std::vector<CoinT> m_coins;
    std::vector<SparkT> m_sparks;
    float m_shown = -1.0f, m_flash = 0.0f, m_cx = 0.0f, m_cy = 0.0f, m_time = 0.0f;
    int m_target = 0;
};

// Keeper speech with a typewriter reveal.
class Bubble
{
public:
    void Say(const std::string& s)
    {
        m_text = s;
        m_shown = 0.0f;
    }
    void Draw(UiGui& g, const UiRect& r, float dt, uint32_t accent);

private:
    std::string m_text;
    float m_shown = 0.0f;
};

// [-] n [+] [Max]; returns true when the value changed, sets *maxHit when Max was pressed.
bool Stepper(UiGui& g, const UiRect& r, int& value, int lo, int hi, bool* maxHit);

// Rarity-coloured, readable item name colour on a cream card.
uint32_t NameColor(int rarity);
} // namespace ShopUi
