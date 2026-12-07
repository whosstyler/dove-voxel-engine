// Game: owns the simulation (world, player, inventory, entities, systems, UI) and drives one frame.
#include "game/Game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "audio/Audio.h"
#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/AdventureApi.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/SaveFile.h"
#include "game/Weather.h"
#include "render/Renderer.h"

namespace
{
// Win32 virtual-key codes (no windows.h here).
constexpr int K_ESC = 0x1B, K_PRIOR = 0x21, K_NEXT = 0x22;
constexpr int K_F1 = 0x70, K_F3 = 0x72, K_F6 = 0x75, K_F7 = 0x76, K_F8 = 0x77, K_F9 = 0x78, K_F10 = 0x79;
constexpr float ENTITY_REACH = 4.5f;
constexpr float RENDER_ENTITY_DISTANCE = 160.0f;

bool IsColdRegion(Region r) { return r == Region::Snow || r == Region::SnowyPeaks || r == Region::Taiga; }
bool IsHotRegion(Region r) { return r == Region::Desert || r == Region::Savanna || r == Region::MagmaDepths; }

float Approach(float cur, float target, float rate, float dt) { return cur + (target - cur) * (1.0f - std::exp(-rate * dt)); }
} // namespace

std::vector<SystemRegistration>& SystemRegistry()
{
    static std::vector<SystemRegistration> r;
    return r;
}

// ---- GameContext helpers ----
void GameContext::Post(const GameEvent& e) const
{
    if (events) events->Post(e);
}
void GameContext::Post(GameEventType type, const std::string& tag, int64_t id, ItemId item, int count) const
{
    GameEvent e;
    e.type = type;
    e.tag = tag;
    e.id = id;
    e.item = item;
    e.count = count;
    if (player)
    {
        Vec3 p = player->Position();
        e.x = p.x, e.y = p.y, e.z = p.z;
    }
    Post(e);
}
void GameContext::Toast(const std::string& text, uint32_t color) const
{
    if (ui) ui->Toast(text, color);
}
GameSystem* GameContext::FindSystem(const char* name) const { return game ? game->FindSystem(name) : nullptr; }

// ---- Game ----
Game::Game() = default;
Game::~Game() { Shutdown(); }

const std::vector<Particle>& Game::Particles() const { return m_particles->GetParticles(); }
Vec3 Game::EyePosition() const { return m_player->EyePosition(); }

GameSystem* Game::FindSystem(const char* name) const
{
    for (const auto& s : m_systems)
        if (std::strcmp(s->Name(), name) == 0) return s.get();
    return nullptr;
}

void Game::BuildContext(const InputState* input, float dt)
{
    GameContext& c = m_ctx;
    c.world = m_world.get();
    c.player = m_player.get();
    c.inventory = &m_inventory;
    c.particles = m_particles.get();
    c.entities = &m_entities;
    c.weather = m_weather.get();
    c.calendar = &m_calendar;
    c.stats = &m_stats;
    c.collections = &m_collections;
    c.events = &m_events;
    if (input) c.input = input;
    c.ui = &m_ui;
    c.mood = &audioMood;
    c.game = this;
    c.time = m_time;
    c.dt = dt;
    c.seed = m_opt.seed;
    c.dimension = m_dimension;
    c.region = m_region;
}

bool Game::Init(Renderer& renderer, const GameOptions& opt)
{
    m_renderer = &renderer;
    m_opt = opt;
    m_freezeTime = opt.freezeTime;
    m_hudVisible = !opt.noHud;
    m_calendar.timeOfDay = opt.timeOfDay;
    m_calendar.season = static_cast<Season>(opt.season & 3);

    m_player = std::make_unique<Player>();
    m_particles = std::make_unique<ParticleSystem>();
    m_weather = std::make_unique<Weather>(opt.seed);
    if (opt.weather >= 0) m_weather->Set(static_cast<WeatherKind>(opt.weather), true);
    m_audio = std::make_unique<AudioSystem>();
    if (!m_audio->Init()) LogInfo("Audio unavailable; running silently");
    m_audio->SetMuted(opt.mute);

    // ---- Content and systems ----
    Items::RegisterBlockItems();
    std::vector<SystemRegistration> regs = SystemRegistry();
    std::stable_sort(regs.begin(), regs.end(),
                     [](const SystemRegistration& a, const SystemRegistration& b) { return a.order < b.order; });
    for (const auto& r : regs)
    {
        std::unique_ptr<GameSystem> s = r.factory();
        if (s) m_systems.push_back(std::move(s));
    }
    for (auto& s : m_systems) s->RegisterContent();
    LogInfo("Game: %d systems, %d items", static_cast<int>(m_systems.size()), Items::Count() - 1);

    int dim = std::clamp(opt.dimension, 0, static_cast<int>(Dimension::Count) - 1);
    CreateWorld(static_cast<Dimension>(dim), false);
    if (opt.cameraOverride) m_spawnCenter = opt.camPos;
    else if (m_dimension == Dimension::Surface) m_spawnCenter = Vec3(0.0f, 100.0f, 0.0f);
    else m_spawnCenter = m_world->Generator().FindArrival(0, 0, true);

    BuildContext(nullptr, 0.0f);
    for (auto& s : m_systems) s->Init(m_ctx);
    return true;
}

void Game::CreateWorld(Dimension d, bool keepCurrentEdits)
{
    if (m_world)
    {
        if (keepCurrentEdits)
        {
            std::vector<BlockEdit>& store = m_dimensionEdits[static_cast<int>(m_dimension)];
            store.clear();
            m_world->ExportEdits(store);
        }
        m_world.reset();
    }
    if (m_renderer) m_renderer->ClearChunkMeshes();
    m_entities.Clear();
    m_targetEntity = nullptr;
    m_dimension = d;
    m_world = std::make_unique<World>(m_opt.seed, m_opt.renderDistance, d);
    auto it = m_dimensionEdits.find(static_cast<int>(d));
    if (it != m_dimensionEdits.end())
    {
        m_world->ImportEdits(it->second);
        m_dimensionEdits.erase(it);
    }
}

bool Game::SpawnAreaReady() const
{
    ChunkCoord sc = ChunkCoordFromBlock(FloorToInt(m_spawnCenter.x), FloorToInt(m_spawnCenter.z));
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            if (!m_world->IsChunkLoaded({sc.x + dx, sc.z + dz})) return false;
    return true;
}

void Game::Start()
{
    bool loaded = !m_opt.loadSlot.empty() && Load(m_opt.loadSlot);
    if (!loaded)
    {
        const int sx = FloorToInt(m_spawnCenter.x), sz = FloorToInt(m_spawnCenter.z);
        if (m_opt.cameraOverride)
            m_player->SetPose(m_opt.camPos - Vec3(0.0f, 1.62f, 0.0f), m_opt.camYaw, m_opt.camPitch, true);
        else if (m_dimension == Dimension::Surface)
            m_player->Spawn(*m_world, sx, sz);
        else
            m_player->SetPose(m_world->Generator().FindArrival(sx, sz, true), 0.0f, -0.1f, false);
        m_spawnPos = m_player->Position();

        // Starting kit: a few building blocks (tools, seeds and gifts come from the systems' OnNewGame).
        const BlockId kit[] = {BlockId::Planks, BlockId::Cobblestone, BlockId::OakLog, BlockId::Glass, BlockId::Glowstone};
        const int counts[] = {64, 64, 32, 32, 16};
        for (int i = 0; i < 5; ++i)
        {
            ItemId id = Items::ForBlock(kit[i]);
            if (id != ITEM_NONE) m_inventory.Add(id, counts[i]);
        }
        BuildContext(nullptr, 0.0f);
        for (auto& s : m_systems) s->OnNewGame(m_ctx);
    }
    m_started = true;
}

void Game::PumpWorld(const Vec3& center, float dt)
{
    m_world->Update(center, dt);
    std::vector<std::unique_ptr<ChunkMesh>> meshes;
    m_world->TakeReadyMeshes(meshes);
    for (auto& mesh : meshes) m_renderer->UploadChunkMesh(*mesh);
    std::vector<ChunkCoord> unloaded;
    m_world->TakeUnloadedChunks(unloaded);
    for (const auto& c : unloaded) m_renderer->RemoveChunkMesh(c);
}

void Game::HandleKeys(const InputState& input)
{
    // Debug / system keys (work with menus open too).
    if (input.keyPressed[K_F1]) m_hudVisible = !m_hudVisible;
    if (input.keyPressed[K_F3]) m_hudDebug = !m_hudDebug;
    if (input.keyPressed[K_F6]) m_player->SetFlying(!m_player->IsFlying());
    if (input.keyPressed[K_F7])
    {
        m_weather->Cycle();
        LogInfo("Weather: %s", m_weather->Name());
    }
    if (input.keyPressed[K_F8]) m_audio->SetMuted(!m_audio->IsMuted());
    if (input.keyPressed[K_F9]) Save("quicksave");
    if (input.keyPressed[K_F10]) Load("quicksave");
    if (input.keyPressed[K_PRIOR]) m_world->SetRenderDistance(m_world->RenderDistance() + 2);
    if (input.keyPressed[K_NEXT]) m_world->SetRenderDistance(std::max(2, m_world->RenderDistance() - 2));
    if (input.keyPressed['P']) m_freezeTime = !m_freezeTime;
    m_fastForward = input.keyDown['T'];
}

void Game::Update(const InputState& input, float dt, int screenW, int screenH)
{
    m_time += dt;
    BuildContext(&input, dt);
    m_ctx.screenW = screenW;
    m_ctx.screenH = screenH;

    // ---- UI: the open screen gets the input; otherwise the game keys ----
    const bool uiWasOpen = m_ui.IsOpen();
    m_ui.Update(m_ctx, input, dt);
    HandleKeys(input);
    if (!uiWasOpen && !m_ui.IsOpen())
    {
        struct KeyScreen
        {
            int key;
            const char* screen;
        };
        static const KeyScreen keyScreens[] = {{'E', "inventory"}, {'M', "map"}, {'J', "quests"}, {'C', "collections"},
                                               {K_ESC, "pause"}};
        for (const auto& ks : keyScreens)
            if (input.keyPressed[ks.key] && !m_ui.OpenByName(ks.screen, m_ctx) && ks.key != K_ESC)
                m_ui.Toast(std::string("The ") + ks.screen + " is not available yet", 0xFF80C0FFu);
        for (int i = 0; i < Inventory::HOTBAR; ++i)
            if (input.keyPressed['1' + i]) m_inventory.Select(i);
        if (input.wheelSteps != 0) m_inventory.Select(m_inventory.SelectedIndex() - input.wheelSteps);
    }
    const bool paused = m_ui.PausesGame();
    const float simDt = paused ? 0.0f : dt;
    m_player->SetInputLocked(m_ui.IsOpen());

    // ---- Stats timers ----
    m_stats.invuln = std::max(0.0f, m_stats.invuln - simDt);
    m_stats.hurtFlash = std::max(0.0f, m_stats.hurtFlash - dt * 2.5f);
    m_shake = std::max(0.0f, m_shake - dt * 2.5f);
    m_useCooldown = std::max(0.0f, m_useCooldown - simDt);
    m_travelCooldown = std::max(0.0f, m_travelCooldown - simDt);

    // ---- Player and world ----
    m_player->Update(*m_world, *m_particles, input, simDt);
    m_player->SetSpeedMultiplier(1.0f); // systems may lower/raise it again for the next frame
    const Vec3 eye = EyePosition();
    m_region = m_world->GetRegion(FloorToInt(eye.x), FloorToInt(eye.y), FloorToInt(eye.z));
    PumpWorld(eye, simDt);
    AdvanceTime(simDt);
    m_weather->Update(simDt);
    ComputeEnvironment(dt);

    // ---- Interaction target: an entity closer than the targeted block ----
    m_entities.ForEach([](Entity& e) { e.highlighted = false; });
    float entT = 0.0f;
    m_targetEntity = m_ui.IsOpen() ? nullptr
                                   : m_entities.Raycast(eye, m_player->LookDir(), ENTITY_REACH,
                                                        KIND_ALL & ~(KindBit(EntityKind::Effect) | KindBit(EntityKind::Projectile)),
                                                        &entT);
    if (m_targetEntity && m_player->HasTarget() && m_player->TargetDistance() < entT) m_targetEntity = nullptr;
    if (m_targetEntity) m_targetEntity->highlighted = true;

    audioMood = AudioMood{};
    BuildContext(&input, simDt);
    if (!m_ui.IsOpen() && input.captured && !paused) HandleUse(input);

    // ---- Entities and systems ----
    m_entities.Update(m_ctx, m_player->Position(), simDt);
    for (auto& s : m_systems) s->Update(m_ctx, simDt);
    const std::vector<GameEvent>& events = m_events.Flip();
    for (const auto& e : events)
    {
        if (e.type == GameEventType::ItemGained && e.item != ITEM_NONE) m_collections.Discover(Items::Get(e.item).key);
        if (e.type == GameEventType::LandmarkDiscovered) m_collections.landmarks.insert(static_cast<uint32_t>(e.id));
        for (auto& s : m_systems) s->OnEvent(m_ctx, e);
    }
    CheckRifts();
    if (m_stats.health <= 0.0f && !m_stats.fainted) Faint();

    // ---- Particles and audio ----
    ParticleEnv pe;
    pe.timeOfDay = m_calendar.timeOfDay;
    pe.rain = m_weather->Rain() * (1.0f - m_snowy);
    pe.snowfall = m_weather->Rain() * m_snowy;
    pe.wind = m_wind;
    pe.windStrength = m_windStrength;
    pe.seasonPhase = m_calendar.SeasonPhase();
    pe.region = m_region;
    pe.dimension = m_dimension;
    pe.playerPos = m_player->Position();
    pe.playerVel = m_player->Velocity();
    m_particles->SetEnvironment(pe);
    m_particles->Update(*m_world, eye, simDt);

    AudioFrame af;
    af.timeOfDay = m_calendar.timeOfDay;
    af.masterVolume = masterVolume;
    af.rain = pe.rain;
    af.snowfall = pe.snowfall;
    af.lightning = m_weather->Lightning();
    af.underwater = m_player->IsEyeUnderwater(*m_world);
    af.region = static_cast<int>(m_region);
    af.dimension = static_cast<int>(m_dimension);
    af.season = static_cast<int>(m_calendar.season);
    af.danger = audioMood.danger;
    af.inVillage = audioMood.inVillage;
    af.bossFight = audioMood.bossFight;
    af.indoors = audioMood.indoors;
    af.uiOpen = m_ui.IsOpen();
    af.musicOverride = audioMood.musicOverride;
    m_audio->SetMusicVolume(musicVolume);
    m_audio->SetSfxVolume(sfxVolume);
    m_audio->Update(*m_world, *m_player, *m_particles, af, dt);
}

void Game::HandleUse(const InputState& input)
{
    for (int b = 0; b < 2; ++b)
    {
        const bool pressed = input.mousePressed[b], held = input.mouseDown[b];
        if (!pressed && !held) continue;
        UseAction u;
        u.button = b;
        u.pressed = pressed;
        u.held = held;
        u.stack = &m_inventory.Selected();
        u.item = u.stack->Empty() ? ITEM_NONE : u.stack->id;
        u.entity = m_targetEntity;
        u.hasBlock = m_player->HasTarget() && !m_targetEntity;
        u.block[0] = m_player->TargetX(), u.block[1] = m_player->TargetY(), u.block[2] = m_player->TargetZ();
        u.normal[0] = m_player->TargetNormalX(), u.normal[1] = m_player->TargetNormalY(),
        u.normal[2] = m_player->TargetNormalZ();
        u.eye = EyePosition();
        u.dir = m_player->LookDir();
        bool consumed = false;
        for (auto& s : m_systems)
            if (s->OnUse(m_ctx, u))
            {
                consumed = true;
                break;
            }
        if (!consumed) DefaultUse(u);
    }
}

void Game::DefaultUse(UseAction& u)
{
    if (!u.pressed && m_useCooldown > 0.0f) return;
    if (u.pressed && m_useCooldown > 0.15f) return;
    const ItemDef& def = Items::Get(u.item);
    if (u.button == 0)
    {
        if (u.entity)
        {
            DamageInfo d;
            d.amount = std::max(1.0f, def.damage);
            d.from = u.eye;
            d.fromPlayer = true;
            u.entity->OnHit(m_ctx, d);
            PostSound("combat.hit", u.entity->Center());
            m_useCooldown = 0.45f;
            return;
        }
        if (u.hasBlock)
        {
            BlockId broken = m_player->BreakTarget(*m_world, *m_particles);
            if (broken != BlockId::Air)
            {
                ItemId it = Items::ForBlock(broken);
                if (it != ITEM_NONE) GiveItem(it, 1, false);
                GameEvent e;
                e.type = GameEventType::BlockBroken;
                e.id = static_cast<int64_t>(broken);
                e.x = static_cast<float>(u.block[0]), e.y = static_cast<float>(u.block[1]), e.z = static_cast<float>(u.block[2]);
                m_ctx.Post(e);
            }
            m_useCooldown = 0.25f;
        }
        return;
    }
    // Secondary: interact, eat, place.
    if (u.entity && u.pressed && u.entity->Interact(m_ctx)) return;
    if ((def.flags & ITEMF_EDIBLE) && u.pressed && !u.stack->Empty())
    {
        HealPlayer(def.health, def.energy);
        m_ctx.Post(GameEventType::ItemUsed, def.key, 0, u.item);
        m_inventory.ConsumeSelected(1);
        PostUiSound("item.eat");
        m_useCooldown = 0.5f;
        return;
    }
    if (def.placesBlock != BlockId::Air && u.hasBlock && !u.stack->Empty())
    {
        if (m_player->PlaceAtTarget(*m_world, def.placesBlock))
        {
            m_inventory.ConsumeSelected(1);
            GameEvent e;
            e.type = GameEventType::BlockPlaced;
            e.id = static_cast<int64_t>(def.placesBlock);
            e.item = u.item;
            m_ctx.Post(e);
        }
        m_useCooldown = 0.25f;
    }
}

void Game::AdvanceTime(float dt)
{
    float tod = m_calendar.timeOfDay;
    const float before = tod;
    if (!m_freezeTime) tod += dt / Calendar::DAY_LENGTH_SECONDS;
    if (m_fastForward) tod += dt * 0.05f;
    bool wrapped = tod >= 1.0f;
    tod -= std::floor(tod);
    m_calendar.timeOfDay = tod;
    const bool crossedMorning = wrapped ? (before < 0.25f || tod >= 0.25f) : (before < 0.25f && tod >= 0.25f);
    if (crossedMorning && dt > 0.0f) StartNewDay();
}

void Game::StartNewDay()
{
    const Season prev = m_calendar.season;
    m_calendar.NextDay();
    m_ctx.Post(GameEventType::DayStarted, {}, m_calendar.TotalDays());
    if (m_calendar.season != prev)
    {
        m_ctx.Post(GameEventType::SeasonStarted, SeasonName(m_calendar.season), static_cast<int>(m_calendar.season));
        m_ui.Toast(std::string(SeasonName(m_calendar.season)) + " has arrived!", 0xFF9EE6FFu, 5.0f);
    }
    m_stats.energy = m_stats.maxEnergy;
}

void Game::SleepUntilMorning()
{
    if (m_calendar.timeOfDay > 0.25f) StartNewDay(); // after 6:00: wake up tomorrow; before 6:00: today
    m_calendar.timeOfDay = 0.25f;
    m_stats.health = m_stats.maxHealth;
    m_stats.energy = m_stats.maxEnergy;
    Save("autosave");
}

// Weather fog density of the current frame (set by ComputeEnvironment, added by FogAmount).
static float g_weatherFog = 0.0f;

void Game::ComputeEnvironment(float dt)
{
    const bool surface = m_dimension == Dimension::Surface;
    const bool outdoors = surface && m_region != Region::Caves;
    const float p = m_calendar.SeasonPhase();
    // The weather picks its next state from the season and the region we stand in.
    m_weather->SetClimate(m_region, p, m_dimension);
    // Precipitation falls as snow in cold regions, in winter and during snow weather anywhere on the surface.
    const bool cold = surface && (IsColdRegion(m_region) || m_calendar.season == Season::Winter ||
                                  m_weather->Kind() == WeatherKind::Snow);
    m_snowy = Approach(m_snowy, cold ? 1.0f : 0.0f, 0.5f, dt);
    g_weatherFog = outdoors ? m_weather->Fog() : 0.0f;

    // Seasonal snow cover: builds up entering winter and melts as spring arrives.
    float cover = p < 3.5f ? SmoothStep(2.85f, 3.0f, p) : 1.0f - SmoothStep(3.85f, 4.0f, p);
    if (!surface) cover = 0.0f;
    m_snowCover = Approach(m_snowCover, cover, 0.2f, dt);

    // Heat haze: deserts at midday, the magma depths always.
    const float noon = SmoothStep(0.35f, 0.5f, m_calendar.timeOfDay) * (1.0f - SmoothStep(0.6f, 0.75f, m_calendar.timeOfDay));
    float heat = m_dimension == Dimension::Magma ? 1.0f
                 : (surface && IsHotRegion(m_region) ? noon * (1.0f - m_weather->Rain()) * (1.0f - 0.6f * m_weather->Sand()) : 0.0f);
    m_heat = Approach(m_heat, heat, 0.5f, dt);

    // Wind: slowly veering direction; stronger in rain and storms.
    const float a = 0.7f + 0.6f * std::sin(m_time * 0.013f) + 0.3f * std::sin(m_time * 0.041f);
    m_wind = Vec3(std::cos(a), 0.0f, std::sin(a));
    // The weather adds its own wind (rain, storms, blizzards, sandstorms); open country is breezier, and
    // gusts come and go.
    float strength = 0.25f + 0.15f * std::sin(m_time * 0.11f) + m_weather->Windiness();
    switch (m_region)
    {
    case Region::Desert:
    case Region::Ocean:
    case Region::Beach: strength += 0.08f; break;
    case Region::Mountains:
    case Region::SnowyPeaks: strength += 0.12f; break;
    default: break;
    }
    const float gust = std::max(0.0f, std::sin(m_time * 0.31f) * std::sin(m_time * 0.17f + 1.3f));
    strength += 0.25f * gust * gust;
    m_windStrength = Saturate(strength);

    // Extras the particle system needs: fog banks, blowing sand, freezing air (breath), where we look.
    ParticleWeatherExtras ext;
    ext.fog = g_weatherFog;
    ext.sandstorm = outdoors ? m_weather->Sand() : 0.0f;
    ext.cold = outdoors ? m_snowy : 0.0f;
    ext.look = m_player->LookDir();
    m_particles->SetWeatherExtras(ext);
}

static float FogAmount(Region region, float tod, float rain)
{
    float dawn = SmoothStep(0.18f, 0.25f, tod) * (1.0f - SmoothStep(0.3f, 0.38f, tod));
    float base = region == Region::Swamp ? 0.45f : 0.0f;
    return Saturate(base + dawn * 0.35f + rain * 0.25f + g_weatherFog * 0.7f);
}

void Game::CheckRifts()
{
    if (m_travelCooldown > 0.0f) return;
    const Vec3 p = m_player->Position();
    if (p.y < 2.0f && DimensionBelow(m_dimension) != m_dimension) TravelTo(DimensionBelow(m_dimension), true);
    else if (p.y > 250.0f && DimensionAbove(m_dimension) != m_dimension) TravelTo(DimensionAbove(m_dimension), false);
}

void Game::TravelTo(Dimension d, bool fromAbove)
{
    Vec3 p = m_player->Position();
    TravelTo(d, fromAbove, FloorToInt(p.x), FloorToInt(p.z));
}

void Game::TravelTo(Dimension d, bool fromAbove, int x, int z)
{
    if (d == m_dimension) return;
    LogInfo("Travelling to %s", DimensionName(d));
    CreateWorld(d);
    Vec3 arrival = m_world->Generator().FindArrival(x, z, fromAbove);
    m_player->SetPose(arrival, m_player->Yaw(), 0.0f, false);
    m_spawnCenter = arrival;
    m_travelCooldown = 3.0f;
    BuildContext(m_ctx.input, 0.0f);
    for (auto& s : m_systems) s->OnDimensionChanged(m_ctx);
    m_ctx.Post(GameEventType::DimensionEntered, DimensionName(d), static_cast<int>(d));
    m_ui.Toast(DimensionName(d), 0xFFFFE0A0u, 4.0f);
    PostUiSound("world.rift");
}

void Game::Teleport(const Vec3& feet, float yaw)
{
    m_player->SetPose(feet, yaw, 0.0f, false);
}

int Game::GiveItem(ItemId id, int count, bool toast)
{
    if (id == ITEM_NONE || count <= 0) return count;
    const int leftover = m_inventory.Add(id, count);
    const int added = count - leftover;
    const ItemDef& def = Items::Get(id);
    if (added > 0)
    {
        m_ctx.Post(GameEventType::ItemGained, def.key, 0, id, added);
        if (toast)
        {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "+%d %s", added, def.name.c_str());
            m_ui.Toast(buf);
            PostUiSound("item.pickup", 0.7f);
        }
    }
    if (leftover > 0) m_ui.Toast("Your bag is full!", 0xFF8080FFu);
    return leftover;
}

void Game::HurtPlayer(float amount, const Vec3& from, float knockback)
{
    if (m_stats.invuln > 0.0f || m_stats.fainted || amount <= 0.0f) return;
    if (auto* combat = dynamic_cast<ICombat*>(FindSystem("CombatSystem")))
        amount *= 1.0f - std::clamp(combat->PlayerDefense(m_ctx), 0.0f, 0.8f);
    m_stats.health = std::max(0.0f, m_stats.health - amount);
    m_stats.invuln = 0.6f;
    m_stats.hurtFlash = 1.0f;
    AddShake(0.35f + amount / 40.0f);
    Vec3 away = m_player->Position() - from;
    away.y = 0.0f;
    away = Normalize(away);
    m_player->ApplyImpulse(away * knockback + Vec3(0.0f, knockback * 0.5f, 0.0f));
    PostUiSound("combat.hurt");
    m_ctx.Post(GameEventType::PlayerHurt, {}, static_cast<int64_t>(amount + 0.5f));
}

void Game::HealPlayer(float hp, float energy)
{
    m_stats.health = std::min(m_stats.maxHealth, m_stats.health + hp);
    m_stats.energy = std::min(m_stats.maxEnergy, m_stats.energy + energy);
}

Vec3 Game::HomePosition() const
{
    if (m_homeKnown) return m_homePos;
    if (m_dimension == Dimension::Surface)
    {
        std::vector<StructureInfo> found;
        m_world->FindStructures(FloorToInt(m_spawnPos.x) - 768, FloorToInt(m_spawnPos.z) - 768,
                                FloorToInt(m_spawnPos.x) + 768, FloorToInt(m_spawnPos.z) + 768, found);
        for (const auto& s : found)
            if (s.type == StructureType::PlayerHome)
                if (const StructureAnchor* bed = s.FindAnchor("bed"))
                {
                    Game* self = const_cast<Game*>(this);
                    self->m_homePos = Vec3(bed->x + 0.5f, static_cast<float>(bed->y) + 0.01f, bed->z + 0.5f);
                    self->m_homeKnown = true;
                    return m_homePos;
                }
    }
    return m_spawnPos;
}

void Game::Faint()
{
    m_stats.fainted = true;
    m_ctx.Post(GameEventType::PlayerFainted);
    PostUiSound("combat.faint");
    const int penalty = std::min(m_stats.coins / 10, 1000);
    m_stats.coins -= penalty;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "You fainted... a kind villager carried you home (-%d coins)", penalty);
    m_ui.Toast(buf, 0xFFA0A0FFu, 6.0f);
    if (m_dimension != Dimension::Surface)
    {
        Vec3 h = m_spawnPos;
        TravelTo(Dimension::Surface, false, FloorToInt(h.x), FloorToInt(h.z));
    }
    Teleport(HomePosition(), m_player->Yaw());
    m_stats.health = m_stats.maxHealth * 0.5f;
    m_stats.energy = m_stats.maxEnergy * 0.5f;
    m_stats.invuln = 3.0f;
    m_stats.fainted = false;
}

void Game::BuildFrame(FrameParams& fp, float realTime, float fps, float frameMs)
{
    const Vec3 eye = EyePosition();
    // Screen shake: small decaying yaw/pitch jitter.
    const float s = m_shake * m_shake;
    const float shakeYaw = s * 0.03f * std::sin(m_time * 71.0f) + s * 0.015f * std::sin(m_time * 113.0f);
    const float shakePitch = s * 0.03f * std::sin(m_time * 89.0f + 1.3f);

    fp.eye = eye;
    fp.yaw = m_player->Yaw() + shakeYaw;
    fp.pitch = m_player->Pitch() + shakePitch;
    fp.fovY = m_player->FovY();
    fp.time = realTime;
    fp.timeOfDay = m_calendar.timeOfDay;
    fp.underwater = m_player->IsEyeUnderwater(*m_world);
    fp.hasSelection = m_player->HasTarget() && !m_targetEntity && !m_ui.IsOpen();
    fp.selection[0] = m_player->TargetX();
    fp.selection[1] = m_player->TargetY();
    fp.selection[2] = m_player->TargetZ();
    fp.renderDistanceChunks = m_world->RenderDistance();
    fp.rain = m_weather->Rain() * (1.0f - m_snowy);
    fp.snowfall = m_weather->Rain() * m_snowy;
    fp.wetness = m_weather->Wetness() * (1.0f - 0.7f * m_snowy);
    fp.cloudCover = m_weather->CloudCover();
    fp.lightning = m_weather->Lightning();
    fp.dimension = m_dimension;
    fp.seasonPhase = m_calendar.SeasonPhase();
    fp.snowCover = m_snowCover;
    // no dawn mist / weather fog underground (it piles up as height fog far below sea level)
    fp.fog = m_region == Region::Caves ? 0.0f : FogAmount(m_region, m_calendar.timeOfDay, m_weather->Rain());
    fp.heat = m_heat;
    fp.damageFlash = m_stats.hurtFlash;
    fp.region = m_region;

    HudData& hud = fp.hud;
    hud.visible = m_hudVisible;
    for (int i = 0; i < Inventory::HOTBAR; ++i)
    {
        const ItemStack& st = m_inventory.Slot(i);
        const ItemDef& d = Items::Get(st.Empty() ? ITEM_NONE : st.id);
        hud.hotbar[i] = d.iconBlock != BlockId::Air ? d.iconBlock : d.placesBlock;
    }
    hud.hotbarSlot = m_inventory.SelectedIndex();
    hud.showDebug = m_hudDebug;
    hud.fps = fps;
    hud.frameMs = frameMs;
    hud.position = m_player->Position();
    hud.yaw = m_player->Yaw();
    hud.pitch = m_player->Pitch();
    hud.timeOfDay = m_calendar.timeOfDay;
    hud.biome = m_hudDebug ? m_world->GetBiomeName(FloorToInt(eye.x), FloorToInt(eye.z)) : "";
    hud.weather = m_snowy > 0.5f && m_weather->Rain() > 0.05f ? "Snow" : m_weather->Name();
    hud.renderDistance = m_world->RenderDistance();
    hud.pendingWork = m_world->PendingWork();
    hud.particleCount = static_cast<int>(m_particles->GetParticles().size());
    hud.flying = m_player->IsFlying();
    hud.underwater = fp.underwater;
    hud.seed = m_opt.seed;
    hud.time = realTime;

    // ---- World geometry from entities and systems (view-culled) ----
    m_render.Clear();
    const float aspect = static_cast<float>(std::max(1, m_ctx.screenW)) / static_cast<float>(std::max(1, m_ctx.screenH));
    const float halfV = fp.fovY * 0.5f;
    const float halfH = std::atan(std::tan(halfV) * aspect);
    const float half = std::min(std::max(halfV, halfH) * 1.1f, 1.5f);
    m_entities.CollectRender(m_ctx, eye, ForwardFromYawPitch(fp.yaw, fp.pitch), std::cos(half), RENDER_ENTITY_DISTANCE,
                             m_render);
    for (auto& sys : m_systems) sys->CollectRender(m_ctx, m_render);
    fp.boxes = &m_render.boxes;
    fp.lights = &m_render.lights;

    // ---- 2D UI ----
    m_uiList.Clear();
    if (m_hudVisible)
        for (auto& sys : m_systems) sys->DrawHud(m_ctx, m_uiList);
    m_ui.Draw(m_ctx, m_uiList, m_ctx.screenW, m_ctx.screenH);
    fp.ui = &m_uiList;
}

// ---- Save / load ----
bool Game::Save(const std::string& slot)
{
    SaveWriter w;
    w.BeginSection("game");
    w.U32(m_opt.seed);
    w.U8(static_cast<uint8_t>(m_dimension));
    const Vec3 p = m_player->Position();
    w.F32(p.x), w.F32(p.y), w.F32(p.z);
    w.F32(m_player->Yaw()), w.F32(m_player->Pitch());
    w.I32(m_calendar.day), w.U8(static_cast<uint8_t>(m_calendar.season)), w.I32(m_calendar.year);
    w.F32(m_calendar.timeOfDay);
    w.F32(m_stats.health), w.F32(m_stats.maxHealth), w.F32(m_stats.energy), w.F32(m_stats.maxEnergy);
    w.I32(m_stats.coins);
    w.F32(m_spawnPos.x), w.F32(m_spawnPos.y), w.F32(m_spawnPos.z);
    w.U8(static_cast<uint8_t>(m_weather->Kind()));
    w.EndSection();

    w.BeginSection("inventory");
    m_inventory.Save(w);
    w.EndSection();

    w.BeginSection("collections");
    w.I32(static_cast<int32_t>(m_collections.discovered.size()));
    for (const auto& k : m_collections.discovered) w.Str(k);
    w.I32(static_cast<int32_t>(m_collections.donated.size()));
    for (const auto& k : m_collections.donated) w.Str(k);
    w.I32(static_cast<int32_t>(m_collections.landmarks.size()));
    for (uint32_t id : m_collections.landmarks) w.U32(id);
    w.EndSection();

    w.BeginSection("world");
    std::map<int, std::vector<BlockEdit>> all = m_dimensionEdits;
    m_world->ExportEdits(all[static_cast<int>(m_dimension)]);
    w.I32(static_cast<int32_t>(all.size()));
    for (const auto& [dim, edits] : all)
    {
        w.I32(dim);
        w.I32(static_cast<int32_t>(edits.size()));
        for (const auto& e : edits)
        {
            w.I32(e.x), w.I32(e.y), w.I32(e.z);
            w.U8(static_cast<uint8_t>(e.id)), w.U8(e.meta);
        }
    }
    w.EndSection();

    for (const auto& s : m_systems)
    {
        w.BeginSection(std::string("sys.") + s->Name());
        s->Save(w);
        w.EndSection();
    }
    const std::string path = SaveDirectory() + slot + ".sav";
    const bool ok = w.WriteFile(path);
    LogInfo("%s %s", ok ? "Saved" : "FAILED to save", path.c_str());
    m_ui.Toast(ok ? "Game saved" : "Could not save the game", ok ? 0xFFB0FFB0u : 0xFF8080FFu);
    return ok;
}

bool Game::Load(const std::string& slot)
{
    const std::string path = SaveDirectory() + slot + ".sav";
    SaveReader r;
    if (!r.ReadFile(path) || !r.OpenSection("game"))
    {
        LogInfo("No save at %s", path.c_str());
        m_ui.Toast("No saved game found", 0xFF8080FFu);
        return false;
    }
    m_opt.seed = r.U32();
    const Dimension dim = static_cast<Dimension>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(Dimension::Count) - 1));
    Vec3 p;
    p.x = r.F32(), p.y = r.F32(), p.z = r.F32();
    const float yaw = r.F32(), pitch = r.F32();
    m_calendar.day = r.I32();
    m_calendar.season = static_cast<Season>(r.U8() & 3);
    m_calendar.year = r.I32();
    m_calendar.timeOfDay = r.F32();
    m_stats.health = r.F32(), m_stats.maxHealth = r.F32(), m_stats.energy = r.F32(), m_stats.maxEnergy = r.F32();
    m_stats.coins = r.I32();
    m_spawnPos.x = r.F32(), m_spawnPos.y = r.F32(), m_spawnPos.z = r.F32();
    m_weather->Set(static_cast<WeatherKind>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(WeatherKind::Count) - 1)), true);
    m_homeKnown = false;

    if (r.OpenSection("inventory")) m_inventory.Load(r);
    if (r.OpenSection("collections"))
    {
        m_collections = Collections{};
        int n = r.I32();
        for (int i = 0; i < n && r.Ok(); ++i) m_collections.discovered.insert(r.Str());
        n = r.I32();
        for (int i = 0; i < n && r.Ok(); ++i) m_collections.donated.insert(r.Str());
        n = r.I32();
        for (int i = 0; i < n && r.Ok(); ++i) m_collections.landmarks.insert(r.U32());
    }
    m_dimensionEdits.clear();
    if (r.OpenSection("world"))
    {
        int dims = r.I32();
        for (int d = 0; d < dims && r.Ok(); ++d)
        {
            int id = r.I32();
            int n = r.I32();
            std::vector<BlockEdit>& v = m_dimensionEdits[id];
            v.reserve(static_cast<size_t>(std::max(0, n)));
            for (int i = 0; i < n && r.Ok(); ++i)
            {
                BlockEdit e;
                e.x = r.I32(), e.y = r.I32(), e.z = r.I32();
                e.id = static_cast<BlockId>(r.U8());
                e.meta = r.U8();
                v.push_back(e);
            }
        }
    }
    CreateWorld(dim, false);
    m_player->SetPose(p, yaw, pitch, false);
    m_spawnCenter = p;
    m_travelCooldown = 2.0f;

    BuildContext(m_ctx.input, 0.0f);
    for (auto& s : m_systems)
        if (r.OpenSection(std::string("sys.") + s->Name())) s->Load(r, m_ctx);
    for (auto& s : m_systems) s->OnDimensionChanged(m_ctx);
    LogInfo("Loaded %s", path.c_str());
    m_ui.Toast("Game loaded", 0xFFB0FFB0u);
    return true;
}

void Game::Shutdown()
{
    if (m_audio) m_audio->Shutdown();
    m_systems.clear();
    m_entities.Clear();
    m_world.reset();
    m_audio.reset();
}
