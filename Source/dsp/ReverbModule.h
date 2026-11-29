#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Halo": algorithmic reverb.
//  Core: 16-line feedback delay network, Hadamard mixing, per-line modulated Hermite reads,
//  per-line allpass diffusion inside the loop, two-band decay (bass multiplier) plus damping,
//  input diffusion chain whose length sets the attack ("Bloom" has a deliberately slow swell),
//  early-reflection tap pattern per space, optional pitch-shifted feedback (Shimmer), Freeze.
//  "Spring" uses a separate model: three dispersive allpass cascades in tuned feedback loops
//  per channel, which gives the characteristic chirp/drip.
class ReverbModule final : public ModuleBase
{
public:
    enum Algo { Spring, Room, Chamber, Hall, Plate, Cathedral, Bloom, Shimmer };
    static constexpr int N = 16;

    explicit ReverbModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "rev_on", "rev_mix")
    {
        algoP = param ("rev_algo"); sizeP = param ("rev_size"); decayP = param ("rev_decay");
        preP = param ("rev_predelay"); dampP = param ("rev_damp"); bassP = param ("rev_bass");
        lowCutP = param ("rev_lowcut"); diffP = param ("rev_diffusion"); modDP = param ("rev_mod_depth");
        modRP = param ("rev_mod_rate"); widthP = param ("rev_width"); shimP = param ("rev_shimmer");
        intervalP = param ("rev_interval"); freezeP = param ("rev_freeze");
    }

private:
    struct Spec { float scale, er, inDiff, loopAP, mod, bright; };
    static const Spec& spec (int a)
    {
        static const Spec s[8] = {
            { 0.40f, 0.00f, 0.4f, 0.0f, 0.2f, 0.6f },   // Spring (FDN unused)
            { 0.32f, 0.70f, 0.5f, 0.3f, 0.3f, 0.9f },   // Room
            { 0.55f, 0.50f, 0.8f, 0.6f, 0.4f, 0.8f },   // Chamber
            { 1.00f, 0.25f, 1.0f, 0.7f, 0.8f, 0.85f },  // Hall
            { 0.65f, 0.00f, 0.7f, 0.9f, 0.5f, 1.0f },   // Plate
            { 1.50f, 0.20f, 1.3f, 0.8f, 1.0f, 0.8f },   // Cathedral
            { 1.80f, 0.00f, 3.0f, 0.9f, 1.3f, 0.75f },  // Bloom
            { 1.80f, 0.00f, 2.5f, 0.9f, 1.2f, 0.9f },   // Shimmer
        };
        return s[std::clamp (a, 0, 7)];
    }

    static constexpr float baseMs[N] = { 31.7f, 37.1f, 41.3f, 43.7f, 47.9f, 53.3f, 59.1f, 61.7f,
                                          67.3f, 71.9f, 73.1f, 79.3f, 83.9f, 89.1f, 94.7f, 99.3f };
    static constexpr float apMs[N] = { 3.1f, 4.3f, 5.7f, 2.9f, 6.1f, 3.7f, 4.9f, 5.3f,
                                        3.3f, 4.1f, 6.7f, 2.3f, 5.9f, 3.9f, 4.7f, 6.3f };
    static constexpr float sgnL[N] = { 1, -1, 1, 1, -1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, -1 };
    static constexpr float sgnR[N] = { 1, 1, -1, 1, 1, -1, -1, 1, -1, 1, 1, -1, 1, -1, 1, -1 };
    static constexpr float inDiffMsL[4] = { 4.77f, 3.59f, 12.7f, 9.3f };
    static constexpr float inDiffMsR[4] = { 4.31f, 3.87f, 11.3f, 10.1f };
    static constexpr float erMs[12] = { 7.1f, 11.3f, 17.9f, 23.2f, 29.7f, 31.1f, 37.7f, 43.2f, 47.9f, 53.1f, 61.3f, 67.7f };
    static constexpr float springMs[3] = { 37.3f, 43.9f, 51.7f };
    static constexpr int kSpringAP = 40;

    struct Line
    {
        DelayLine dl;
        Allpass ap;
        OnePole lowSplit, damp;
        Smoother len;
        float gLow = 0.5f, gHigh = 0.5f, phase = 0.0f, rateMul = 1.0f;
    };

    struct SpringUnit
    {
        DelayLine dl;
        std::array<AP1, kSpringAP> ap;
        OnePole lp, hp;
        float g = 0.5f;
    };

    void prepareModule (double fs, int) override
    {
        for (int i = 0; i < N; ++i)
        {
            auto& l = lines[(size_t) i];
            l.dl.prepare ((int) (fs * 0.5));
            l.ap.prepare ((int) (fs * 0.03));
            l.len.prepare (fs, 250.0f);
            l.lowSplit.setCutoff (250.0f, fs);
            l.phase = (float) i / N;
            l.rateMul = 0.6f + 0.8f * (float) ((i * 7) % N) / (float) N;
        }
        for (auto& c : inDiff) for (auto& a : c) a.prepare ((int) (fs * 0.1));
        for (auto& p : pre) p.prepare ((int) (fs * 0.55));
        for (auto& e : er) e.prepare ((int) (fs * 0.2));
        for (auto& c : springs) for (auto& u : c) u.dl.prepare ((int) (fs * 0.15));
        shiftLine.prepare ((int) (fs * 0.2));
        preS.prepare (fs, 80.0f);
        widthS.prepare (fs, 30.0f);
    }

    void resetState() override
    {
        for (auto& l : lines) { l.dl.reset(); l.ap.reset(); l.lowSplit.reset(); l.damp.reset(); }
        updateTargets (true);
        for (auto& c : inDiff) for (auto& a : c) a.reset();
        for (auto& p : pre) p.reset();
        for (auto& e : er) e.reset();
        for (auto& c : springs) for (auto& u : c) { u.dl.reset(); for (auto& a : u.ap) a.z = 0.0f; u.lp.reset(); u.hp.reset(); }
        for (auto& f : inHP) f.reset();
        for (auto& f : outHP) f.reset();
        shiftLine.reset(); shiftLP.reset(); shiftHP.reset();
        shiftPhase = 0.0f;
        preS.reset (pv (preP) * 0.001f * (float) sr);
        widthS.reset (pv (widthP));
        lastAlgo = pi (algoP);
    }

    void updateTargets (bool snap)
    {
        const int algo = pi (algoP);
        const auto& sp = spec (algo);
        const float sizeMul = 0.5f + 1.5f * pv (sizeP);
        const bool freeze = pb (freezeP);
        const float t60 = pv (decayP);
        const float bass = pv (bassP);
        const float fs = (float) sr;
        const float dampHz = freeze ? 20000.0f : std::min (pv (dampP) * (0.6f + 0.4f * sp.bright) * 1.15f, fs * 0.45f);

        for (int i = 0; i < N; ++i)
        {
            auto& l = lines[(size_t) i];
            const float lenS = std::min (baseMs[i] * sp.scale * sizeMul * 0.001f * fs, fs * 0.45f);
            if (snap) l.len.reset (lenS); else l.len.setTarget (lenS);
            const float apS = apMs[i] * std::sqrt (sp.scale * sizeMul) * 0.001f * fs;
            const float loopSec = (lenS + apS * sp.loopAP) / fs;
            if (freeze) { l.gLow = l.gHigh = 1.0f; }
            else
            {
                l.gHigh = std::pow (10.0f, -3.0f * loopSec / t60);
                l.gLow = std::min (std::pow (10.0f, -3.0f * loopSec / (t60 * bass)), 0.9995f);
            }
            l.damp.setCutoff (dampHz, sr);
        }

        // springs
        const float springT60 = std::clamp (t60, 0.3f, 8.0f);
        for (auto& c : springs)
            for (int k = 0; k < 3; ++k)
            {
                auto& u = c[(size_t) k];
                const float lenSec = springMs[k] * (0.6f + 0.8f * pv (sizeP)) * 0.001f;
                u.g = freeze ? 0.999f : std::min (std::pow (10.0f, -3.0f * lenSec / springT60), 0.97f);
                u.lp.setCutoff (std::min (pv (dampP) * 0.5f, 5200.0f), sr);
                u.hp.setCutoff (90.0f, sr);
            }

        const float lc = pv (lowCutP);
        for (auto& f : inHP) f.setCutoff (lc, sr);
        for (auto& f : outHP) f.setCutoff (lc, sr);
        shiftLP.setCutoff (7000.0f, sr);
        shiftHP.setCutoff (250.0f, sr);
    }

    float pitchShift (float x, float ratio) noexcept
    {
        const float W = 0.06f * (float) sr;
        shiftLine.push (x);
        shiftPhase += (1.0f - ratio) / W;
        shiftPhase -= std::floor (shiftPhase);
        const float p2 = shiftPhase + 0.5f - std::floor (shiftPhase + 0.5f);
        const float a = shiftLine.read (1.0f + shiftPhase * W) * std::sin (kPi * shiftPhase);
        const float b = shiftLine.read (1.0f + p2 * W) * std::sin (kPi * p2);
        return a + b;
    }

    void processWet (float* L, float* R, int n, const Transport&) override
    {
        const int algo = pi (algoP);
        if (algo != lastAlgo) { resetState(); }
        updateTargets (false);

        const auto& sp = spec (algo);
        const float fs = (float) sr;
        const float sizeMul = 0.5f + 1.5f * pv (sizeP);
        const bool freeze = pb (freezeP);
        const float diff = pv (diffP);
        const float inG = diff * 0.72f;
        const float loopG = diff * 0.55f * sp.loopAP;
        const float modDepth = pv (modDP) * sp.mod * 0.0012f * fs;
        const float modInc = pv (modRP) / fs;
        const float shimmer = algo == Shimmer ? pv (shimP) : 0.0f;
        static constexpr float semis[5] = { 12.0f, 7.0f, 19.0f, -12.0f, 24.0f };
        const float ratio = std::exp2 (semis[std::clamp (pi (intervalP), 0, 4)] / 12.0f);
        const float inDiffScale = sp.inDiff * std::sqrt (sizeMul) * 0.001f * fs;
        const float erScale = sp.scale * sizeMul * 0.001f * fs;
        preS.setTarget (std::max (pv (preP) * 0.001f * fs, 1.0f));
        widthS.setTarget (pv (widthP));
        const float inMute = freeze ? 0.0f : 1.0f;

        for (int i = 0; i < n; ++i)
        {
            const float preD = preS.next();
            pre[0].push (inHP[0].hp (L[i]) * inMute);
            pre[1].push (inHP[1].hp (R[i]) * inMute);
            float xl = pre[0].read (preD), xr = pre[1].read (preD);

            float tailL = 0.0f, tailR = 0.0f, erL = 0.0f, erR = 0.0f;

            if (algo == Spring)
            {
                float xs[2] = { xl, xr };
                float outS[2] = { 0.0f, 0.0f };
                const float sizeK = 0.6f + 0.8f * pv (sizeP);
                for (int c = 0; c < 2; ++c)
                    for (int k = 0; k < 3; ++k)
                    {
                        auto& u = springs[(size_t) c][(size_t) k];
                        const float d = springMs[k] * sizeK * 0.001f * fs * (c == 0 ? 1.0f : 1.031f);
                        float y = u.dl.read (d);
                        float v = y;
                        const float a = 0.58f + 0.03f * (float) k;
                        for (auto& ap : u.ap) v = ap.process (v, a);
                        v = u.hp.hp (u.lp.lp (v));
                        u.dl.push (flushDenormal (fastTanh (xs[c] * 0.6f + u.g * v)));
                        outS[c] += v * (k == 1 ? -1.0f : 1.0f);
                    }
                tailL = outS[0] * 0.9f;
                tailR = outS[1] * 0.9f;
            }
            else
            {
                // input diffusion
                for (int k = 0; k < 4; ++k)
                {
                    xl = inDiff[0][(size_t) k].process (xl, inDiffMsL[k] * inDiffScale, inG);
                    xr = inDiff[1][(size_t) k].process (xr, inDiffMsR[k] * inDiffScale, inG);
                }

                // early reflections
                if (sp.er > 0.0f)
                {
                    er[0].push (pre[0].read (preD));
                    er[1].push (pre[1].read (preD));
                    float gk = 0.85f;
                    for (int k = 0; k < 12; ++k)
                    {
                        const float s = (k & 1) ? -1.0f : 1.0f;
                        erL += s * gk * er[0].read (erMs[k] * erScale + 1.0f);
                        erR += s * gk * er[1].read (erMs[k] * erScale * 1.037f + 1.0f);
                        gk *= 0.82f;
                    }
                    erL *= sp.er * 0.35f; erR *= sp.er * 0.35f;
                }

                // FDN read
                float o[N], a[N];
                for (int k = 0; k < N; ++k)
                {
                    auto& l = lines[(size_t) k];
                    l.phase += modInc * l.rateMul; if (l.phase >= 1.0f) l.phase -= 1.0f;
                    const float d = l.len.next() + modDepth * (1.0f + std::sin (kTwoPi * l.phase)) + 2.0f;
                    o[k] = l.dl.read (d);
                    tailL += sgnL[k] * o[k];
                    tailR += sgnR[k] * o[k];
                    const float lo = l.lowSplit.lp (o[k]);
                    float v = l.gLow * lo + l.gHigh * (o[k] - lo);
                    a[k] = freeze ? v : l.damp.lp (v);
                }
                tailL *= 0.25f; tailR *= 0.25f;

                hadamard16 (a);

                float inj = 0.0f;
                if (shimmer > 0.0f)
                    inj = shimmer * 0.45f * shiftHP.hp (shiftLP.lp (pitchShift (0.5f * (tailL + tailR), ratio)));

                for (int k = 0; k < N; ++k)
                {
                    auto& l = lines[(size_t) k];
                    const float src = (k & 1) ? xr : xl;
                    float w = a[k] + (src * ((k & 2) ? -0.35f : 0.35f) + inj * 0.25f) * inMute;
                    if (loopG > 0.0f)
                        w = l.ap.process (w, apMs[k] * std::sqrt (sp.scale * sizeMul) * 0.001f * fs, loopG);
                    if (! freeze) w = std::clamp (w, -8.0f, 8.0f);
                    l.dl.push (flushDenormal (w));
                }
            }

            float wl = outHP[0].hp (tailL + erL);
            float wr = outHP[1].hp (tailR + erR);
            const float w = widthS.next();
            const float m = 0.5f * (wl + wr), s = 0.5f * (wl - wr) * w;
            L[i] = m + s;
            R[i] = m - s;
        }
    }

    ParamPtr algoP, sizeP, decayP, preP, dampP, bassP, lowCutP, diffP, modDP, modRP, widthP, shimP, intervalP, freezeP;
    std::array<Line, N> lines;
    std::array<std::array<Allpass, 4>, 2> inDiff;
    std::array<DelayLine, 2> pre, er;
    std::array<std::array<SpringUnit, 3>, 2> springs;
    std::array<OnePole, 2> inHP, outHP;
    DelayLine shiftLine;
    OnePole shiftLP, shiftHP;
    float shiftPhase = 0.0f;
    Smoother preS, widthS;
    int lastAlgo = -1;
};
} // namespace bridge
