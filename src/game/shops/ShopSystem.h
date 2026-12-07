#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/shops/MuseumDisplays.h"
#include "game/shops/ShopCommon.h"

// ---------------------------------------------------------------------------------------------
// Village shops (general store, blacksmith, tailor, fishmonger, cafe) and the museum: finds the shop anchors of
// nearby villages, opens the shop / donation screens (RMB at the door, or through the keeper's talk options),
// keeps the day's sales, the museum donation order and milestone rewards, and draws the museum exhibits.
// ---------------------------------------------------------------------------------------------
class ShopSystem : public GameSystem, public INpcTalkProvider
{
public:
    ShopSystem();
    ~ShopSystem() override;
    const char* Name() const override { return "ShopSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) override;

    // ---- used by the screens ----
    void OpenShop(GameContext& ctx, const Shops::Session& s);
    void OpenMuseum(GameContext& ctx, const Shops::Session& s, int tab = 0);
    int SoldToday(const std::string& stockKey) const;
    void AddSold(const std::string& stockKey, int n);
    // Remembers donation order (newest first) for the exhibits.
    void RecordDonation(const std::string& itemKey);
    bool MilestoneClaimed(int donations) const { return m_claimed.count(donations) != 0; }
    // Resolves the keeper (name / hearts) of a shop kind in a village.
    void FillKeeper(GameContext& ctx, Shops::Session& s) const;

private:
    struct ShopSpot
    {
        Shops::Kind kind = Shops::Kind::General;
        int x = 0, y = 0, z = 0;
    };
    struct Village
    {
        uint32_t id = 0;
        std::string name;
        Region theme = Region::Meadow;
        int cx = 0, cz = 0;
        std::vector<ShopSpot> spots;
    };

    void ScanVillages(GameContext& ctx);
    Shops::Session SessionFor(GameContext& ctx, const Village& v, Shops::Kind k) const;
    void OpenFor(GameContext& ctx, const Shops::Session& s);
    void RunDemo(GameContext& ctx);
    void ClaimMilestones(GameContext& ctx);
    void RebuildDonated(const GameContext& ctx);

    std::vector<Village> m_villages;
    std::vector<Shops::MuseumSite> m_museums;
    float m_scanTimer = 0.0f;
    int m_scanX = 1 << 30, m_scanZ = 1 << 30;
    int m_nearVillage = -1, m_nearSpot = -1; // for the HUD hint / OnUse
    float m_hintFade = 0.0f;

    std::map<std::string, int> m_sold; // "village:kind:item" -> units sold today
    int m_soldDay = -1;
    std::vector<std::string> m_order;  // donated item keys, newest first
    std::set<int> m_claimed;           // milestone donation counts already rewarded
    std::vector<ItemId> m_donated;     // cache for the exhibits
    size_t m_donatedStamp = ~static_cast<size_t>(0);
    size_t m_orderStamp = 0;
    bool m_noRoomToast = false;

    Shops::MuseumDisplays m_displays;

    // Debug hooks.
    int m_frame = 0;
    std::string m_demoKind;
    bool m_demoDone = false;
};
