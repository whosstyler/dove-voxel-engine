// Procedural audio: XAudio2 output fed by a synthesis thread (AudioSynth), driven by what the world around the
// player looks like. The render thread only does a little world sampling per frame and posts parameters.
#include "audio/Audio.h"

#include <windows.h>
#include <xaudio2.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#include "audio/AudioSynth.h"
#include "core/Log.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "world/Block.h"
#include "world/World.h"

namespace
{
using audio::Material;
using audio::SfxEvent;
using audio::SfxKind;
using audio::SynthParams;

constexpr int SCAN_RADIUS = 48;                          // horizontal radius of the water scan (blocks)
constexpr int SCAN_WIDTH = 2 * SCAN_RADIUS + 1;
constexpr int SCAN_COLUMNS = SCAN_WIDTH * SCAN_WIDTH;
constexpr float BIOME_RADIUS = 24.0f;                    // columns this close count for the surface-type census
constexpr int MAX_FALL_WALK = 96;
constexpr int ROOF_CHECK_HEIGHT = 48;

constexpr int BLOCK_FRAMES = 512;  // ~11.6 ms per submitted buffer
constexpr int QUEUED_BUFFERS = 4;  // ~46 ms of latency
constexpr int RING_BUFFERS = 8;

float Sat(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float Smoothstep(float a, float b, float x)
{
    float t = Sat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

Material MaterialOf(BlockId id)
{
    switch (id)
    {
    case BlockId::Grass:
    case BlockId::OakLeaves:
    case BlockId::BirchLeaves:
    case BlockId::SpruceLeaves:
    case BlockId::TallGrass:
    case BlockId::FlowerRed:
    case BlockId::FlowerYellow: return Material::Grass;
    case BlockId::Dirt:
    case BlockId::Clay: return Material::Dirt;
    case BlockId::Sand: return Material::Sand;
    case BlockId::Gravel: return Material::Gravel;
    case BlockId::Snow:
    case BlockId::SnowyGrass: return Material::Snow;
    case BlockId::OakLog:
    case BlockId::BirchLog:
    case BlockId::SpruceLog:
    case BlockId::Planks:
    case BlockId::Cactus: return Material::Wood;
    case BlockId::Water: return Material::Water;
    case BlockId::Glass:
    case BlockId::Ice: return Material::Glass;
    case BlockId::Air: return Material::Dirt;
    default: break;
    }
    // Blocks added later: plants and foliage are soft, everything else hard.
    const BlockInfo& bi = GetBlockInfo(id);
    if (bi.render == RenderType::Cross || bi.waving) return Material::Grass;
    return Material::Stone;
}

// Accumulates what the periodic world scan sees. Positions are weighted sums (divide by the weight sum).
struct Scan
{
    double fallW = 0, fallWc = 0, fallX = 0, fallY = 0, fallZ = 0;
    double babW = 0, babWc = 0, babX = 0, babZ = 0;
    double lapW = 0, lapWc = 0, lapX = 0, lapZ = 0;
    int total = 0, tree = 0, grass = 0, sand = 0, snow = 0, water = 0;
};

// Result of a finished scan cycle.
struct Census
{
    bool valid = false;
    float fall = 0, babble = 0, lap = 0;                 // loudness 0..1
    bool hasFall = false, hasBab = false, hasLap = false;
    Vec3 fallPos, babPos, lapPos;
    float tree = 0, grass = 0, sand = 0, snow = 0, water = 0; // fractions of the surface within BIOME_RADIUS
};
} // namespace

struct AudioSystem::Impl
{
    // ---- device / thread ----
    bool ready = false;
    bool comInit = false;
    bool logOn = false;
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* source = nullptr;
    std::thread thread;
    std::atomic<bool> run{false};
    std::atomic<bool> muted{false};

    struct Cmd
    {
        enum Type { Sfx, Thunder } type = Sfx;
        SfxEvent sfx;
        float delay = 0, dist = 0, strength = 1;
    };
    std::mutex mtx;
    SynthParams pending;
    std::vector<Cmd> cmds;
    audio::Synth synth; // owned by the audio thread once it runs

    // ---- main-thread state ----
    uint32_t eventCursor = 0;
    bool footLeft = false;
    float lastLightning = 0.0f;
    uint32_t rng = 0xA5F1C3D7u;
    int scanIndex = 0;
    int scanCx = 0, scanCz = 0;
    Vec3 scanEye;
    Scan acc;
    Census census;
    float cover = 0.0f;
    float logTimer = 0.0f;

    float R01()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng >> 8) * (1.0f / 16777216.0f);
    }

    bool Init();
    void Shutdown();
    void ThreadMain();
    void Post(const Cmd& c)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (cmds.size() < 256) cmds.push_back(c);
    }

    void ScanColumn(const World& world, int x, int z);
    void ScanSome(const World& world, int count);
    void Publish();
    float RoofCover(const World& world, const Vec3& eye) const;
    void HandleEvents(const Player& player, const Vec3& eye);
    void Update(const World& world, const Player& player, const AudioFrame& frame, float dt);
};

bool AudioSystem::Impl::Init()
{
    if (ready) return true;
    logOn = std::getenv("VOXEL_AUDIO_LOG") != nullptr;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    comInit = SUCCEEDED(hr); // RPC_E_CHANGED_MODE: COM is already up in another mode, which is fine for XAudio2
    hr = XAudio2Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr))
    {
        LogInfo("[audio] XAudio2Create failed (0x%08lx)", static_cast<unsigned long>(hr));
        Shutdown();
        return false;
    }
    hr = xa->CreateMasteringVoice(&master);
    if (FAILED(hr))
    {
        LogInfo("[audio] no audio output device (0x%08lx)", static_cast<unsigned long>(hr));
        Shutdown();
        return false;
    }
    WAVEFORMATEX fmt = {};
    fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = audio::SAMPLE_RATE;
    fmt.wBitsPerSample = 32;
    fmt.nBlockAlign = static_cast<WORD>(fmt.nChannels * fmt.wBitsPerSample / 8);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
    hr = xa->CreateSourceVoice(&source, &fmt);
    if (FAILED(hr))
    {
        LogInfo("[audio] CreateSourceVoice failed (0x%08lx)", static_cast<unsigned long>(hr));
        Shutdown();
        return false;
    }
    pending.master = 0.0f;
    synth.SetParams(pending);
    source->Start(0);
    run = true;
    thread = std::thread([this] { ThreadMain(); });
    ready = true;
    return true;
}

void AudioSystem::Impl::Shutdown()
{
    run = false;
    if (thread.joinable()) thread.join();
    if (source)
    {
        source->Stop(0);
        source->FlushSourceBuffers();
        source->DestroyVoice();
        source = nullptr;
    }
    if (master)
    {
        master->DestroyVoice();
        master = nullptr;
    }
    if (xa)
    {
        xa->Release();
        xa = nullptr;
    }
    if (comInit)
    {
        CoUninitialize();
        comInit = false;
    }
    ready = false;
}

void AudioSystem::Impl::ThreadMain()
{
    std::vector<float> ring(static_cast<size_t>(RING_BUFFERS) * BLOCK_FRAMES * 2, 0.0f);
    int next = 0;
    double logClock = 0.0;
    int blocks = 0;
    float rmsMax = 0.0f;
    while (run)
    {
        XAUDIO2_VOICE_STATE st = {};
        source->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        for (int guard = 0; st.BuffersQueued < static_cast<UINT32>(QUEUED_BUFFERS) && guard < QUEUED_BUFFERS; ++guard)
        {
            {
                std::lock_guard<std::mutex> lock(mtx);
                SynthParams p = pending;
                if (muted) p.master = 0.0f;
                synth.SetParams(p);
                for (const Cmd& c : cmds)
                {
                    if (c.type == Cmd::Sfx)
                        synth.PlaySfx(c.sfx);
                    else
                    {
                        synth.PlayThunder(c.delay, c.dist, c.strength);
                        if (logOn) LogInfo("[audio] thunder voice started: delay %.2fs dist %.2f", c.delay, c.dist);
                    }
                }
                cmds.clear();
            }
            float* buf = &ring[static_cast<size_t>(next) * BLOCK_FRAMES * 2];
            next = (next + 1) % RING_BUFFERS;
            synth.Render(buf, BLOCK_FRAMES);
            XAUDIO2_BUFFER xb = {};
            xb.AudioBytes = BLOCK_FRAMES * 2 * sizeof(float);
            xb.pAudioData = reinterpret_cast<const BYTE*>(buf);
            if (FAILED(source->SubmitSourceBuffer(&xb))) break;
            ++st.BuffersQueued;
            ++blocks;
            rmsMax = std::max(rmsMax, synth.LastRms());
            logClock += static_cast<double>(BLOCK_FRAMES) / audio::SAMPLE_RATE;
        }
        if (logOn && logClock >= 2.0)
        {
            const audio::SynthStats& s = synth.Stats();
            FILETIME ct, et, kt, ut;
            GetThreadTimes(GetCurrentThread(), &ct, &et, &kt, &ut);
            double cpuMs = static_cast<double>((static_cast<uint64_t>(ut.dwHighDateTime) << 32 | ut.dwLowDateTime) +
                                               (static_cast<uint64_t>(kt.dwHighDateTime) << 32 | kt.dwLowDateTime)) /
                           10000.0;
            LogInfo("[audio] blocks %d rmsMax %.3f cpu %.0f ms total | birdCalls %u frogCalls %u thunders %u sfx %u",
                    blocks, rmsMax, cpuMs, s.birdCalls, s.frogCalls, s.thunders, s.sfx);
            logClock = 0.0;
            rmsMax = 0.0f;
        }
        Sleep(4);
    }
}

// Looks at one column: surface census (nearby) and falling / flowing / shore water (up to SCAN_RADIUS).
void AudioSystem::Impl::ScanColumn(const World& world, int x, int z)
{
    if (!world.IsBlockLoaded(x, z)) return;
    int top = world.GetSurfaceHeight(x, z);
    if (top < 0) return;
    const float dx = x + 0.5f - scanEye.x, dz = z + 0.5f - scanEye.z;
    const float h2 = dx * dx + dz * dz;
    BlockId topId = world.GetBlock(x, top, z);

    if (h2 <= BIOME_RADIUS * BIOME_RADIUS)
    {
        BlockId b = topId;
        if (GetBlockInfo(b).render == RenderType::Cross) b = world.GetBlock(x, top - 1, z);
        ++acc.total;
        switch (b)
        {
        case BlockId::OakLeaves:
        case BlockId::BirchLeaves:
        case BlockId::SpruceLeaves: ++acc.tree; break;
        case BlockId::Grass: ++acc.grass; break;
        case BlockId::Sand:
        case BlockId::Sandstone: ++acc.sand; break;
        case BlockId::Snow:
        case BlockId::SnowyGrass:
        case BlockId::Ice: ++acc.snow; break;
        case BlockId::Water: ++acc.water; break;
        default: break;
        }
    }
    if (topId != BlockId::Water) return;

    static const int D[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int y = top, n = 0; y > 0 && n < MAX_FALL_WALK; --y, ++n)
    {
        BlockId id = world.GetBlock(x, y, z);
        if (GetBlockInfo(id).solid) break;
        if (id != BlockId::Water) continue;
        uint8_t meta = world.GetMeta(x, y, z);
        const float dy = y + 0.5f - scanEye.y;
        const float d2 = h2 + dy * dy;
        if (WaterIsFalling(meta))
        {
            double w = 1.0 / (1.0 + d2 / 25.0);
            double wc = w * w;
            acc.fallW += w;
            acc.fallWc += wc;
            acc.fallX += (x + 0.5) * wc;
            acc.fallY += (y + 0.5) * wc;
            acc.fallZ += (z + 0.5) * wc;
            continue;
        }
        BlockId below = world.GetBlock(x, y - 1, z);
        if (below == BlockId::Water && WaterIsFalling(world.GetMeta(x, y - 1, z))) continue; // lip of a waterfall
        if (y == top)
        {
            if (WaterLevel(meta) > 0 && h2 <= 30.0f * 30.0f)
            {
                double w = 1.0 / (1.0 + d2 / 36.0);
                acc.babW += w;
                acc.babWc += w * w;
                acc.babX += (x + 0.5) * w * w;
                acc.babZ += (z + 0.5) * w * w;
            }
            if (h2 <= 22.0f * 22.0f)
            {
                for (const auto& d : D)
                    if (GetBlockInfo(world.GetBlock(x + d[0], y, z + d[1])).solid)
                    {
                        double w = 0.35 / (1.0 + d2 / 64.0);
                        acc.lapW += w;
                        acc.lapWc += w * w;
                        acc.lapX += (x + 0.5) * w * w;
                        acc.lapZ += (z + 0.5) * w * w;
                        break;
                    }
            }
        }
        break;
    }
}

void AudioSystem::Impl::ScanSome(const World& world, int count)
{
    for (int k = 0; k < count; ++k)
    {
        if (scanIndex == 0)
        {
            acc = Scan();
            // The caller keeps scanEye current; the cycle's grid is centred where it started.
            scanCx = FloorToInt(scanEye.x);
            scanCz = FloorToInt(scanEye.z);
        }
        int x = scanCx - SCAN_RADIUS + scanIndex % SCAN_WIDTH;
        int z = scanCz - SCAN_RADIUS + scanIndex / SCAN_WIDTH;
        ScanColumn(world, x, z);
        if (++scanIndex >= SCAN_COLUMNS)
        {
            scanIndex = 0;
            Publish();
        }
    }
}

void AudioSystem::Impl::Publish()
{
    Census c;
    c.valid = true;
    c.fall = 1.0f - std::exp(-static_cast<float>(acc.fallW) / 8.0f);
    c.babble = 1.0f - std::exp(-static_cast<float>(acc.babW) / 10.0f);
    c.lap = 1.0f - std::exp(-static_cast<float>(acc.lapW) / 5.0f);
    if (acc.fallWc > 0)
    {
        c.hasFall = true;
        c.fallPos = Vec3(static_cast<float>(acc.fallX / acc.fallWc), static_cast<float>(acc.fallY / acc.fallWc),
                         static_cast<float>(acc.fallZ / acc.fallWc));
    }
    if (acc.babWc > 0)
    {
        c.hasBab = true;
        c.babPos = Vec3(static_cast<float>(acc.babX / acc.babWc), scanEye.y, static_cast<float>(acc.babZ / acc.babWc));
    }
    if (acc.lapWc > 0)
    {
        c.hasLap = true;
        c.lapPos = Vec3(static_cast<float>(acc.lapX / acc.lapWc), scanEye.y, static_cast<float>(acc.lapZ / acc.lapWc));
    }
    if (acc.total > 0)
    {
        float inv = 1.0f / static_cast<float>(acc.total);
        c.tree = acc.tree * inv;
        c.grass = acc.grass * inv;
        c.sand = acc.sand * inv;
        c.snow = acc.snow * inv;
        c.water = acc.water * inv;
    }
    census = c;
}

// 0 = open sky above the head, 1 = a solid roof (or deep overhang / cave); leaves count a little.
float AudioSystem::Impl::RoofCover(const World& world, const Vec3& eye) const
{
    int x = FloorToInt(eye.x), z = FloorToInt(eye.z);
    int y0 = FloorToInt(eye.y) + 1;
    float cover = 0.0f;
    for (int dy = 0; dy < ROOF_CHECK_HEIGHT; ++dy)
    {
        BlockId id = world.GetBlock(x, y0 + dy, z);
        if (id == BlockId::Air || id == BlockId::Water) continue;
        const BlockInfo& bi = GetBlockInfo(id);
        if (bi.render == RenderType::Cross) continue;
        if (bi.opaque) return 1.0f;
        cover = std::min(0.65f, cover + 0.22f); // foliage / glass
    }
    return cover;
}

void AudioSystem::Impl::HandleEvents(const Player& player, const Vec3& eye)
{
    PlayerEvent evs[16];
    const float yaw = player.Yaw();
    const float rx = std::cos(yaw), rz = -std::sin(yaw);
    for (;;)
    {
        int n = player.CopyEventsSince(eventCursor, evs, 16);
        if (n == 0) break;
        for (int i = 0; i < n; ++i)
        {
            const PlayerEvent& e = evs[i];
            Cmd c;
            c.type = Cmd::Sfx;
            SfxEvent& s = c.sfx;
            s.mat = MaterialOf(e.block);
            Vec3 rel = e.pos - eye;
            float hd = std::sqrt(rel.x * rel.x + rel.z * rel.z);
            float pan = hd > 0.5f ? (rel.x * rx + rel.z * rz) / hd : 0.0f;
            float dist = std::sqrt(hd * hd + rel.y * rel.y);
            switch (e.type)
            {
            case PlayerEventType::Footstep:
                s.kind = SfxKind::Step;
                s.gain = e.strength;
                footLeft = !footLeft;
                s.pan = footLeft ? -0.12f : 0.12f;
                break;
            case PlayerEventType::Land:
                s.kind = SfxKind::Land;
                s.gain = e.strength;
                if (s.mat == Material::Water) s.mat = Material::Dirt;
                break;
            case PlayerEventType::Break:
                s.kind = SfxKind::Break;
                s.gain = 1.0f / (1.0f + 0.1f * dist);
                s.pan = pan * Sat(hd / 2.0f);
                if (s.mat == Material::Water) s.mat = Material::Dirt;
                break;
            case PlayerEventType::Place:
                s.kind = SfxKind::Place;
                s.gain = 1.0f / (1.0f + 0.1f * dist);
                s.pan = pan * Sat(hd / 2.0f);
                break;
            case PlayerEventType::Splash:
                s.kind = SfxKind::Splash;
                s.mat = Material::Water;
                s.gain = e.strength;
                break;
            }
            Post(c);
        }
    }
}

void AudioSystem::Impl::Update(const World& world, const Player& player, const AudioFrame& frame, float dt)
{
    dt = std::min(std::max(dt, 0.0f), 0.1f);
    const Vec3 eye = player.EyePosition();
    const float yaw = player.Yaw();
    const float rx = std::cos(yaw), rz = -std::sin(yaw);

    HandleEvents(player, eye);

    // ---- amortised world scan (a full cycle takes about a second) ----
    scanEye = eye;
    int count = static_cast<int>(static_cast<float>(SCAN_COLUMNS) * dt / 1.0f) + 1;
    count = std::min(std::max(count, 60), 1500);
    if (!census.valid) count *= 6; // first cycle: get the soundscape up quickly
    ScanSome(world, count);

    const float roof = RoofCover(world, eye);
    cover += (roof - cover) * Sat(dt * 8.0f);

    // ---- time of day ----
    const float sunH = -std::cos(frame.timeOfDay * 6.2831853f); // 1 noon, -1 midnight
    const float day = Smoothstep(-0.05f, 0.30f, sunH);
    const float night = 1.0f - Smoothstep(-0.30f, 0.0f, sunH);
    const float tSunrise = (frame.timeOfDay - 0.27f) / 0.06f;
    const float dawn = std::exp(-tSunrise * tSunrise); // dawn chorus

    const float rain = Sat(frame.rain);
    const bool under = frame.underwater;
    const float alt = Sat((eye.y - 70.0f) / 110.0f);

    SynthParams p;
    p.master = Sat(frame.masterVolume) * 1.0f;
    p.underwater = under ? 1.0f : 0.0f;
    p.reverb = under ? 0.0f : 0.7f + 0.9f * cover;

    // positional water layers
    auto panOf = [&](const Vec3& pos, float& dark, float maxDist) {
        Vec3 rel = pos - eye;
        float hd = std::sqrt(rel.x * rel.x + rel.z * rel.z);
        float dist = std::sqrt(hd * hd + rel.y * rel.y);
        dark = Smoothstep(6.0f, maxDist, dist);
        return hd > 0.001f ? (rel.x * rx + rel.z * rz) / hd * Sat(hd / 3.0f) : 0.0f;
    };
    float dummy = 0.0f;
    if (census.valid)
    {
        if (census.hasFall)
        {
            p.fall = census.fall;
            p.fallPan = panOf(census.fallPos, p.fallDark, 55.0f);
        }
        if (census.hasBab)
        {
            p.babble = census.babble;
            p.babblePan = panOf(census.babPos, dummy, 30.0f);
        }
        if (census.hasLap)
        {
            p.lap = census.lap;
            p.lapPan = panOf(census.lapPos, dummy, 24.0f);
        }
    }
    // Falling water is loud in the open and boomy but dull behind rock.
    p.fall *= 1.0f - 0.25f * cover;

    // wind: stronger up high, in rain/storms, over bare ground; calmer in forests and under a roof
    float bare = census.valid ? Sat(census.sand * 1.2f + census.snow * 1.5f) : 0.0f;
    float forest = census.valid ? Sat(census.tree * 3.0f) : 0.0f;
    float wind = 0.16f + 0.55f * alt + 0.40f * rain * rain + 0.14f * rain + 0.14f * bare;
    wind *= 1.0f - 0.25f * forest;
    wind *= 1.0f - 0.6f * cover;
    p.wind = Sat(wind) * (under ? 0.1f : 1.0f) * (1.0f - 0.5f * p.fall); // loud water masks the wind
    p.babble *= 1.0f - 0.4f * p.fall;
    p.lap *= 1.0f - 0.5f * std::max(p.fall, p.babble);
    p.windWhistle = Sat(0.5f * alt + 1.4f * Sat(rain - 0.55f)) * (1.0f - cover) * (under ? 0.0f : 1.0f);

    // rain
    p.rain = rain * (1.0f - 0.35f * cover) * (under ? 0.25f : 1.0f);
    p.rainCover = cover;

    // wildlife
    float bio = census.valid ? Sat(census.tree * 3.5f + census.grass * 1.8f) * (1.0f - 0.85f * census.snow) : 0.0f;
    float calm = 1.0f - Sat(rain * 1.4f);
    float quietUp = 1.0f - 0.5f * alt;
    float indoors = 1.0f - 0.5f * cover;
    if (!under)
    {
        p.birds = day * (1.0f + 0.7f * dawn) * bio * calm * quietUp * indoors;
        p.crickets = night * bio * (1.0f - 0.9f * Sat(rain * 2.0f)) * indoors * (1.0f - 0.6f * alt);
        float waterNear = census.valid ? Sat(census.lap * 1.2f + census.water * 5.0f) : 0.0f;
        p.frogs = night * waterNear * (0.4f + 0.6f * bio) * calm * indoors * (1.0f - census.snow);
    }

    // thunder: the flash is instant, the sound follows after a delay proportional to the strike's distance
    if (frame.lightning > 0.6f && lastLightning <= 0.6f && !under)
    {
        Cmd c;
        c.type = Cmd::Thunder;
        c.delay = 0.5f + 3.5f * R01();
        c.dist = (c.delay - 0.5f) / 3.5f;
        c.strength = 1.0f - 0.45f * c.dist;
        Post(c);
        if (logOn) LogInfo("[audio] lightning flash -> thunder in %.2fs (distance %.2f)", c.delay, c.dist);
    }
    lastLightning = frame.lightning;

    {
        std::lock_guard<std::mutex> lock(mtx);
        pending = p;
    }

    if (logOn)
    {
        logTimer += dt;
        if (logTimer >= 2.0f)
        {
            logTimer = 0.0f;
            LogInfo("[audio] fall %.2f (pan %.2f dark %.2f) babble %.2f lap %.2f | wind %.2f rain %.2f cover %.2f | "
                    "birds %.2f crickets %.2f frogs %.2f | tree %.2f grass %.2f",
                    p.fall, p.fallPan, p.fallDark, p.babble, p.lap, p.wind, p.rain, cover, p.birds, p.crickets, p.frogs,
                    census.tree, census.grass);
        }
    }
}

AudioSystem::AudioSystem() : m(std::make_unique<Impl>()) {}
AudioSystem::~AudioSystem() { Shutdown(); }

bool AudioSystem::Init() { return m->Init(); }

void AudioSystem::Update(const World& world, const Player& player, const ParticleSystem&, const AudioFrame& frame,
                         float dt)
{
    if (!m->ready) return;
    m->Update(world, player, frame, dt);
}

void AudioSystem::SetMuted(bool muted) { m->muted = muted; }
bool AudioSystem::IsMuted() const { return m->muted; }
void AudioSystem::Shutdown() { m->Shutdown(); }
