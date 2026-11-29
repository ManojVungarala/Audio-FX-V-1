#pragma once

// Shared DSP building blocks. Everything here is header-only, allocation-free
// after prepare(), and safe to call from the audio thread.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace bridge
{
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

inline float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g) noexcept { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }

// Pade approximant of tanh, clamped so it reaches exactly +-1.
inline float fastTanh (float x) noexcept
{
    x = std::clamp (x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float softClip (float x) noexcept { return fastTanh (x); }

inline float flushDenormal (float x) noexcept { return std::abs (x) < 1.0e-15f ? 0.0f : x; }

// 4-point, 3rd-order Hermite interpolation.
inline float hermite (float xm1, float x0, float x1, float x2, float t) noexcept
{
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float b = w + a;
    return (((a * t) - b) * t + c) * t + x0;
}

// Cheap, deterministic white noise in [-1, 1].
struct Noise
{
    uint32_t state = 0x12345678u;
    explicit Noise (uint32_t seed = 0x12345678u) : state (seed ? seed : 1u) {}
    float next() noexcept
    {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return (float) (int32_t) state * (1.0f / 2147483648.0f);
    }
    float uniform01() noexcept { return next() * 0.5f + 0.5f; }
};

// One-pole parameter smoother (exponential).
struct Smoother
{
    float current = 0.0f, target = 0.0f, coeff = 0.0f;
    void prepare (double fs, float timeMs) noexcept
    {
        coeff = std::exp (-1.0f / (float (fs) * timeMs * 0.001f));
    }
    void reset (float v) noexcept { current = target = v; }
    void setTarget (float v) noexcept { target = v; }
    float next() noexcept { current = target + (current - target) * coeff; return current; }
    float advance (int n) noexcept { for (int i = 0; i < n; ++i) next(); return current; }
};

// Envelope follower with separate attack/release.
struct EnvelopeFollower
{
    float env = 0.0f, att = 0.0f, rel = 0.0f;
    void prepare (double fs, float attackMs, float releaseMs) noexcept
    {
        att = std::exp (-1.0f / (float (fs) * std::max (attackMs, 0.01f) * 0.001f));
        rel = std::exp (-1.0f / (float (fs) * std::max (releaseMs, 0.01f) * 0.001f));
    }
    void reset() noexcept { env = 0.0f; }
    float process (float x) noexcept
    {
        const float a = std::abs (x);
        const float c = a > env ? att : rel;
        env = a + (env - a) * c;
        return env;
    }
};

// Topology-preserving one-pole filter (LP / HP outputs).
struct OnePole
{
    float G = 0.0f, z = 0.0f;
    void setCutoff (float fc, double fs) noexcept
    {
        fc = std::clamp (fc, 1.0f, float (fs) * 0.49f);
        const float g = std::tan (kPi * fc / float (fs));
        G = g / (1.0f + g);
    }
    void reset() noexcept { z = 0.0f; }
    float lp (float x) noexcept
    {
        const float v = (x - z) * G;
        const float y = v + z;
        z = flushDenormal (y + v);
        return y;
    }
    float hp (float x) noexcept { return x - lp (x); }
};

// Simper/Cytomic trapezoidal state-variable filter.
struct SVF
{
    float a1 = 0, a2 = 0, a3 = 0, k = 1.414f;
    float ic1 = 0, ic2 = 0;
    float low = 0, band = 0, high = 0;

    void set (float fc, float q, double fs) noexcept
    {
        fc = std::clamp (fc, 5.0f, float (fs) * 0.49f);
        const float g = std::tan (kPi * fc / float (fs));
        k = 1.0f / std::max (q, 0.05f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void setK (float fc, float kIn, double fs) noexcept
    {
        fc = std::clamp (fc, 5.0f, float (fs) * 0.49f);
        const float g = std::tan (kPi * fc / float (fs));
        k = kIn;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void reset() noexcept { ic1 = ic2 = low = band = high = 0.0f; }
    void process (float x) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = flushDenormal (2.0f * v1 - ic1);
        ic2 = flushDenormal (2.0f * v2 - ic2);
        low = v2; band = v1; high = x - k * v1 - v2;
    }
    float lp (float x) noexcept { process (x); return low; }
    float hp (float x) noexcept { process (x); return high; }
    float bp (float x) noexcept { process (x); return band; }
};

// Linkwitz-Riley 4th-order two-way split (two cascaded Butterworth SVFs per side).
struct LR4Split
{
    SVF lp1, lp2, hp1, hp2;
    void set (float fc, double fs) noexcept
    {
        for (auto* f : { &lp1, &lp2, &hp1, &hp2 }) f->set (fc, 0.70710678f, fs);
    }
    void reset() noexcept { lp1.reset(); lp2.reset(); hp1.reset(); hp2.reset(); }
    void process (float x, float& low, float& high) noexcept
    {
        low = lp2.lp (lp1.lp (x));
        high = hp2.hp (hp1.hp (x));
    }
};

// Circular delay line with Hermite fractional read. Size rounded up to power of two.
struct DelayLine
{
    std::vector<float> buf;
    int mask = 0, write = 0;

    void prepare (int maxSamples)
    {
        int size = 1;
        while (size < maxSamples + 4) size <<= 1;
        buf.assign ((size_t) size, 0.0f);
        mask = size - 1;
        write = 0;
    }
    void reset() noexcept { std::fill (buf.begin(), buf.end(), 0.0f); write = 0; }
    int capacity() const noexcept { return mask - 3; }
    void push (float x) noexcept { buf[(size_t) write] = x; write = (write + 1) & mask; }

    // delay in samples, >= 1 (sample pushed last has delay 1)
    float read (float delay) const noexcept
    {
        delay = std::clamp (delay, 1.0f, float (mask - 3));
        const float pos = float (write) - delay;
        const float fl = std::floor (pos);
        const float t = pos - fl;
        const int i = (int) fl;
        return hermite (buf[(size_t) ((i - 1) & mask)], buf[(size_t) (i & mask)],
                        buf[(size_t) ((i + 1) & mask)], buf[(size_t) ((i + 2) & mask)], t);
    }
    float readInt (int delay) const noexcept
    {
        return buf[(size_t) ((write - std::clamp (delay, 1, mask)) & mask)];
    }
};

// Lattice allpass built on a delay line (used for diffusion).
struct Allpass
{
    DelayLine dl;
    void prepare (int maxSamples) { dl.prepare (maxSamples); }
    void reset() noexcept { dl.reset(); }
    float process (float x, float delay, float g) noexcept
    {
        const float d = dl.read (delay);
        const float v = x + g * d;
        dl.push (flushDenormal (v));
        return d - g * v;
    }
};

// First-order allpass (dispersion element for spring models).
struct AP1
{
    float z = 0.0f;
    float process (float x, float a) noexcept
    {
        const float y = a * x + z;
        z = flushDenormal (x - a * y);
        return y;
    }
};

// Host transport snapshot handed to modules each block.
struct Transport
{
    double sampleRate = 48000.0;
    double bpm = 120.0;
    double ppq = 0.0;         // quarter-note position at block start
    bool playing = false;
    int timeSigNum = 4, timeSigDen = 4;

    double samplesPerBeat() const noexcept { return sampleRate * 60.0 / std::max (bpm, 1.0); }
};

// Musical divisions used by every tempo-synced control (value = length in quarter notes).
struct Division { const char* name; double beats; };
inline const std::array<Division, 18>& divisions()
{
    static const std::array<Division, 18> d { {
        { "1/64", 1.0 / 16 }, { "1/32T", 1.0 / 12 }, { "1/32", 1.0 / 8 }, { "1/16T", 1.0 / 6 },
        { "1/16", 0.25 }, { "1/16D", 0.375 }, { "1/8T", 1.0 / 3 }, { "1/8", 0.5 },
        { "1/8D", 0.75 }, { "1/4T", 2.0 / 3 }, { "1/4", 1.0 }, { "1/4D", 1.5 },
        { "1/2T", 4.0 / 3 }, { "1/2", 2.0 }, { "1/2D", 3.0 }, { "1/1", 4.0 },
        { "2/1", 8.0 }, { "4/1", 16.0 } } };
    return d;
}

// Fast in-place Walsh-Hadamard transform for N = 16, orthonormal.
inline void hadamard16 (float* x) noexcept
{
    for (int len = 1; len < 16; len <<= 1)
        for (int i = 0; i < 16; i += len << 1)
            for (int j = i; j < i + len; ++j)
            {
                const float a = x[j], b = x[j + len];
                x[j] = a + b;
                x[j + len] = a - b;
            }
    for (int i = 0; i < 16; ++i) x[i] *= 0.25f;
}

// Raw pointer to a parameter's atomic value.
using ParamPtr = std::atomic<float>*;
inline float pv (ParamPtr p) noexcept { return p->load (std::memory_order_relaxed); }
inline bool pb (ParamPtr p) noexcept { return p->load (std::memory_order_relaxed) > 0.5f; }
inline int pi (ParamPtr p) noexcept { return (int) std::lround (p->load (std::memory_order_relaxed)); }

} // namespace bridge
