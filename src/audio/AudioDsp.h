#pragma once
// Small DSP building blocks shared by the synthesis modules (ambience, cues, beds, music). Header only.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace audio
{
constexpr int SAMPLE_RATE = 44100;
constexpr float SR = static_cast<float>(SAMPLE_RATE);
constexpr float PI_F = 3.14159265358979f;
constexpr float TWO_PI = 6.28318530717959f;
constexpr int SUB = 64; // parameters are updated (and smoothed) every SUB samples

inline float Clampf(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
inline float Sat(float v) { return Clampf(v, 0.0f, 1.0f); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float PoleCoef(float fc) { return 1.0f - std::exp(-TWO_PI * std::min(fc, 0.45f * SR) / SR); }
inline float SoftClip(float x)
{
    x = Clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
// Equal-power pan gains for pan in -1 (left) .. 1 (right).
inline float PanL(float pan) { return std::cos((Clampf(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * PI_F); }
inline float PanR(float pan) { return std::sin((Clampf(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * PI_F); }
// Per-block smoothing coefficient for a time constant (seconds).
inline float BlockAlpha(float tau) { return 1.0f - std::exp(-(static_cast<float>(SUB) / SR) / tau); }
inline float MidiToHz(float m) { return 440.0f * std::exp2((m - 69.0f) * (1.0f / 12.0f)); }

// sin(2*pi*x) for x in [0,1): parabola + correction pass, error below 0.1% (plenty for synthesis).
inline float SinCyc(float x)
{
    x -= (x >= 0.5f) ? 1.0f : 0.0f;
    float y = 8.0f * x - 16.0f * x * (x < 0.0f ? -x : x);
    return 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;
}
// Any x (cycles).
inline float SinAny(float x) { return SinCyc(x - std::floor(x)); }
inline float Wrap1(float x) { return x - (x >= 1.0f ? 1.0f : 0.0f); }

// A parameter that eases towards its target once per block and is interpolated per sample.
struct Sm
{
    float cur = 0.0f, prev = 0.0f;
    void Step(float target, float alpha)
    {
        prev = cur;
        cur += (target - cur) * alpha;
    }
    float At(float t) const { return prev + (cur - prev) * t; }
};

// Chamberlin state-variable filter; Bp() returns the band-pass output.
struct Svf
{
    float lp = 0.0f, bp = 0.0f;
    float Bp(float x, float f, float damp)
    {
        lp += f * bp;
        float hp = x - lp - damp * bp;
        bp += f * hp;
        return bp;
    }
};
inline float SvfF(float fc) { return std::min(1.2f, 2.0f * std::sin(PI_F * std::min(fc, 0.2f * SR) / SR)); }

struct Rng
{
    uint32_t s = 0x9E3779B9u;
    explicit Rng(uint32_t seed = 0x9E3779B9u) : s(seed ? seed : 1u) {}
    uint32_t Next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float Noise() { return static_cast<float>(static_cast<int32_t>(Next())) * (1.0f / 2147483648.0f); } // -1..1
    float R01() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
    float Range(float a, float b) { return a + (b - a) * R01(); }
    int Int(int n) { return n <= 1 ? 0 : static_cast<int>(R01() * static_cast<float>(n)) % n; }
    bool Chance(float p) { return R01() < p; }
};

// ---- Reverb (Freeverb style, small) ----
struct Comb
{
    std::vector<float> buf;
    int pos = 0;
    float store = 0.0f;
    void Init(int n) { buf.assign(static_cast<size_t>(n), 0.0f); }
    float Process(float in, float fb, float damp)
    {
        float out = buf[static_cast<size_t>(pos)];
        store = out * (1.0f - damp) + store * damp;
        buf[static_cast<size_t>(pos)] = in + store * fb;
        if (++pos >= static_cast<int>(buf.size())) pos = 0;
        return out;
    }
};

struct Allpass
{
    std::vector<float> buf;
    int pos = 0;
    void Init(int n) { buf.assign(static_cast<size_t>(n), 0.0f); }
    float Process(float in)
    {
        float b = buf[static_cast<size_t>(pos)];
        float out = b - in;
        buf[static_cast<size_t>(pos)] = in + b * 0.5f;
        if (++pos >= static_cast<int>(buf.size())) pos = 0;
        return out;
    }
};

struct Reverb
{
    Comb combL[4], combR[4];
    Allpass apL[2], apR[2];
    float feedback = 0.83f, damp = 0.35f, level = 0.25f;
    // scale > 1 stretches the delay lines (bigger room).
    explicit Reverb(float scale = 1.0f, float fb = 0.83f, float dmp = 0.35f, float lvl = 0.25f)
        : feedback(fb), damp(dmp), level(lvl)
    {
        static const int cl[4] = {1116, 1188, 1277, 1356};
        for (int i = 0; i < 4; ++i)
        {
            combL[i].Init(static_cast<int>(static_cast<float>(cl[i]) * scale));
            combR[i].Init(static_cast<int>(static_cast<float>(cl[i] + 23) * scale));
        }
        apL[0].Init(556);
        apL[1].Init(441);
        apR[0].Init(556 + 23);
        apR[1].Init(441 + 23);
    }
    void Process(float in, float& outL, float& outR)
    {
        float l = 0.0f, r = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            l += combL[i].Process(in, feedback, damp);
            r += combR[i].Process(in, feedback, damp);
        }
        for (int i = 0; i < 2; ++i)
        {
            l = apL[i].Process(l);
            r = apR[i].Process(r);
        }
        outL = l * level;
        outR = r * level;
    }
};
} // namespace audio
