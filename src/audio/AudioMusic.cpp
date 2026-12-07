#include "audio/AudioMusic.h"

#include <chrono>
#include <cstring>

namespace audio
{
namespace
{
constexpr float MUSIC_LEVEL = 0.55f;
constexpr int MAX_NVOICES = 28;
constexpr int MAX_DRUMS = 6;
constexpr int REST = -1000;

// ------------------------------------------------------------------------------------------------
// Instruments: a few partials each (ratio, amplitude, decay rate), optional sustain with vibrato / breath.
// ------------------------------------------------------------------------------------------------
enum Inst
{
    I_KALIMBA,
    I_PIANO,
    I_FLUTE,
    I_BELL,
    I_PAD,
    I_HARP,
    I_BASS,
    I_MARIMBA,
    I_GLASS,
    I_BRASS,
    I_NONE = -1
};

struct Patch
{
    int n;
    float ratio[4], amp[4], decay[4];
    float atk;      // seconds
    bool sustain;   // held for the note length, then released
    float rel;      // release seconds
    float vib;      // relative vibrato depth
    float breath;   // noise amount
};

const Patch PATCHES[] = {
    /* KALIMBA */ {3, {1, 5.4f, 9.1f, 0}, {1, 0.22f, 0.06f, 0}, {2.2f, 9, 16, 0}, 0.002f, false, 0.1f, 0, 0},
    /* PIANO   */ {4, {1, 2, 3, 4}, {1, 0.45f, 0.22f, 0.1f}, {1.3f, 2.0f, 3.0f, 4.5f}, 0.003f, false, 0.1f, 0, 0},
    /* FLUTE   */ {3, {1, 2, 3, 0}, {1, 0.14f, 0.05f, 0}, {0.4f, 0.6f, 0.8f, 0}, 0.07f, true, 0.25f, 0.0045f, 0.05f},
    /* BELL    */ {3, {1, 2.76f, 5.4f, 0}, {1, 0.33f, 0.1f, 0}, {1.6f, 3.2f, 5, 0}, 0.002f, false, 0.1f, 0, 0},
    /* PAD     */ {3, {1, 1.004f, 2, 0}, {1, 0.8f, 0.18f, 0}, {0, 0, 0, 0}, 0.9f, true, 1.5f, 0.002f, 0},
    /* HARP    */ {4, {1, 2, 3, 4}, {1, 0.38f, 0.18f, 0.07f}, {1.5f, 2.4f, 3.4f, 4.8f}, 0.002f, false, 0.1f, 0, 0},
    /* BASS    */ {2, {1, 2, 0, 0}, {1, 0.22f, 0, 0}, {1.4f, 3.5f, 0, 0}, 0.01f, false, 0.1f, 0, 0},
    /* MARIMBA */ {3, {1, 3.9f, 9.9f, 0}, {1, 0.28f, 0.05f, 0}, {5, 18, 40, 0}, 0.001f, false, 0.1f, 0, 0},
    /* GLASS   */ {4, {1, 1.005f, 3, 7.01f}, {1, 0.7f, 0.2f, 0.06f}, {1.0f, 1.0f, 1.8f, 3.2f}, 0.003f, false, 0.1f, 0, 0},
    /* BRASS   */ {4, {1, 2, 3, 4}, {1, 0.55f, 0.35f, 0.18f}, {0, 0, 0, 0}, 0.05f, true, 0.3f, 0.004f, 0.03f},
};

// ------------------------------------------------------------------------------------------------
// Scales and chord-loop templates
// ------------------------------------------------------------------------------------------------
struct Scale
{
    int len;
    int deg[7];
};
enum ScaleId
{
    S_MAJPENT,
    S_MINPENT,
    S_LYDIAN,
    S_DORIAN,
    S_MAJOR,
    S_MINOR,
    S_HIRAJOSHI,
    S_WHOLE,
    S_PHRYGIAN,
    S_PHRYDOM,
    S_MIXO
};
const Scale SCALES[] = {
    {5, {0, 2, 4, 7, 9, 0, 0}},     {5, {0, 3, 5, 7, 10, 0, 0}},     {7, {0, 2, 4, 6, 7, 9, 11}},
    {7, {0, 2, 3, 5, 7, 9, 10}},    {7, {0, 2, 4, 5, 7, 9, 11}},     {7, {0, 2, 3, 5, 7, 8, 10}},
    {5, {0, 2, 3, 7, 8, 0, 0}},     {6, {0, 2, 4, 6, 8, 10, 0}},     {7, {0, 1, 3, 5, 7, 8, 10}},
    {7, {0, 1, 4, 5, 7, 8, 10}},    {7, {0, 2, 4, 5, 7, 9, 10}},
};
// Degree indices of the four chords (chord = scale degrees d, d+2, d+4).
const int PROG7[6][4] = {{0, 5, 3, 4}, {0, 3, 5, 4}, {0, 4, 5, 3}, {0, 2, 3, 4}, {5, 3, 0, 4}, {0, 3, 0, 4}};
const int PROG5[4][4] = {{0, 3, 4, 2}, {0, 2, 3, 4}, {0, 4, 3, 2}, {0, 3, 2, 4}};

// ------------------------------------------------------------------------------------------------
// Themes
// ------------------------------------------------------------------------------------------------
struct ThemeDef
{
    const char* name;
    int scales[2];            // two candidate scales
    int rootLo, rootHi;       // midi root range
    int bpmLo, bpmHi;
    int meter;                // eighth notes per bar
    int mel[2], arp[2], pad;  // instruments (I_NONE = off)
    float melDens, arpDens;
    int arpStyle;
    bool bass, drums, loop;
    float rev;
    float gapLo, gapHi;       // quiet seconds after a piece
    int barsLo, barsHi;       // length (multiples of 4 are used; the last bar is the ending)
    int melOct;               // melody octave offset (in octaves above the root)
};

const ThemeDef THEMES[MT_COUNT] = {
    /* NONE      */ {"none", {S_MAJPENT, S_MAJPENT}, 60, 60, 80, 80, 8, {I_PIANO, I_PIANO}, {I_PIANO, I_PIANO}, I_NONE, 0, 0, 0, false, false, false, 0.3f, 30, 60, 8, 8, 1},
    /* MEADOW    */ {"meadow", {S_MAJPENT, S_MAJOR}, 55, 62, 92, 106, 8, {I_FLUTE, I_KALIMBA}, {I_PIANO, I_HARP}, I_NONE, 0.55f, 0.75f, 0, true, false, false, 0.45f, 28, 60, 12, 16, 1},
    /* FOREST    */ {"forest", {S_DORIAN, S_MAJOR}, 52, 59, 80, 94, 8, {I_FLUTE, I_PIANO}, {I_HARP, I_KALIMBA}, I_PAD, 0.45f, 0.7f, 1, true, false, false, 0.55f, 30, 65, 12, 16, 1},
    /* JUNGLE    */ {"jungle", {S_MIXO, S_MINPENT}, 52, 58, 100, 116, 8, {I_MARIMBA, I_FLUTE}, {I_MARIMBA, I_KALIMBA}, I_NONE, 0.55f, 0.85f, 1, true, false, false, 0.4f, 30, 65, 12, 16, 1},
    /* SNOW      */ {"snow", {S_LYDIAN, S_MAJPENT}, 62, 69, 68, 80, 8, {I_BELL, I_PIANO}, {I_BELL, I_HARP}, I_GLASS, 0.4f, 0.6f, 2, false, false, false, 0.8f, 35, 70, 8, 12, 1},
    /* CHERRY    */ {"cherry", {S_HIRAJOSHI, S_HIRAJOSHI}, 57, 64, 74, 88, 8, {I_HARP, I_FLUTE}, {I_HARP, I_KALIMBA}, I_PAD, 0.5f, 0.7f, 0, false, false, false, 0.6f, 28, 60, 12, 16, 1},
    /* DESERT    */ {"desert", {S_PHRYDOM, S_PHRYGIAN}, 52, 58, 84, 96, 8, {I_FLUTE, I_PIANO}, {I_KALIMBA, I_MARIMBA}, I_NONE, 0.45f, 0.65f, 1, true, false, false, 0.4f, 32, 70, 8, 12, 1},
    /* BEACH     */ {"beach", {S_MAJOR, S_MIXO}, 55, 62, 96, 108, 8, {I_KALIMBA, I_HARP}, {I_HARP, I_KALIMBA}, I_NONE, 0.55f, 0.75f, 0, true, false, false, 0.45f, 28, 60, 12, 16, 1},
    /* SWAMP     */ {"swamp", {S_MINOR, S_PHRYGIAN}, 45, 52, 64, 76, 8, {I_MARIMBA, I_FLUTE}, {I_MARIMBA, I_KALIMBA}, I_PAD, 0.35f, 0.5f, 2, true, false, false, 0.55f, 35, 70, 8, 12, 1},
    /* MOUNTAIN  */ {"mountain", {S_DORIAN, S_MAJPENT}, 50, 57, 70, 84, 8, {I_FLUTE, I_PIANO}, {I_PIANO, I_HARP}, I_PAD, 0.4f, 0.55f, 2, true, false, false, 0.7f, 35, 70, 12, 16, 1},
    /* CAVES     */ {"caves", {S_MINPENT, S_MINOR}, 45, 52, 54, 66, 8, {I_BELL, I_PIANO}, {I_GLASS, I_BELL}, I_PAD, 0.28f, 0.35f, 2, false, false, false, 0.9f, 25, 55, 8, 8, 1},
    /* CRYSTAL   */ {"crystal", {S_LYDIAN, S_WHOLE}, 60, 67, 70, 82, 8, {I_GLASS, I_BELL}, {I_GLASS, I_HARP}, I_GLASS, 0.4f, 0.85f, 0, false, false, false, 0.9f, 25, 55, 12, 12, 1},
    /* LOSTJUNGLE*/ {"lostjungle", {S_DORIAN, S_MINPENT}, 48, 55, 82, 94, 8, {I_MARIMBA, I_FLUTE}, {I_MARIMBA, I_KALIMBA}, I_PAD, 0.4f, 0.75f, 1, true, false, false, 0.6f, 28, 60, 12, 12, 1},
    /* CITY      */ {"city", {S_MINOR, S_PHRYGIAN}, 45, 50, 56, 66, 8, {I_PIANO, I_BELL}, {I_PIANO, I_HARP}, I_PAD, 0.3f, 0.45f, 2, true, false, false, 0.85f, 28, 60, 8, 12, 1},
    /* MAGMA     */ {"magma", {S_PHRYGIAN, S_PHRYDOM}, 38, 45, 58, 70, 8, {I_BELL, I_MARIMBA}, {I_MARIMBA, I_PIANO}, I_PAD, 0.25f, 0.4f, 2, true, false, false, 0.7f, 25, 55, 8, 8, 1},
    /* DREAM     */ {"dream", {S_WHOLE, S_LYDIAN}, 60, 67, 58, 70, 8, {I_BELL, I_GLASS}, {I_HARP, I_GLASS}, I_PAD, 0.35f, 0.6f, 0, false, false, false, 1.0f, 25, 55, 12, 12, 1},
    /* SKY       */ {"sky", {S_MAJPENT, S_LYDIAN}, 60, 67, 84, 96, 8, {I_FLUTE, I_HARP}, {I_HARP, I_BELL}, I_PAD, 0.5f, 0.8f, 0, false, false, false, 0.8f, 28, 60, 12, 16, 1},
    /* VILLAGE   */ {"village", {S_MAJOR, S_MIXO}, 55, 60, 100, 112, 6, {I_FLUTE, I_KALIMBA}, {I_PIANO, I_HARP}, I_NONE, 0.62f, 0.9f, 3, true, false, false, 0.35f, 10, 25, 12, 16, 1},
    /* HOME      */ {"home", {S_MAJPENT, S_LYDIAN}, 55, 60, 64, 74, 8, {I_BELL, I_PIANO}, {I_PIANO, I_KALIMBA}, I_PAD, 0.35f, 0.55f, 2, true, false, false, 0.5f, 8, 20, 8, 12, 1},
    /* BOSS      */ {"boss", {S_MINOR, S_PHRYGIAN}, 40, 46, 128, 140, 8, {I_BRASS, I_BRASS}, {I_MARIMBA, I_PIANO}, I_PAD, 0.6f, 1.0f, 0, true, true, true, 0.4f, 0, 0, 16, 16, 1},
};

struct NVoice
{
    bool active = false;
    int n = 0;
    float ph[4] = {}, amp[4] = {}, mul[4] = {}, ratio[4] = {};
    float freq = 440.0f, gain = 0.1f;
    float atkG = 0.0f, atkInc = 0.01f;
    bool sustain = false, releasing = false;
    int hold = 0;
    float relMul = 0.999f;
    float vibPh = 0.0f, vibRate = 5.2f, vibDepth = 0.0f, vibG = 0.0f;
    float breath = 0.0f, breathZ = 0.0f;
    float gL = 0.7f, gR = 0.7f, rev = 0.3f;
    uint32_t serial = 0;
};

struct Drum
{
    bool active = false;
    int kind = 0; // 0 kick, 1 snare, 2 hat
    float t = 0.0f, ph = 0.0f, gain = 0.3f;
    Svf svf;
    float hpZ = 0.0f;
};

struct Piece
{
    int theme = MT_NONE, period = 1;
    const ThemeDef* td = nullptr;
    int root = 60, scale = 0, bpm = 90, meter = 8, bars = 8;
    int prog[4] = {0, 0, 0, 0};
    int melInst = I_PIANO, arpInst = I_PIANO, padInst = I_NONE;
    float melDens = 0.5f, arpDens = 0.7f, rev = 0.5f;
    int arpStyle = 0;
    bool loop = false;
    int stepSamples = 10000;
    int samplesToStep = 0;
    int bar = 0, step = 0;
    int motif[3][16];
    int mlen[3][16];
    bool finished = false;
};

int FloorDiv(int a, int b)
{
    int q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
} // namespace

const char* MusicThemeName(int theme) { return theme >= 0 && theme < MT_COUNT ? THEMES[theme].name : "?"; }

int MusicThemeFromName(const char* name)
{
    if (!name) return -1;
    if (!std::strcmp(name, "silence") || !std::strcmp(name, "off")) return MT_NONE;
    for (int i = 0; i < MT_COUNT; ++i)
        if (!std::strcmp(name, THEMES[i].name)) return i;
    if (!std::strcmp(name, "combat") || !std::strcmp(name, "dungeon")) return MT_BOSS;
    if (!std::strcmp(name, "ruins") || !std::strcmp(name, "ancientcity")) return MT_CITY;
    if (!std::strcmp(name, "plains")) return MT_MEADOW;
    if (!std::strcmp(name, "ocean")) return MT_BEACH;
    return -1;
}

struct Music::Impl
{
    Rng rng;
    Reverb reverb{1.5f, 0.89f, 0.28f, 0.22f};
    NVoice voices[MAX_NVOICES];
    Drum drums[MAX_DRUMS];
    uint32_t serial = 0;
    uint32_t pieces = 0;

    enum Mode { GAP, PLAY, FADE } mode = GAP;
    float gapLeft = 6.0f;
    Piece piece;
    int lastTheme = MT_NONE;
    int wanted = MT_NONE;    // debounced theme
    int pending = -2;        // candidate theme and how long it has been requested
    float pendingFor = 0.0f;
    Sm fade, vol, tens;
    float fadeTarget = 1.0f;
    // tension layer
    float tPh[4] = {}, tT = 0.0f, heartT = 0.0f;
    Drum heart;

    Impl()
    {
        fade.cur = fade.prev = 1.0f;
        auto seed = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        rng = Rng(seed | 1u);
    }

    static bool Major(int t)
    {
        return t == MT_BOSS || t == MT_VILLAGE || t == MT_HOME || t == MT_CAVES || t == MT_CRYSTAL ||
               t == MT_LOSTJUNGLE || t == MT_CITY || t == MT_MAGMA || t == MT_DREAM || t == MT_SKY;
    }

    // ---- note / drum triggering ----
    void NoteOn(int inst, float midi, float vel, float dur, float pan, float rev)
    {
        if (inst < 0) return;
        const Patch& pt = PATCHES[inst];
        const float f = MidiToHz(midi);
        NVoice* v = nullptr;
        for (NVoice& c : voices)
            if (!c.active)
            {
                v = &c;
                break;
            }
        if (!v)
        {
            v = &voices[0];
            for (NVoice& c : voices)
                if (c.serial < v->serial) v = &c;
        }
        *v = NVoice();
        v->active = true;
        v->serial = ++serial;
        v->n = pt.n;
        v->freq = f;
        const float dscale = Clampf(std::pow(f / 261.6f, 0.4f), 0.5f, 2.0f);
        for (int p = 0; p < pt.n; ++p)
        {
            v->ratio[p] = pt.ratio[p];
            v->amp[p] = (f * pt.ratio[p] > 15000.0f) ? 0.0f : pt.amp[p];
            v->mul[p] = pt.decay[p] > 0.0f ? std::exp(-pt.decay[p] * dscale / SR) : 1.0f;
            v->ph[p] = rng.R01();
        }
        v->gain = vel * 0.17f;
        v->atkInc = 1.0f / std::max(1.0f, pt.atk * SR);
        v->sustain = pt.sustain;
        v->hold = static_cast<int>(dur * SR);
        v->relMul = std::exp(-4.6f / (pt.rel * SR));
        v->vibDepth = pt.vib;
        v->vibPh = rng.R01();
        v->breath = pt.breath;
        v->gL = PanL(pan);
        v->gR = PanR(pan);
        v->rev = rev;
    }

    void Drumhit(int kind, float gain)
    {
        Drum* d = nullptr;
        for (Drum& c : drums)
            if (!c.active)
            {
                d = &c;
                break;
            }
        if (!d) d = &drums[0];
        *d = Drum();
        d->active = true;
        d->kind = kind;
        d->gain = gain;
    }

    // ---- composition ----
    int NoteMidi(const Piece& pc, int idx) const
    {
        const Scale& sc = SCALES[pc.scale];
        int oct = FloorDiv(idx, sc.len);
        int deg = idx - oct * sc.len;
        return pc.root + 12 * oct + sc.deg[deg];
    }

    // nearest scale index to idx that is a chord tone (d, d+2, d+4) of chord degree d
    int NearestChordTone(const Piece& pc, int idx, int d) const
    {
        const int len = SCALES[pc.scale].len;
        int best = idx, bestDist = 99;
        for (int j = idx - 3; j <= idx + 3; ++j)
        {
            int rel = ((j - d) % len + len) % len;
            if (rel == 0 || rel == 2 || rel == 4 % len)
            {
                int dist = std::abs(j - idx);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = j;
                }
            }
        }
        return best;
    }

    void GenMotif(const Piece& pc, int* out, int* len, int steps, int centre, int lo, int hi)
    {
        for (int s = 0; s < 16; ++s)
        {
            out[s] = REST;
            len[s] = 0;
        }
        int cur = centre;
        int s = 0;
        while (s < steps)
        {
            const bool strong = (s % 2 == 0);
            float p = strong ? pc.melDens : pc.melDens * 0.45f;
            if (s == 0) p = 1.0f;
            if (rng.Chance(p))
            {
                int l = 1 + (rng.Chance(0.4f) ? 1 : 0) + (rng.Chance(0.2f) ? 1 : 0);
                l = std::min(l, steps - s);
                float r = rng.R01();
                int iv = r < 0.12f ? -2 : r < 0.40f ? -1 : r < 0.52f ? 0 : r < 0.80f ? 1 : r < 0.92f ? 2 : (rng.Chance(0.5f) ? 3 : -3);
                if (cur > centre + 3) iv -= (rng.Chance(0.5f) ? 1 : 0);
                if (cur < centre - 3) iv += (rng.Chance(0.5f) ? 1 : 0);
                cur = std::min(std::max(cur + iv, lo), hi);
                out[s] = cur;
                len[s] = l;
                s += l;
            }
            else
                ++s;
        }
    }

    void StartPiece(int theme, int period)
    {
        const ThemeDef& td = THEMES[theme];
        Piece pc;
        pc.theme = theme;
        pc.period = period;
        pc.td = &td;
        pc.scale = td.scales[rng.Int(2)];
        pc.root = td.rootLo + rng.Int(td.rootHi - td.rootLo + 1);
        pc.bpm = td.bpmLo + rng.Int(td.bpmHi - td.bpmLo + 1);
        pc.meter = td.meter;
        pc.melInst = td.mel[rng.Int(2)];
        pc.arpInst = td.arp[rng.Int(2)];
        pc.padInst = td.pad;
        pc.melDens = td.melDens;
        pc.arpDens = td.arpDens;
        pc.arpStyle = td.arpStyle;
        pc.rev = td.rev;
        pc.loop = td.loop;
        if (!td.loop)
        {
            switch (period)
            {
            case 0: // morning: bright and lively
                pc.bpm += 4;
                pc.root += 2;
                break;
            case 2: // evening: warm and slower
                pc.bpm -= 8;
                pc.root -= 2;
                pc.arpDens *= 0.9f;
                if (pc.padInst == I_NONE) pc.padInst = I_PAD;
                break;
            case 3: // night: sparse, bell-like
                pc.bpm -= 14;
                pc.root -= 3;
                pc.melDens *= 0.55f;
                pc.arpDens *= 0.7f;
                pc.rev = std::min(1.2f, pc.rev * 1.25f);
                if (pc.padInst == I_NONE) pc.padInst = I_PAD;
                if (rng.Chance(0.5f)) pc.melInst = I_BELL;
                break;
            default: break;
            }
        }
        pc.bpm = std::max(48, pc.bpm);
        pc.stepSamples = static_cast<int>(SR * 60.0f / static_cast<float>(pc.bpm) * 0.5f);
        const int blocks = td.barsLo + rng.Int(td.barsHi - td.barsLo + 1);
        pc.bars = (blocks / 4) * 4;
        if (pc.bars < 8) pc.bars = 8;
        if (!td.loop) pc.bars += 1; // ending bar
        const int len = SCALES[pc.scale].len;
        if (len == 7)
        {
            const int* t = PROG7[rng.Int(6)];
            for (int i = 0; i < 4; ++i) pc.prog[i] = t[i];
        }
        else
        {
            const int* t = PROG5[rng.Int(4)];
            for (int i = 0; i < 4; ++i) pc.prog[i] = t[i] % len;
        }
        if (theme == MT_BOSS)
        {
            static const int bossProg[4] = {0, 5, 3, 4};
            for (int i = 0; i < 4; ++i) pc.prog[i] = bossProg[i];
        }
        const int steps = pc.meter * 2;
        const int centre = len * td.melOct + 2;
        const int lo = centre - 4, hi = centre + 6;
        GenMotif(pc, pc.motif[0], pc.mlen[0], steps, centre, lo, hi);
        GenMotif(pc, pc.motif[2], pc.mlen[2], steps, centre, lo, hi);
        for (int s = 0; s < 16; ++s) // variation of A: nudge about a third of its notes
        {
            pc.motif[1][s] = pc.motif[0][s];
            pc.mlen[1][s] = pc.mlen[0][s];
            if (s >= steps / 2 && pc.motif[1][s] != REST && rng.Chance(0.4f))
                pc.motif[1][s] = std::min(std::max(pc.motif[1][s] + (rng.Chance(0.5f) ? 1 : -1) * (1 + rng.Int(2)), lo), hi);
        }
        pc.samplesToStep = 0;
        piece = pc;
        mode = PLAY;
        fadeTarget = 1.0f;
        fade.cur = fade.prev = 1.0f;
        ++pieces;
    }

    void OnStep()
    {
        Piece& pc = piece;
        const ThemeDef& td = *pc.td;
        const int len = SCALES[pc.scale].len;
        const float stepSec = static_cast<float>(pc.stepSamples) / SR;
        const bool ending = !pc.loop && pc.bar == pc.bars - 1;
        const int chordDeg = ending ? 0 : pc.prog[pc.bar % 4];
        auto chordIdx = [&](int k) { return chordDeg + (k == 0 ? 0 : k == 1 ? 2 : k == 2 ? 4 : len); };

        if (pc.step == 0)
        {
            const float barSec = stepSec * static_cast<float>(pc.meter);
            if (pc.padInst != I_NONE)
            {
                for (int k = 0; k < 3; ++k)
                    NoteOn(pc.padInst, static_cast<float>(NoteMidi(pc, chordIdx(k))), 0.42f, barSec * (ending ? 2.0f : 1.02f),
                           -0.4f + 0.4f * static_cast<float>(k), pc.rev);
            }
            if (td.bass)
                NoteOn(I_BASS, static_cast<float>(NoteMidi(pc, chordDeg - len)), 0.8f, barSec, 0.0f, 0.1f);
        }
        else if (td.bass && !ending && pc.meter == 8 && pc.step == 4 && rng.Chance(0.55f))
            NoteOn(I_BASS, static_cast<float>(NoteMidi(pc, chordDeg + 4 - len)), 0.55f, stepSec * 2.0f, 0.0f, 0.1f);

        if (ending)
        {
            if (pc.step == 0)
            {
                NoteOn(pc.melInst, static_cast<float>(NoteMidi(pc, len * td.melOct)), 0.9f, stepSec * 6.0f, 0.1f, pc.rev);
                NoteOn(pc.arpInst, static_cast<float>(NoteMidi(pc, len * td.melOct + 4)), 0.6f, stepSec * 4.0f, -0.2f, pc.rev);
            }
            return;
        }

        // ---- arpeggio ----
        static const int PAT8[4][8] = {{0, 1, 2, 3, 2, 1, 2, 1}, {0, 2, 1, 3, 0, 2, 1, 3}, {0, -1, -1, 2, -1, 1, -1, -1}, {0, -1, 1, -1, 2, -1, 3, -1}};
        static const int PAT6[4][6] = {{0, 1, 2, 1, 2, 1}, {0, 2, 1, 2, 1, 2}, {0, -1, -1, 2, -1, 1}, {-1, -1, 1, -1, 2, -1}};
        {
            int k = pc.meter == 6 ? PAT6[pc.arpStyle][pc.step] : PAT8[pc.arpStyle][pc.step];
            if (k >= 0 && rng.Chance(pc.arpDens))
            {
                float vel = (pc.step == 0 ? 0.62f : 0.46f) * rng.Range(0.8f, 1.0f);
                NoteOn(pc.arpInst, static_cast<float>(NoteMidi(pc, chordIdx(k))), vel,
                       stepSec * 1.5f, rng.Range(-0.5f, 0.5f), pc.rev);
            }
        }
        // ---- melody ----
        {
            const int gs = (pc.bar % 2) * pc.meter + pc.step;
            const int block = (pc.bar / 2) % 4;
            const int m = block == 0 ? 0 : block == 2 ? 2 : 1;
            int idx = pc.motif[m][gs];
            if (idx != REST)
            {
                if (pc.step == 0) idx = NearestChordTone(pc, idx, chordDeg);
                const int l = pc.mlen[m][gs];
                float dur = stepSec * static_cast<float>(l) * 0.95f;
                float vel = (pc.step % 2 == 0 ? 0.95f : 0.8f) * rng.Range(0.85f, 1.0f);
                NoteOn(pc.melInst, static_cast<float>(NoteMidi(pc, idx)), vel, dur, rng.Range(-0.2f, 0.3f), pc.rev);
            }
        }
        // ---- percussion (boss) ----
        if (td.drums)
        {
            if (pc.step == 0 || pc.step == 4) Drumhit(0, 0.5f);
            if (pc.step == 2 || pc.step == 6) Drumhit(1, 0.28f);
            if (pc.step % 2 == 1) Drumhit(2, 0.16f);
            if (pc.step == 3 && rng.Chance(0.5f)) Drumhit(0, 0.35f);
        }
    }

    void Advance(int n)
    {
        Piece& pc = piece;
        pc.samplesToStep -= n;
        while (pc.samplesToStep <= 0 && mode == PLAY)
        {
            OnStep();
            pc.samplesToStep += pc.stepSamples;
            if (++pc.step >= pc.meter)
            {
                pc.step = 0;
                if (pc.loop)
                {
                    ++pc.bar; // loops forever; the motif block cycles every 8 bars
                    if (pc.bar % 8 == 0) // refresh the second motif so a long fight does not repeat exactly
                    {
                        const int len = SCALES[pc.scale].len;
                        const int centre = len * pc.td->melOct + 2;
                        GenMotif(pc, pc.motif[2], pc.mlen[2], pc.meter * 2, centre, centre - 4, centre + 6);
                    }
                }
                else if (++pc.bar >= pc.bars)
                {
                    mode = GAP;
                    lastTheme = pc.theme;
                    float night = pc.period == 3 ? 1.4f : 1.0f;
                    gapLeft = rng.Range(pc.td->gapLo, pc.td->gapHi) * night;
                }
            }
        }
    }

    // ---- rendering ----
    void Render(const MusicParams& tp, float* L, float* R, int n)
    {
        const float dt = static_cast<float>(n) / SR;

        // theme debounce: a new theme must be requested for a while (boss music reacts at once)
        if (tp.theme != pending)
        {
            if (pending == -2) wanted = tp.theme; // the very first request needs no debounce
            pending = tp.theme;
            pendingFor = 0.0f;
        }
        pendingFor += dt;
        if (wanted != pending && (pendingFor > 2.5f || pending == MT_BOSS || wanted == MT_BOSS)) wanted = pending;

        vol.Step(tp.volume, BlockAlpha(0.25f));
        tens.Step(Sat(tp.danger), BlockAlpha(2.0f));
        fade.Step(fadeTarget, BlockAlpha(fadeTarget > 0.5f ? 0.2f : 0.9f));

        switch (mode)
        {
        case GAP:
            if (wanted != MT_NONE)
            {
                if (wanted != lastTheme && (Major(wanted) || Major(lastTheme)) && gapLeft > 5.0f)
                    gapLeft = rng.Range(2.0f, 5.0f);
                gapLeft -= dt;
                if (gapLeft <= 0.0f)
                {
                    lastTheme = wanted;
                    StartPiece(wanted, tp.period);
                }
            }
            break;
        case PLAY:
            if (wanted != piece.theme && (Major(wanted) || Major(piece.theme) || wanted == MT_NONE))
            {
                mode = FADE;
                fadeTarget = 0.0f;
            }
            else
                Advance(n);
            break;
        case FADE:
            if (fade.cur < 0.03f)
            {
                for (NVoice& v : voices) v.active = false;
                for (Drum& d : drums) d.active = false;
                mode = GAP;
                lastTheme = piece.theme;
                gapLeft = Major(wanted) ? rng.Range(1.0f, 2.5f) : rng.Range(4.0f, 10.0f);
                fadeTarget = 1.0f;
                fade.cur = fade.prev = 1.0f;
            }
            break;
        }

        float dryL[SUB], dryR[SUB], rvIn[SUB];
        for (int i = 0; i < n; ++i) dryL[i] = dryR[i] = rvIn[i] = 0.0f;
        const float inv = 1.0f / static_cast<float>(n);

        for (NVoice& v : voices)
        {
            if (!v.active) continue;
            for (int i = 0; i < n; ++i)
            {
                float f = v.freq;
                if (v.vibDepth > 0.0f)
                {
                    v.vibPh = Wrap1(v.vibPh + v.vibRate / SR);
                    v.vibG = std::min(1.0f, v.vibG + 1.0f / (0.5f * SR));
                    f *= 1.0f + v.vibDepth * v.vibG * SinCyc(v.vibPh);
                }
                float sum = 0.0f;
                for (int p = 0; p < v.n; ++p)
                {
                    v.ph[p] = Wrap1(v.ph[p] + f * v.ratio[p] / SR);
                    sum += SinCyc(v.ph[p]) * v.amp[p];
                    v.amp[p] *= v.mul[p];
                }
                if (v.breath > 0.0f)
                {
                    v.breathZ += 0.12f * (rng.Noise() - v.breathZ);
                    sum += v.breathZ * v.breath * 3.0f * v.amp[0];
                }
                v.atkG = std::min(1.0f, v.atkG + v.atkInc);
                if (v.sustain && !v.releasing && --v.hold <= 0)
                {
                    v.releasing = true;
                    for (int p = 0; p < v.n; ++p) v.mul[p] = v.relMul;
                }
                const float s = sum * v.gain * v.atkG;
                dryL[i] += s * v.gL;
                dryR[i] += s * v.gR;
                rvIn[i] += s * v.rev;
                if (v.amp[0] * v.gain < 1e-5f && v.atkG >= 1.0f)
                {
                    v.active = false;
                    break;
                }
            }
        }

        for (Drum& d : drums)
        {
            if (!d.active) continue;
            for (int i = 0; i < n; ++i)
            {
                float s = 0.0f;
                if (d.kind == 0)
                {
                    float f = 46.0f + 95.0f * std::exp(-d.t * 32.0f);
                    d.ph = Wrap1(d.ph + f / SR);
                    s = SinCyc(d.ph) * std::exp(-d.t * 13.0f);
                    if (d.t > 0.4f) d.active = false;
                }
                else if (d.kind == 1)
                {
                    float nz = rng.Noise();
                    d.ph = Wrap1(d.ph + 185.0f / SR);
                    s = d.svf.Bp(nz, SvfF(1900.0f), 0.5f) * 2.0f * std::exp(-d.t * 22.0f) + 0.4f * SinCyc(d.ph) * std::exp(-d.t * 30.0f);
                    if (d.t > 0.3f) d.active = false;
                }
                else
                {
                    float nz = rng.Noise();
                    d.hpZ += 0.55f * (nz - d.hpZ);
                    s = (nz - d.hpZ) * std::exp(-d.t * 75.0f) * 0.7f;
                    if (d.t > 0.12f) d.active = false;
                }
                d.t += 1.0f / SR;
                s *= d.gain;
                dryL[i] += s * 0.7f;
                dryR[i] += s * 0.7f;
                rvIn[i] += s * 0.12f;
                if (!d.active) break;
            }
        }

        // ---- tension layer ----
        if (tens.cur > 1e-3f || tens.prev > 1e-3f)
        {
            tT += dt;
            static const float hz[4] = {55.0f, 58.3f, 311.1f, 329.6f};
            const float trem = 0.6f + 0.4f * std::sin(TWO_PI * 0.23f * tT);
            const float bpm = 66.0f + 50.0f * tens.cur;
            for (int i = 0; i < n; ++i)
            {
                const float g = tens.At(static_cast<float>(i + 1) * inv) * 0.13f;
                float sw = 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    tPh[k] = Wrap1(tPh[k] + hz[k] / SR);
                    sw += SinCyc(tPh[k]) * (k < 2 ? 1.0f : 0.22f * trem);
                }
                dryL[i] += sw * g;
                dryR[i] += sw * g;
                rvIn[i] += sw * g * 0.3f;
            }
            if (tens.cur > 0.3f)
            {
                heartT += dt;
                if (heartT >= 60.0f / bpm)
                {
                    heartT = 0.0f;
                    heart = Drum();
                    heart.active = true;
                    heart.gain = 0.22f * tens.cur;
                }
            }
            if (heart.active)
            {
                for (int i = 0; i < n && heart.active; ++i)
                {
                    float f = 42.0f + 50.0f * std::exp(-heart.t * 40.0f);
                    heart.ph = Wrap1(heart.ph + f / SR);
                    float s = SinCyc(heart.ph) * std::exp(-heart.t * 16.0f) * heart.gain;
                    heart.t += 1.0f / SR;
                    dryL[i] += s;
                    dryR[i] += s;
                    if (heart.t > 0.3f) heart.active = false;
                }
            }
        }

        const float revSend = piece.rev;
        for (int i = 0; i < n; ++i)
        {
            const float t = static_cast<float>(i + 1) * inv;
            float wl, wr;
            reverb.Process(rvIn[i] * 0.6f, wl, wr);
            const float g = MUSIC_LEVEL * vol.At(t) * fade.At(t);
            L[i] += (dryL[i] + wl * (0.6f + 0.5f * revSend)) * g;
            R[i] += (dryR[i] + wr * (0.6f + 0.5f * revSend)) * g;
        }
    }
};

Music::Music() : m(std::make_unique<Impl>()) {}
Music::~Music() = default;
void Music::Seed(uint32_t seed) { m->rng = Rng(seed | 1u); }
void Music::SetInitialGap(float seconds) { m->gapLeft = seconds; }
void Music::Render(const MusicParams& p, float* L, float* R, int n) { m->Render(p, L, R, n); }
bool Music::Playing() const { return m->mode == Impl::PLAY; }
int Music::CurrentTheme() const { return m->mode == Impl::PLAY ? m->piece.theme : MT_NONE; }
uint32_t Music::PiecesStarted() const { return m->pieces; }
} // namespace audio
