#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/home/Furniture.h"
#include "game/home/HomeHouse.h"

// ---------------------------------------------------------------------------------------------
// HomeSystem: furniture placement (ghost preview, rotate, place, interact, pick up), the furniture catalogue
// items, home upgrades (built into the world with blocks), sleeping, and the cozy home mood.
//   - Hold a furniture.* / decor.* item: a ghost snaps to the targeted face (floor / wall / ceiling, small pieces
//     on tables and shelves). R or the mouse wheel rotates it, RMB places it.
//   - RMB on a placed piece: sit, sleep, toggle a lamp / fire / music box, poke it. Hold LMB to pick it up.
//   - RMB on the cottage's mailbox (or ask the mayor / blacksmith) opens the upgrade screen.
// Debug: VOXEL_HOME_DEMO=1 furnishes the home with a showcase (+ an outdoor set in front of the door);
//        VOXEL_HOME_LEVEL=n builds the upgrades up to level n.
// ---------------------------------------------------------------------------------------------
class HomeSystem : public GameSystem, public IHome, public INpcTalkProvider
{
public:
    const char* Name() const override { return "HomeSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // IHome
    int HomeLevel() const override { return m_level; }
    int FurnitureCount() const override { return static_cast<int>(m_pieces.size()); }
    // INpcTalkProvider
    void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) override;

    // Upgrade screen API.
    bool CanAffordUpgrade(const GameContext& ctx) const;
    bool BuyUpgrade(GameContext& ctx);
    void OpenUpgradeScreen(GameContext& ctx);

private:
    struct Piece
    {
        uint32_t uid = 0;
        const Home::FurnitureDef* def = nullptr;
        Dimension dim = Dimension::Surface;
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0, y = 0; // occupied cells (wall / ceiling pieces: their one cell)
        uint8_t rot = 0;                          // quarter turns (0 = facing +Z)
        Vec3 pos;                                 // model origin
        bool on = true;
        uint32_t parent = 0;                      // surface piece it stands on (0 = none)
        // runtime
        float kick = 0.0f, spin = 0.0f, bounce = 0.0f, glow = 0.0f, fx = 0.0f;
        bool lit = false;
        bool cacheValid = false, cacheLit = false;
        int cacheSeason = -1;
        std::vector<RenderBox> cache;
    };
    struct Placement
    {
        const Home::FurnitureDef* def = nullptr;
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0, y = 0;
        uint8_t rot = 0;
        Vec3 pos;
        uint32_t parent = 0;
    };

    // placement
    void MakePos(Placement& p) const;
    void Footprint(const Home::FurnitureDef& d, uint8_t rot, int ax, int ay, int az, Placement& p) const;
    bool ComputeGhost(GameContext& ctx, const Home::FurnitureDef& d, Placement& p, std::string& why);
    bool CanPlace(const GameContext& ctx, const Placement& p, std::string& why, bool checkPieces = true) const;
    uint32_t AddPiece(GameContext& ctx, const Placement& p, bool fx);
    void RemovePiece(GameContext& ctx, uint32_t uid, bool toInventory, bool fx);
    uint32_t PlaceLocal(GameContext& ctx, const char* key, int lx, int ly, int lz, int localRot, uint32_t parent = 0,
                        float offX = 0.0f, float offZ = 0.0f);
    Piece* Get(uint32_t uid);
    Mat34 Root(const Piece& p) const;
    void Bounds(const Piece& p, Vec3& mn, Vec3& mx, bool collision) const;
    int Pick(const GameContext& ctx, const Vec3& eye, const Vec3& dir, float maxT, float& tOut) const;
    int HoverPiece(const GameContext& ctx, const UseAction* use, float* tOut = nullptr) const;
    bool HoldingFurniture(const GameContext& ctx, const Home::FurnitureDef** def = nullptr) const;

    // interaction
    void Interact(GameContext& ctx, Piece& p);
    void StartSit(GameContext& ctx, const Piece& p);
    void StartSleep(GameContext& ctx, const Vec3& feet, float yaw);
    bool IsDark(const GameContext& ctx) const;
    void UpdatePlayer(GameContext& ctx, float dt);
    void UpdateAmbience(GameContext& ctx, float dt);
    void Collide(GameContext& ctx);

    // house
    void UpdateHouse(GameContext& ctx);
    void ValidatePieces(GameContext& ctx);
    void PlaceStarter(GameContext& ctx);
    void PlaceDemo(GameContext& ctx);
    void Celebrate(GameContext& ctx);

    void Build(const Piece& p, const GameContext& ctx, std::vector<RenderBox>& out, bool anim, const Mat34* rootOverride) const;

    std::vector<Piece> m_pieces;
    uint32_t m_nextUid = 1;

    // house & upgrades
    Home::HouseFrame m_house;
    int m_level = 0, m_builtLevel = 0;
    float m_houseSearch = 0.0f;
    bool m_starterPending = false, m_celebrate = false, m_demoDone = false, m_envLevelDone = false, m_logged = false;

    // ghost & input
    Placement m_ghost;
    bool m_ghostVisible = false, m_ghostValid = false, m_ghostWasVisible = false;
    std::string m_ghostWhy;
    int m_rotOffset = 0;
    int m_prevSlot = 0;
    float m_ghostPulse = 0.0f;
    uint32_t m_hoverUid = 0;
    uint32_t m_pickUid = 0;
    float m_pickTimer = 0.0f;

    // sit / sleep
    uint32_t m_sitUid = 0;
    float m_sitTime = 0.0f;
    float m_sleepT = -1.0f;
    bool m_slept = false;
    Vec3 m_sleepFeet;
    float m_sleepYaw = 0.0f;
    int m_lastHour = -1;
    float m_time = 0.0f;
    float m_chimeTimer = 0.0f;
};
