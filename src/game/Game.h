#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/Inventory.h"
#include "ui/Screen.h"
#include "world/Dimension.h"
#include "world/World.h"

class Renderer;
class Player;
class ParticleSystem;
class Weather;
class AudioSystem;
struct FrameParams;
struct InputState;

struct GameOptions
{
    uint32_t seed = 1337;
    int renderDistance = 12;
    float timeOfDay = 0.30f;
    bool freezeTime = false;
    int weather = -1; // -1 automatic, else WeatherKind
    bool cameraOverride = false;
    Vec3 camPos;
    float camYaw = 0.0f, camPitch = 0.0f;
    bool noHud = false;
    bool mute = false;
    std::string loadSlot;  // non-empty: load saves/<slot>.sav at start (falls back to a new game)
    int dimension = 0;     // start dimension (debug: --dim)
    int season = 0;        // start season (debug: --season)
};

// Owns the simulation: the current dimension's World, the player, inventory, particles, entities, weather,
// calendar, stats, the gameplay systems and the UI manager. main.cpp owns the window and the Renderer.
class Game
{
public:
    Game();
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // Creates the world and systems. Call PumpWorld until SpawnAreaReady(), then Start().
    bool Init(Renderer& renderer, const GameOptions& opt);
    bool SpawnAreaReady() const;
    void Start();
    // Streams chunks around `center` and uploads finished meshes (also used while loading).
    void PumpWorld(const Vec3& center, float dt);
    void PumpLoading() { PumpWorld(m_spawnCenter, 0.0f); }
    const std::vector<struct Particle>& Particles() const;

    void Update(const InputState& input, float dt, int screenW, int screenH);
    // Fills everything the Renderer needs for this frame (boxes / lights / UI live inside Game).
    void BuildFrame(FrameParams& fp, float realTime, float fps, float frameMs);
    void Shutdown();

    // True while a modal screen is open (main frees the mouse cursor).
    bool WantsCursor() const { return m_ui.IsOpen(); }
    bool QuitRequested() const { return m_quit; }
    void RequestQuit() { m_quit = true; }
    int PendingWork() const { return m_world ? m_world->PendingWork() : 0; }
    World& GetWorld() { return *m_world; }
    Player& GetPlayer() { return *m_player; }
    Vec3 EyePosition() const;

    // ---- Services for systems (via ctx.game) ----
    GameSystem* FindSystem(const char* name) const;
    // Moves to another dimension (fromAbove = arriving from the dimension above, e.g. falling through a
    // rift). x/z: arrival column (default = current position).
    void TravelTo(Dimension d, bool fromAbove);
    void TravelTo(Dimension d, bool fromAbove, int x, int z);
    // Teleport within the current dimension (feet position).
    void Teleport(const Vec3& feet, float yaw);
    // Adds to the inventory (toast + ItemGained event + collections). Returns how many did not fit.
    int GiveItem(ItemId id, int count, bool toast = true);
    // Damage to the player (respects invulnerability; knockback, flash, shake, sound, faint at 0 hp).
    void HurtPlayer(float amount, const Vec3& from, float knockback = 6.0f);
    void HealPlayer(float hp, float energy = 0.0f);
    void AddShake(float amount) { m_shake = std::min(1.5f, m_shake + amount); }
    // Sleep: advances to 6:00 the next morning (saves the game).
    void SleepUntilMorning();
    // Feet position of the player's home bed (Surface), or the world spawn.
    Vec3 HomePosition() const;
    bool Save(const std::string& slot);
    bool Load(const std::string& slot);
    const GameContext& Context() const { return m_ctx; }

    AudioMood audioMood;
    float masterVolume = 1.0f; // 0..1, set by the pause menu settings (HudSystem), fed to the audio every frame
    float musicVolume = 0.7f;  // 0..1 user music volume (pause menu)
    float sfxVolume = 1.0f;    // 0..1 user effects + ambience volume (pause menu)

private:
    void BuildContext(const InputState* input, float dt);
    void CreateWorld(Dimension d, bool keepCurrentEdits = true);
    void StartNewDay();
    void HandleKeys(const InputState& input);
    void HandleUse(const InputState& input);
    void DefaultUse(UseAction& use);
    void AdvanceTime(float dt);
    void CheckRifts();
    void Faint();
    void ComputeEnvironment(float dt);

    Renderer* m_renderer = nullptr;
    GameOptions m_opt;
    std::unique_ptr<World> m_world;
    std::unique_ptr<Player> m_player;
    std::unique_ptr<ParticleSystem> m_particles;
    std::unique_ptr<Weather> m_weather;
    std::unique_ptr<AudioSystem> m_audio;
    EntityManager m_entities;
    Inventory m_inventory;
    Calendar m_calendar;
    PlayerStats m_stats;
    Collections m_collections;
    EventBus m_events;
    UiManager m_ui;
    GameContext m_ctx;
    std::vector<std::unique_ptr<GameSystem>> m_systems;
    std::map<int, std::vector<BlockEdit>> m_dimensionEdits; // edits of dimensions not currently loaded

    Dimension m_dimension = Dimension::Surface;
    Region m_region = Region::Plains;
    Vec3 m_spawnCenter;
    Vec3 m_spawnPos;
    bool m_started = false;
    bool m_quit = false;
    bool m_hudVisible = true;
    bool m_hudDebug = false;
    bool m_freezeTime = false;
    float m_time = 0.0f;
    float m_shake = 0.0f;
    float m_useCooldown = 0.0f;
    float m_travelCooldown = 0.0f;
    float m_snowy = 0.0f;  // smoothed: precipitation falls as snow
    float m_snowCover = 0.0f;
    float m_heat = 0.0f;
    Vec3 m_wind{1, 0, 0};
    float m_windStrength = 0.3f;
    Entity* m_targetEntity = nullptr;
    bool m_fastForward = false;
    Vec3 m_homePos;
    bool m_homeKnown = false;

    RenderList m_render;
    UiDrawList m_uiList;
};
