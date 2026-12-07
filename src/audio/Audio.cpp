// Procedural audio: XAudio2 output fed by a synthesis thread (AudioSynth), driven by what the world around the
// player looks like. The render thread only does a little world sampling per frame and posts parameters.
#include "audio/Audio.h"

#include <windows.h>
#include <xaudio2.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio/AudioSynth.h"
#include "audio/SoundCue.h"
#include "core/Log.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "world/Block.h"
#include "world/Dimension.h"
#include "world/World.h"

namespace
{
using audio::CuePlay;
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

bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// Footstep surface of a block, from its display name so blocks added by other systems sound right without a list.
Material ClassifyBlock(BlockId id)
{
    switch (id)
    {
    case BlockId::Air: return Material::Dirt;
    case BlockId::Water: return Material::Water;
    case BlockId::Glass:
    case BlockId::Ice: return Material::Glass;
    case BlockId::Mud: return Material::Mud;
    case BlockId::Sand: return Material::Sand;
    case BlockId::Gravel: return Material::Gravel;
    case BlockId::Snow:
    case BlockId::SnowyGrass: return Material::Snow;
    case BlockId::OakLeaves:
    case BlockId::BirchLeaves:
    case BlockId::SpruceLeaves: return Material::Leaves;
    default: break;
    }
    const BlockInfo& bi = GetBlockInfo(id);
    std::string n = bi.name ? bi.name : "";
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (Has(n, "mud") || Has(n, "bog") || Has(n, "peat") || Has(n, "mire")) return Material::Mud;
    if (Has(n, "water")) return Material::Water;
    if (Has(n, "leaves") || Has(n, "autumn") || Has(n, "dry grass") || Has(n, "hay") || Has(n, "straw") ||
        Has(n, "petal"))
        return Material::Leaves;
    if (Has(n, "snow") || Has(n, "cloud") || Has(n, "powder")) return Material::Snow;
    if (Has(n, "glass") || Has(n, "crystal") || Has(n, "ice") || Has(n, "frost") || Has(n, "gem")) return Material::Glass;
    if (Has(n, "sandstone") || Has(n, "stone") || Has(n, "brick") || Has(n, "rock") || Has(n, "ore") ||
        Has(n, "obsidian") || Has(n, "basalt") || Has(n, "slate") || Has(n, "tile") || Has(n, "marble") ||
        Has(n, "magma") || Has(n, "lava") || Has(n, "bedrock") || Has(n, "metal") || Has(n, "iron") ||
        Has(n, "gold") || Has(n, "copper"))
        return Material::Stone;
    if (Has(n, "sand")) return Material::Sand;
    if (Has(n, "gravel") || Has(n, "pebble") || Has(n, "shingle")) return Material::Gravel;
    if (Has(n, "plank") || Has(n, "wood") || Has(n, "log") || Has(n, "door") || Has(n, "floor") ||
        Has(n, "fence") || Has(n, "bamboo") || Has(n, "cactus") || Has(n, "table") || Has(n, "chair") ||
        Has(n, "bed") || Has(n, "shelf") || Has(n, "barrel") || Has(n, "crate") || Has(n, "chest") ||
        Has(n, "roof") || Has(n, "thatch") || Has(n, "bridge") || Has(n, "dock"))
        return Material::Wood;
    if (Has(n, "dirt") || Has(n, "path") || Has(n, "soil") || Has(n, "clay") || Has(n, "farm") || Has(n, "podzol") ||
        Has(n, "tilled") || Has(n, "terracotta"))
        return Material::Dirt;
    if (Has(n, "grass") || Has(n, "moss") || Has(n, "fern") || Has(n, "flower") || Has(n, "bush") ||
        Has(n, "wool") || Has(n, "carpet") || Has(n, "vine") || Has(n, "crop") || Has(n, "mushroom"))
        return Material::Grass;
    // Anything else: plants and foliage are soft, everything solid is hard.
    if (bi.render == RenderType::Cross || bi.render == RenderType::Flat || bi.waving) return Material::Grass;
    return Material::Stone;
}

Material MaterialOf(BlockId id)
{
    static Material table[256];
    static bool known[256];
    const size_t i = static_cast<size_t>(id);
    if (!known[i])
    {
        table[i] = ClassifyBlock(id);
        known[i] = true;
    }
    return table[i];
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

// What a region sounds like (all levels 0..1; event rates in events per second at full presence).
struct RegionProfile
{
    float bio = 0.0f;           // bird / insect life, blended with the census of nearby trees and grass
    float windAdd = 0.0f, whistle = 0.0f;
    float nightInsects = 1.0f;  // multiplier on the cricket chorus
    float frogs = 0.0f;         // frog chorus that does not depend on a pond nearby
    float surf = 0.0f, sand = 0.0f, insectsDay = 0.0f, insectsNight = 0.0f;
    float rumble = 0.0f, lava = 0.0f, glass = 0.0f, hum = 0.0f, pad = 0.0f;
    float ev[audio::EV_COUNT] = {};
    bool deep = false;          // underground / otherworldly: no sky wildlife, little wind
};

Region EffectiveRegion(int regionI, int dimI)
{
    Region r = regionI >= 0 && regionI < static_cast<int>(Region::Count) ? static_cast<Region>(regionI) : Region::Plains;
    const Dimension d = dimI >= 0 && dimI < static_cast<int>(Dimension::Count) ? static_cast<Dimension>(dimI) : Dimension::Surface;
    if (r >= Region::Caves) return r;
    switch (d)
    {
    case Dimension::Crystal: return Region::CrystalCaverns;
    case Dimension::LostJungle: return Region::LostJungle;
    case Dimension::Magma: return Region::MagmaDepths;
    case Dimension::Dream: return Region::DreamRealm;
    case Dimension::Sky: return Region::SkyIslands;
    default: return r;
    }
}

RegionProfile ProfileFor(Region r)
{
    using namespace audio;
    RegionProfile p;
    switch (r)
    {
    case Region::Ocean:
        p.surf = 1.0f, p.windAdd = 0.22f, p.ev[EV_GULL] = 0.10f;
        break;
    case Region::Beach:
        p.bio = 0.25f, p.surf = 0.8f, p.sand = 0.10f, p.windAdd = 0.10f, p.ev[EV_GULL] = 0.08f;
        break;
    case Region::Plains:
        p.bio = 0.6f, p.ev[EV_LARK] = 0.035f, p.ev[EV_BEE] = 0.03f;
        break;
    case Region::Meadow:
        p.bio = 0.85f, p.ev[EV_BEE] = 0.10f, p.ev[EV_LARK] = 0.05f;
        break;
    case Region::Forest:
    case Region::BirchForest:
        p.bio = 1.0f, p.ev[EV_OWL] = 0.03f;
        break;
    case Region::AutumnForest:
        p.bio = 0.7f, p.windAdd = 0.08f, p.ev[EV_OWL] = 0.03f;
        break;
    case Region::CherryGrove:
        p.bio = 0.6f, p.ev[EV_CHIME] = 0.22f, p.ev[EV_BEE] = 0.03f;
        break;
    case Region::Jungle:
    case Region::BambooJungle:
        p.bio = 1.0f, p.insectsDay = 0.8f, p.insectsNight = 0.45f, p.nightInsects = 1.3f, p.frogs = 0.25f;
        p.ev[EV_PARROT] = 0.12f, p.ev[EV_MONKEY] = 0.025f;
        break;
    case Region::Swamp:
        p.bio = 0.5f, p.frogs = 0.75f, p.insectsDay = 0.25f, p.insectsNight = 0.35f;
        p.ev[EV_BUBBLE] = 0.35f, p.ev[EV_OWL] = 0.02f;
        break;
    case Region::Desert:
        p.bio = 0.05f, p.sand = 0.55f, p.windAdd = 0.22f, p.nightInsects = 0.4f;
        break;
    case Region::Savanna:
        p.bio = 0.45f, p.insectsDay = 0.35f, p.insectsNight = 0.15f, p.windAdd = 0.12f, p.ev[EV_LARK] = 0.02f;
        break;
    case Region::Taiga:
        p.bio = 0.35f, p.windAdd = 0.12f, p.ev[EV_OWL] = 0.03f;
        break;
    case Region::Snow:
        p.bio = 0.1f, p.whistle = 0.30f, p.windAdd = 0.10f, p.nightInsects = 0.0f, p.ev[EV_OWL] = 0.01f;
        break;
    case Region::SnowyPeaks:
        p.whistle = 0.70f, p.windAdd = 0.30f, p.nightInsects = 0.0f;
        break;
    case Region::Mountains:
        p.bio = 0.3f, p.windAdd = 0.25f, p.whistle = 0.20f;
        break;
    case Region::River:
    case Region::Lake:
        p.bio = 0.7f, p.ev[EV_GULL] = 0.02f;
        break;
    case Region::Caves:
        p.deep = true, p.rumble = 0.45f, p.ev[EV_DRIP] = 0.30f, p.ev[EV_CREAK] = 0.02f, p.ev[EV_ROCK] = 0.01f;
        break;
    case Region::CrystalCaverns:
        p.deep = true, p.glass = 0.65f, p.rumble = 0.12f, p.ev[EV_CRYSTAL] = 0.30f, p.ev[EV_DRIP] = 0.08f;
        break;
    case Region::LostJungle:
        p.deep = true, p.hum = 0.6f, p.insectsDay = 0.25f, p.insectsNight = 0.25f, p.frogs = 0.4f;
        p.ev[EV_DRIP] = 0.15f, p.ev[EV_GLOW] = 0.22f, p.ev[EV_MONKEY] = 0.01f;
        break;
    case Region::AncientCity:
        p.deep = true, p.rumble = 0.25f, p.hum = 0.25f;
        p.ev[EV_DRIP] = 0.10f, p.ev[EV_CREAK] = 0.04f, p.ev[EV_CHIME] = 0.03f, p.ev[EV_ROCK] = 0.02f;
        break;
    case Region::MagmaDepths:
        p.deep = true, p.rumble = 0.8f, p.lava = 0.85f, p.ev[EV_LAVAPOP] = 0.6f, p.ev[EV_CREAK] = 0.04f;
        break;
    case Region::DreamRealm:
        p.deep = true, p.pad = 0.85f, p.ev[EV_CHIME] = 0.12f, p.ev[EV_CRYSTAL] = 0.10f;
        break;
    case Region::SkyIslands:
        p.bio = 0.5f, p.windAdd = 0.35f, p.whistle = 0.20f, p.pad = 0.12f, p.ev[EV_CHIME] = 0.18f;
        break;
    default: break;
    }
    return p;
}

// Music theme for the player's situation. An override string wins, then boss fights, interiors and villages.
int ThemeFor(const AudioFrame& f, Region r)
{
    using namespace audio;
    if (f.musicOverride && *f.musicOverride)
    {
        int t = MusicThemeFromName(f.musicOverride);
        if (t >= 0) return t;
    }
    if (f.bossFight) return MT_BOSS;
    if (f.indoors) return MT_HOME;
    if (f.inVillage && r < Region::Caves) return MT_VILLAGE;
    switch (r)
    {
    case Region::Ocean:
    case Region::Beach: return MT_BEACH;
    case Region::Plains:
    case Region::Meadow:
    case Region::River:
    case Region::Lake: return MT_MEADOW;
    case Region::Forest:
    case Region::BirchForest:
    case Region::AutumnForest:
    case Region::Taiga: return MT_FOREST;
    case Region::CherryGrove: return MT_CHERRY;
    case Region::Jungle:
    case Region::BambooJungle: return MT_JUNGLE;
    case Region::Swamp: return MT_SWAMP;
    case Region::Desert:
    case Region::Savanna: return MT_DESERT;
    case Region::Snow: return MT_SNOW;
    case Region::SnowyPeaks:
    case Region::Mountains: return MT_MOUNTAIN;
    case Region::Caves: return MT_CAVES;
    case Region::CrystalCaverns: return MT_CRYSTAL;
    case Region::LostJungle: return MT_LOSTJUNGLE;
    case Region::AncientCity: return MT_CITY;
    case Region::MagmaDepths: return MT_MAGMA;
    case Region::DreamRealm: return MT_DREAM;
    case Region::SkyIslands: return MT_SKY;
    default: return MT_MEADOW;
    }
}

const float SEASON_BIRDS[4] = {1.1f, 1.0f, 0.65f, 0.2f};
const float SEASON_INSECTS[4] = {0.8f, 1.2f, 0.5f, 0.05f};
const float SEASON_FROGS[4] = {1.1f, 0.9f, 0.5f, 0.05f};
const float SEASON_BEES[4] = {1.0f, 1.2f, 0.25f, 0.0f};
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
    std::atomic<float> musicVolume{0.7f};
    std::atomic<float> sfxVolume{1.0f};
    std::atomic<int> musicTheme{0};
    // optional debug capture of the mix: VOXEL_AUDIO_WAV=path [VOXEL_AUDIO_SECS=10]
    std::string wavPath;
    int wavFrames = 0;
    std::vector<float> capture;
    bool captureDone = false;

    struct Cmd
    {
        enum Type { Sfx, Thunder, Cue } type = Sfx;
        SfxEvent sfx;
        CuePlay cue;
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
    std::vector<SoundCue> cueScratch;
    std::vector<std::string> testCues; // VOXEL_AUDIO_CUES=a,b,c: plays them in turn (debug)
    size_t testNext = 0;
    float testTimer = 0.0f;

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
    void PostCues(const Vec3& eye, float yaw);
    void Update(const World& world, const Player& player, const AudioFrame& frame, float dt);
};

bool AudioSystem::Impl::Init()
{
    if (ready) return true;
    logOn = std::getenv("VOXEL_AUDIO_LOG") != nullptr;
    if (const char* w = std::getenv("VOXEL_AUDIO_WAV"))
    {
        wavPath = w;
        float secs = 10.0f;
        if (const char* s = std::getenv("VOXEL_AUDIO_SECS")) secs = static_cast<float>(std::atof(s));
        wavFrames = static_cast<int>(std::max(1.0f, secs) * static_cast<float>(audio::SAMPLE_RATE));
        capture.reserve(static_cast<size_t>(wavFrames) * 2);
    }
    if (const char* c = std::getenv("VOXEL_AUDIO_CUES"))
    {
        std::string s = c;
        size_t pos = 0;
        while (pos <= s.size())
        {
            size_t comma = s.find(',', pos);
            if (comma == std::string::npos) comma = s.size();
            if (comma > pos) testCues.push_back(s.substr(pos, comma - pos));
            pos = comma + 1;
        }
    }
    float musicGap = 10.0f; // the first piece starts a little while after the world appears
    if (const char* g = std::getenv("VOXEL_AUDIO_MUSIC_GAP")) musicGap = static_cast<float>(std::atof(g));
    synth.SeedMusic(static_cast<uint32_t>(GetTickCount64()) * 2654435761u, musicGap);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    comInit = SUCCEEDED(hr); // RPC_E_CHANGED_MODE: COM is already up in another mode, which is fine for XAudio2
    bool device = true;
    hr = XAudio2Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr))
    {
        LogInfo("[audio] XAudio2Create failed (0x%08lx)", static_cast<unsigned long>(hr));
        device = false;
    }
    else if (FAILED(hr = xa->CreateMasteringVoice(&master)))
    {
        LogInfo("[audio] no audio output device (0x%08lx)", static_cast<unsigned long>(hr));
        device = false;
    }
    if (!device && wavPath.empty())
    {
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
    if (device && FAILED(hr = xa->CreateSourceVoice(&source, &fmt)))
    {
        LogInfo("[audio] CreateSourceVoice failed (0x%08lx)", static_cast<unsigned long>(hr));
        source = nullptr;
        if (wavPath.empty())
        {
            Shutdown();
            return false;
        }
    }
    if (!source) LogInfo("[audio] running without an output device (capture only)");
    pending.master = 0.0f;
    synth.SetParams(pending);
    if (source) source->Start(0);
    run = true;
    thread = std::thread([this] { ThreadMain(); });
    ready = true;
    return true;
}

// Writes the captured mix as a 32-bit float stereo WAV.
static void WriteWav(const std::string& path, const std::vector<float>& data)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t bytes = static_cast<uint32_t>(data.size() * sizeof(float));
    const uint32_t riff = 36 + bytes, fmtSize = 16, rate = audio::SAMPLE_RATE, byteRate = rate * 8, dataSize = bytes;
    const uint16_t tag = 3, ch = 2, align = 8, bits = 32;
    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riff, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtSize, 4, 1, f);
    std::fwrite(&tag, 2, 1, f);
    std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&dataSize, 4, 1, f);
    std::fwrite(data.data(), sizeof(float), data.size(), f);
    std::fclose(f);
}

void AudioSystem::Impl::Shutdown()
{
    run = false;
    if (thread.joinable()) thread.join();
    if (!wavPath.empty() && !captureDone && capture.size() > 2u * audio::SAMPLE_RATE)
    {
        WriteWav(wavPath, capture);
        captureDone = true;
        LogInfo("[audio] wrote %zu frames to %s", capture.size() / 2, wavPath.c_str());
    }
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
    LARGE_INTEGER qpf, qp0;
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&qp0);
    int64_t produced = 0; // frames rendered (only used when there is no output device)
    while (run)
    {
        XAUDIO2_VOICE_STATE st = {};
        if (source)
            source->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        else
        {
            // no device: pace the synthesis in real time so a capture behaves like a playing session
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            double played = static_cast<double>(now.QuadPart - qp0.QuadPart) / static_cast<double>(qpf.QuadPart) *
                            audio::SAMPLE_RATE;
            double ahead = (static_cast<double>(produced) - played) / BLOCK_FRAMES;
            st.BuffersQueued = ahead > 0.0 ? static_cast<UINT32>(ahead) : 0u;
        }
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
                    else if (c.type == Cmd::Cue)
                        synth.PlayCue(c.cue);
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
            if (!wavPath.empty() && !captureDone)
            {
                capture.insert(capture.end(), buf, buf + BLOCK_FRAMES * 2);
                if (capture.size() >= static_cast<size_t>(wavFrames) * 2)
                {
                    WriteWav(wavPath, capture);
                    captureDone = true;
                    LogInfo("[audio] wrote %zu frames to %s", capture.size() / 2, wavPath.c_str());
                    std::vector<float>().swap(capture);
                }
            }
            if (source)
            {
                XAUDIO2_BUFFER xb = {};
                xb.AudioBytes = BLOCK_FRAMES * 2 * sizeof(float);
                xb.pAudioData = reinterpret_cast<const BYTE*>(buf);
                if (FAILED(source->SubmitSourceBuffer(&xb))) break;
            }
            produced += BLOCK_FRAMES;
            ++st.BuffersQueued;
            ++blocks;
            rmsMax = std::max(rmsMax, synth.LastRms());
            logClock += static_cast<double>(BLOCK_FRAMES) / audio::SAMPLE_RATE;
        }
        musicTheme = synth.CurrentMusicTheme();
        if (logOn && logClock >= 2.0)
        {
            const audio::SynthStats& s = synth.Stats();
            FILETIME ct, et, kt, ut;
            GetThreadTimes(GetCurrentThread(), &ct, &et, &kt, &ut);
            double cpuMs = static_cast<double>((static_cast<uint64_t>(ut.dwHighDateTime) << 32 | ut.dwLowDateTime) +
                                               (static_cast<uint64_t>(kt.dwHighDateTime) << 32 | kt.dwLowDateTime)) /
                           10000.0;
            LogInfo("[audio] blocks %d rmsMax %.3f cpu %.0f ms total | birdCalls %u frogCalls %u thunders %u sfx %u | "
                    "cues %d music %s (pieces %u)",
                    blocks, rmsMax, cpuMs, s.birdCalls, s.frogCalls, s.thunders, s.sfx, synth.ActiveCues(),
                    audio::MusicThemeName(synth.CurrentMusicTheme()), synth.MusicPieces());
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

// Turns the queued gameplay cues (PostSound) into voices: name -> cue (parent fallback), distance attenuation,
// panning against the listener and a distance low-pass.
void AudioSystem::Impl::PostCues(const Vec3& eye, float yaw)
{
    const float rx = std::cos(yaw), rz = -std::sin(yaw);
    DrainSoundCues(cueScratch);
    int budget = 32; // a flood of cues in one frame is not worth the voices
    for (const SoundCue& sc : cueScratch)
    {
        if (budget <= 0) break;
        const int id = audio::ResolveCue(sc.name.c_str());
        if (id < 0)
        {
            if (logOn) LogInfo("[audio] unknown cue '%s'", sc.name.c_str());
            continue;
        }
        CuePlay cp;
        cp.cue = id;
        cp.pitch = std::min(std::max(sc.pitch, 0.25f), 4.0f);
        float gain = std::max(0.0f, sc.volume), pan = 0.0f, dark = 0.0f;
        if (sc.positional)
        {
            const Vec3 rel = sc.pos - eye;
            const float hd = std::sqrt(rel.x * rel.x + rel.z * rel.z);
            const float dist = std::sqrt(hd * hd + rel.y * rel.y);
            gain *= 1.0f / (1.0f + 0.15f * dist) * (1.0f - Smoothstep(30.0f, 52.0f, dist));
            pan = hd > 0.3f ? (rel.x * rx + rel.z * rz) / hd * Sat(hd / 2.5f) : 0.0f;
            dark = Smoothstep(8.0f, 48.0f, dist) * 0.85f;
        }
        if (gain < 0.01f) continue;
        --budget;
        cp.gain = gain;
        cp.pan = cp.panEnd = pan;
        cp.dark = dark;
        cp.seed = static_cast<uint32_t>(R01() * 4.0e9f) | 1u;
        Cmd c;
        c.type = Cmd::Cue;
        c.cue = cp;
        Post(c);
        if (logOn) LogInfo("[audio] cue '%s' -> %s gain %.2f pan %.2f", sc.name.c_str(), audio::CueName(id), gain, pan);
    }
    cueScratch.clear();
}

void AudioSystem::Impl::Update(const World& world, const Player& player, const AudioFrame& frame, float dt)
{
    dt = std::min(std::max(dt, 0.0f), 0.1f);
    const Vec3 eye = player.EyePosition();
    const float yaw = player.Yaw();
    const float rx = std::cos(yaw), rz = -std::sin(yaw);

    HandleEvents(player, eye);
    if (!testCues.empty() && testNext < testCues.size()) // debug: VOXEL_AUDIO_CUES plays a list of cues in turn
    {
        testTimer += dt;
        if (testTimer >= (testNext == 0 ? 2.0f : 1.1f))
        {
            testTimer = 0.0f;
            PostSound(testCues[testNext++].c_str(), eye, 1.0f, 1.0f, false);
        }
    }
    PostCues(eye, yaw);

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
    const Region reg = EffectiveRegion(frame.region, frame.dimension);
    const RegionProfile rp = ProfileFor(reg);
    const int season = std::min(std::max(frame.season, 0), 3);
    const float snowfall = Sat(frame.snowfall);
    float wind = 0.16f + 0.55f * alt + 0.40f * rain * rain + 0.14f * rain + 0.14f * bare + rp.windAdd;
    wind *= 1.0f - 0.25f * forest;
    wind *= 1.0f - 0.6f * cover;
    if (rp.deep) wind *= 0.25f;
    p.wind = Sat(wind) * (under ? 0.1f : 1.0f) * (1.0f - 0.5f * p.fall); // loud water masks the wind
    p.babble *= 1.0f - 0.4f * p.fall;
    p.lap *= 1.0f - 0.5f * std::max(p.fall, p.babble);
    p.windWhistle = Sat(0.5f * alt + 1.4f * Sat(rain - 0.55f) + rp.whistle + 0.25f * snowfall) * (1.0f - cover) *
                    (under || rp.deep ? 0.0f : 1.0f);

    // rain
    p.rain = rain * (1.0f - 0.35f * cover) * (under ? 0.25f : 1.0f);
    p.rainCover = cover;

    // wildlife
    float bio = census.valid ? Sat(census.tree * 3.5f + census.grass * 1.8f) * (1.0f - 0.85f * census.snow) : 0.0f;
    float calm = 1.0f - Sat(rain * 1.4f);
    float quietUp = 1.0f - 0.5f * alt;
    float indoors = 1.0f - 0.5f * cover;
    if (!under && !rp.deep)
    {
        // the region says how lively it is; the census of nearby trees / grass / ponds refines it
        const float bioR = Sat(0.5f * rp.bio + 0.5f * bio);
        const float hush = 1.0f - 0.7f * snowfall;
        p.birds = day * (1.0f + 0.7f * dawn) * bioR * calm * quietUp * indoors * SEASON_BIRDS[season] * hush;
        p.crickets = night * bioR * (1.0f - 0.9f * Sat(rain * 2.0f)) * indoors * (1.0f - 0.6f * alt) * rp.nightInsects *
                     SEASON_INSECTS[season] * hush;
        float waterNear = census.valid ? Sat(census.lap * 1.2f + census.water * 5.0f) : 0.0f;
        p.frogs = night * waterNear * (0.4f + 0.6f * bio) * calm * indoors * (1.0f - census.snow);
        p.frogs = std::max(p.frogs, rp.frogs * (0.45f + 0.55f * night) * calm * SEASON_FROGS[season] * indoors);
    }
    else if (!under && rp.frogs > 0.0f)
        p.frogs = rp.frogs * 0.8f; // lost jungle: a distant chorus under the canopy

    // ---- region beds: continuous layers and random events, crossfaded by the synth ----
    {
        audio::BedParams& b = p.beds;
        const float amb = (under ? 0.15f : 1.0f) * (1.0f - 0.45f * Sat(frame.indoors ? 1.0f : 0.0f));
        const float sky = rp.deep ? 1.0f : 1.0f - 0.5f * cover; // roofs muffle surface events
        const float dryNight = (1.0f - 0.6f * Sat(rain * 1.5f));
        b.surf = rp.surf * amb * (1.0f - 0.5f * cover);
        b.sandHiss = rp.sand * amb * (1.0f - 0.7f * cover) * (1.0f - 0.8f * rain);
        b.insects = (rp.insectsDay * day + rp.insectsNight * night) * SEASON_INSECTS[season] * dryNight * amb * sky;
        b.rumble = rp.rumble * amb;
        b.lava = rp.lava * amb;
        b.glass = rp.glass * amb;
        b.hum = rp.hum * amb;
        b.pad = rp.pad * amb;
        float g[audio::EV_COUNT];
        for (float& x : g) x = 1.0f;
        g[audio::EV_DRIP] = 1.0f + (rp.deep ? 0.0f : 2.0f * rain);
        g[audio::EV_CHIME] = rp.deep ? 1.0f : calm * (1.0f - 0.6f * night);
        g[audio::EV_BEE] = day * day * calm * SEASON_BEES[season];
        g[audio::EV_LARK] = (day + 0.8f * dawn) * calm * SEASON_BIRDS[season];
        g[audio::EV_PARROT] = day * calm;
        g[audio::EV_MONKEY] = rp.deep ? 1.0f : (day + 0.4f * night) * calm;
        g[audio::EV_GULL] = day * calm;
        g[audio::EV_OWL] = night * calm * (1.0f - 0.5f * snowfall);
        for (int e = 0; e < audio::EV_COUNT; ++e) b.events[e] = rp.ev[e] * g[e] * amb * sky;
    }

    // ---- music ----
    {
        const float tod = frame.timeOfDay - std::floor(frame.timeOfDay);
        p.music.period = tod >= 0.25f && tod < 0.40f ? 0 : tod >= 0.40f && tod < 0.62f ? 1 : tod >= 0.62f && tod < 0.78f ? 2 : 3;
        p.music.theme = ThemeFor(frame, reg);
        p.music.danger = Sat(frame.danger);
        p.music.volume = musicVolume.load() * (frame.uiOpen ? 0.85f : 1.0f) * (under ? 0.6f : 1.0f);
        p.sfxVolume = sfxVolume.load();
        p.duck = frame.uiOpen ? 0.8f : 1.0f;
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
            LogInfo("[audio] region %s | theme want %s playing %s | beds surf %.2f sand %.2f insects %.2f rumble %.2f "
                    "lava %.2f glass %.2f hum %.2f pad %.2f | events drip %.2f chime %.2f bee %.2f gull %.2f owl %.2f",
                    RegionName(reg), audio::MusicThemeName(p.music.theme),
                    audio::MusicThemeName(musicTheme.load()), p.beds.surf, p.beds.sandHiss, p.beds.insects, p.beds.rumble,
                    p.beds.lava, p.beds.glass, p.beds.hum, p.beds.pad, p.beds.events[audio::EV_DRIP],
                    p.beds.events[audio::EV_CHIME], p.beds.events[audio::EV_BEE], p.beds.events[audio::EV_GULL],
                    p.beds.events[audio::EV_OWL]);
        }
    }
}

AudioSystem::AudioSystem() : m(std::make_unique<Impl>()) {}
AudioSystem::~AudioSystem() { Shutdown(); }

bool AudioSystem::Init() { return m->Init(); }

void AudioSystem::Update(const World& world, const Player& player, const ParticleSystem&, const AudioFrame& frame,
                         float dt)
{
    if (!m->ready)
    {
        DrainSoundCues(m->cueScratch); // nobody is listening: keep the queue from filling up
        m->cueScratch.clear();
        return;
    }
    m->Update(world, player, frame, dt);
}

void AudioSystem::SetMusicVolume(float v) { m->musicVolume = Sat(v); }
void AudioSystem::SetSfxVolume(float v) { m->sfxVolume = Sat(v); }
float AudioSystem::MusicVolume() const { return m->musicVolume; }
float AudioSystem::SfxVolume() const { return m->sfxVolume; }
int AudioSystem::MusicThemeNow() const { return m->musicTheme; }

void AudioSystem::SetMuted(bool muted) { m->muted = muted; }
bool AudioSystem::IsMuted() const { return m->muted; }
void AudioSystem::Shutdown() { m->Shutdown(); }
