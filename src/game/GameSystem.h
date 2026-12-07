#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "game/Entity.h"
#include "game/GameEvents.h"
#include "game/Inventory.h"
#include "world/Dimension.h"

class World;
class Player;
class ParticleSystem;
class Weather;
class UiManager;
class UiDrawList;
class Game;
class GameSystem;
class SaveWriter;
class SaveReader;
struct InputState;
struct Calendar;
struct PlayerStats;
struct Collections;

// Mood flags systems set every frame (Game resets them before the systems update); audio/music use them.
struct AudioMood
{
    float danger = 0.0f;   // 0..1 nearby hostiles / dungeon
    bool inVillage = false;
    bool bossFight = false;
    bool indoors = false;
    const char* musicOverride = nullptr; // e.g. "boss.magma", "village.cherry", "home" (null = automatic)
};

// Everything a system may touch, rebuilt by Game every frame.
struct GameContext
{
    World* world = nullptr;
    Player* player = nullptr;
    Inventory* inventory = nullptr;
    ParticleSystem* particles = nullptr;
    EntityManager* entities = nullptr;
    Weather* weather = nullptr;
    Calendar* calendar = nullptr;
    PlayerStats* stats = nullptr;
    Collections* collections = nullptr;
    EventBus* events = nullptr;
    const InputState* input = nullptr;
    UiManager* ui = nullptr;
    AudioMood* mood = nullptr;
    Game* game = nullptr;

    float time = 0.0f; // seconds since start
    float dt = 0.0f;
    uint32_t seed = 0;
    Dimension dimension = Dimension::Surface;
    Region region = Region::Plains; // at the player
    int screenW = 1, screenH = 1;

    void Post(const GameEvent& e) const;
    void Post(GameEventType type, const std::string& tag = {}, int64_t id = 0, ItemId item = ITEM_NONE,
              int count = 1) const;
    void Toast(const std::string& text, uint32_t color = 0xFFFFFFFFu) const;
    GameSystem* FindSystem(const char* name) const;
    template <class T> T* System(const char* name) const { return dynamic_cast<T*>(FindSystem(name)); }
};

// A use of the held item / empty hand (LMB = primary: mine, attack, cast, swing tool;
// RMB = secondary: interact, place, eat, plant, talk, feed).
struct UseAction
{
    int button = 0;          // 0 primary (LMB), 1 secondary (RMB)
    bool pressed = false;    // went down this frame
    bool held = false;       // still down (repeats; respect your own cooldowns)
    ItemStack* stack = nullptr; // selected hotbar stack (may be empty, never null)
    ItemId item = ITEM_NONE;
    bool hasBlock = false;   // a block is targeted (within reach and closer than any entity)
    int block[3] = {};
    int normal[3] = {};      // face normal of the targeted block
    Entity* entity = nullptr; // targeted entity (closer than the block), or null
    Vec3 eye, dir;
};

// A gameplay module (wildlife, farming, fishing, villages, combat...). Systems are created through the
// registry below, run in `order`, and talk to each other through GameContext, events and FindSystem.
class GameSystem
{
public:
    virtual ~GameSystem() = default;
    virtual const char* Name() const = 0;
    // Register items (Items::Register), recipes, etc. Called once at startup, before Init, in order.
    virtual void RegisterContent() {}
    virtual void Init(GameContext& ctx) { (void)ctx; }
    // A brand-new game started (after Init, before the first Update): give starting items, place things.
    virtual void OnNewGame(GameContext& ctx) { (void)ctx; }
    // The World was replaced (dimension change / load): respawn entities, reset caches.
    virtual void OnDimensionChanged(GameContext& ctx) { (void)ctx; }
    virtual void Update(GameContext& ctx, float dt) { (void)ctx, (void)dt; }
    virtual void OnEvent(GameContext& ctx, const GameEvent& e) { (void)ctx, (void)e; }
    // Return true to consume the action (later systems and the default break/place don't see it).
    virtual bool OnUse(GameContext& ctx, UseAction& use) { (void)ctx, (void)use; return false; }
    // Extra world geometry: held tools, fishing line, crops-in-progress, furniture previews...
    virtual void CollectRender(const GameContext& ctx, RenderList& out) { (void)ctx, (void)out; }
    // Screen-space overlay (always-on HUD parts; modal screens go through UiManager instead).
    virtual void DrawHud(const GameContext& ctx, UiDrawList& ui) { (void)ctx, (void)ui; }
    // Own section in the save file (named after Name()); Load is only called if the section exists.
    virtual void Save(SaveWriter& w) const { (void)w; }
    virtual void Load(SaveReader& r, GameContext& ctx) { (void)r, (void)ctx; }
};

// ---- Registry: each system file registers itself; no central list to edit ----
//   REGISTER_GAME_SYSTEM(FarmingSystem, SYS_ORDER_FARMING);
// Order (lower first) decides Update / OnUse priority.
constexpr int SYS_ORDER_HUD = 100;       // ui: HUD, screens
constexpr int SYS_ORDER_VILLAGE = 200;   // villages, NPCs, shops, museum
constexpr int SYS_ORDER_QUEST = 250;
constexpr int SYS_ORDER_HOME = 300;      // furniture placement, bed
constexpr int SYS_ORDER_FARMING = 350;
constexpr int SYS_ORDER_FISHING = 360;
constexpr int SYS_ORDER_BUGS = 370;
constexpr int SYS_ORDER_FORAGING = 380;
constexpr int SYS_ORDER_COMBAT = 400;
constexpr int SYS_ORDER_DUNGEON = 450;
constexpr int SYS_ORDER_WILDLIFE = 500;
constexpr int SYS_ORDER_CRAFTING = 700;  // crafting / cooking stations
constexpr int SYS_ORDER_TOOLS = 800;     // mining, chopping, digging, block drops (before the default fallback)

using GameSystemFactory = std::unique_ptr<GameSystem> (*)();
struct SystemRegistration
{
    const char* name;
    int order;
    GameSystemFactory factory;
};
std::vector<SystemRegistration>& SystemRegistry();
struct SystemRegistrar
{
    SystemRegistrar(const char* name, int order, GameSystemFactory f) { SystemRegistry().push_back({name, order, f}); }
};
#define REGISTER_GAME_SYSTEM(Class, order)                                                                           \
    static SystemRegistrar g_register_##Class(#Class, order, []() -> std::unique_ptr<GameSystem> {                  \
        return std::make_unique<Class>();                                                                            \
    })
