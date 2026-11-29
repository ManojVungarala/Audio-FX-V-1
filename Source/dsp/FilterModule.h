#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Sculpt": multimode filter.
//  - Clean ZDF state-variable modes: LP12, LP24, HP12, HP24, BP, Notch
//  - SEM-style 12 dB OTA filter with continuous LP -> Notch -> HP morph and soft saturating integrators
//  - Two Sallen-Key (Korg35 topology) styles, inspired by the two classic revisions of a
//    well-known semi-modular monosynth: "Rev1" = diode-clipped, screaming resonance;
//    "Rev2" = OTA-style softer saturation. Each in LP and HP.
//  - Feedback comb, positive (+) and negative (-) polarity, tuned by cutoff.
// Independent modulators: tempo-synced LFO and an envelope follower, both on cutoff.
class FilterModule final : public ModuleBase
{
public:
    enum Type { LP12, LP24, HP12, HP24, BP, Notch, SEM, MS1LP, MS1HP, MS2LP, MS2HP, CombPos, CombNeg };

    explicit FilterModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "flt_on", "flt_mix")
    {
        typeP = param ("flt_type"); cutoffP = param ("flt_cutoff"); resP = param ("flt_res");
        driveP = param ("flt_drive"); morphP = param ("flt_morph"); lfoRateP = param ("flt_lfo_rate");
        lfoDepthP = param ("flt_lfo_depth"); envDepthP = param ("flt_env_depth");
    }

private:
    // One-pole TPT section with "feedback output" for Korg35 loops.
    struct K1
    {
        float G = 0, beta = 0, z = 0;
        float lp (float x) noexcept { const float v = (x - z) * G; const float y = v + z; z = flushDenormal (y + v); return y; }
        float hp (float x) noexcept { return x - lp (x); }
        float fb() const noexcept { return beta * z; }
    };

    struct Channel
    {
        SVF a, b;
        K1 k1, k2, k3;
        DelayLine comb;
        OnePole combDamp;
        float combLast = 0.0f;
        void reset() { a.reset(); b.reset(); k1 = {}; k2 = {}; k3 = {}; comb.reset(); combDamp.reset(); combLast = 0.0f; }
    };

    void prepareModule (double fs, int) override
    {
        for (auto& c : ch) c.comb.prepare ((int) (fs / 15.0) + 8);
        logCut.prepare (fs, 20.0f);
        resS.prepare (fs, 20.0f);
        driveS.prepare (fs, 20.0f);
        morphS.prepare (fs, 20.0f);
        env.prepare (fs, 4.0f, 160.0f);
    }

    void resetState() override
    {
        for (auto& c : ch) c.reset();
        logCut.reset (std::log2 (pv (cutoffP)));
        resS.reset (pv (resP));
        driveS.reset (pv (driveP));
        morphS.reset (pv (morphP));
        env.reset();
    }

    static float diodeClip (float x) noexcept
    {
        // asymmetric exponential clipper, hotter on the positive side
        return x >= 0.0f ? (1.0f - std::exp (-1.6f * x)) / 1.6f * 1.15f
                         : -(1.0f - std::exp (1.3f * x)) / 1.3f;
    }

    void processWet (float* L, float* R, int n, const Transport& t) override
    {
        const int type = pi (typeP);
        if (type != lastType) { for (auto& c : ch) c.reset(); lastType = type; }

        logCut.setTarget (std::log2 (pv (cutoffP)));
        resS.setTarget (pv (resP));
        driveS.setTarget (pv (driveP));
        morphS.setTarget (pv (morphP));

        // tempo-synced LFO
        const double beats = divisions()[(size_t) std::clamp (pi (lfoRateP), 0, (int) divisions().size() - 1)].beats;
        const double cycleSamples = beats * t.samplesPerBeat();
        if (t.playing) lfoPhase = std::fmod (t.ppq / beats, 1.0);
        const double lfoInc = 1.0 / std::max (cycleSamples, 1.0);
        const float lfoDepth = pv (lfoDepthP), envDepth = pv (envDepthP);
        const float fs = (float) sr;

        for (int i = 0; i < n; ++i)
        {
            const float lfo = std::sin (kTwoPi * (float) lfoPhase);
            lfoPhase += lfoInc; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
            const float e = std::min (env.process (0.5f * (L[i] + R[i])) * 3.0f, 1.0f);

            const float oct = logCut.next() + lfo * lfoDepth * 3.0f + e * envDepth * 4.0f;
            const float fc = std::clamp (std::exp2 (oct), 20.0f, fs * 0.45f);
            const float res = resS.next();
            const float driveDb = driveS.next();
            const float drive = dbToGain (driveDb);
            const float comp = 1.0f / std::sqrt (drive);
            const float morph = morphS.next();

            const float g = std::tan (kPi * fc / fs);
            float* io[2] = { L + i, R + i };

            for (int c = 0; c < 2; ++c)
            {
                auto& st = ch[(size_t) c];
                float x = *io[c];
                if (driveDb > 0.01f && type < SEM) x = fastTanh (x * drive) * comp;
                float y = x;

                switch (type)
                {
                    case LP12: case HP12: case BP: case Notch:
                    {
                        setSVF (st.a, g, 2.0f - 1.96f * res);
                        st.a.process (x);
                        y = type == LP12 ? st.a.low : type == HP12 ? st.a.high
                          : type == BP ? st.a.band * (2.0f - 1.96f * res) : st.a.low + st.a.high;
                        break;
                    }
                    case LP24: case HP24:
                    {
                        setSVF (st.a, g, 1.8478f - 0.9f * res);
                        setSVF (st.b, g, 0.7654f - 0.74f * res);
                        st.a.process (x);
                        const float s1 = type == LP24 ? st.a.low : st.a.high;
                        st.b.process (s1);
                        y = type == LP24 ? st.b.low : st.b.high;
                        y = fastTanh (y * 0.7f) / 0.7f; // tame resonant peaks
                        break;
                    }
                    case SEM:
                    {
                        // OTA-style: saturate input and band feedback, never fully self-oscillates
                        const float k = 2.0f - 1.85f * res;
                        setSVF (st.a, g, k);
                        st.a.process (fastTanh (x * drive * 0.8f) / 0.8f * comp);
                        st.a.ic1 = fastTanh (st.a.ic1 * 0.5f) * 2.0f;
                        const float m = morph;
                        const float lpG = 1.0f - m, hpG = m;
                        y = (lpG * st.a.low + hpG * st.a.high) / std::max (std::max (lpG, hpG), 0.5f);
                        break;
                    }
                    case MS1LP: case MS2LP:
                    {
                        const bool rev1 = type == MS1LP;
                        const float K = 0.01f + res * (rev1 ? 1.98f : 1.90f);
                        y = korgLP (st, x * drive, g, K, rev1) * comp;
                        break;
                    }
                    case MS1HP: case MS2HP:
                    {
                        const bool rev1 = type == MS1HP;
                        const float K = 0.01f + res * (rev1 ? 1.98f : 1.90f);
                        y = korgHP (st, x * drive, g, K, rev1) * comp;
                        break;
                    }
                    case CombPos: case CombNeg:
                    {
                        const float fb = (type == CombPos ? 1.0f : -1.0f) * (0.2f + 0.775f * res);
                        const float delay = std::max (fs / fc, 2.0f);
                        st.combDamp.setCutoff (std::min (fc * 12.0f, fs * 0.45f), sr);
                        const float d = st.comb.read (delay);
                        const float w = fastTanh (x + fb * st.combDamp.lp (d));
                        st.comb.push (w);
                        y = (x + w) * 0.5f * std::sqrt (1.0f - fb * fb) * 1.6f;
                        break;
                    }
                    default: break;
                }
                *io[c] = y;
            }
        }
    }

    static void setSVF (SVF& f, float g, float k) noexcept
    {
        f.k = k;
        f.a1 = 1.0f / (1.0f + g * (g + k));
        f.a2 = g * f.a1;
        f.a3 = g * f.a2;
    }

    // Korg35 low-pass (Pirkle ZDF formulation) with nonlinearity in the loop.
    static float korgLP (Channel& s, float x, float g, float K, bool rev1) noexcept
    {
        const float G = g / (1.0f + g);
        s.k1.G = s.k2.G = s.k3.G = G;
        s.k2.beta = (K - K * G) / (1.0f + g);
        s.k3.beta = -1.0f / (1.0f + g);
        const float alpha0 = 1.0f / (1.0f - K * G + K * G * G);
        const float y1 = s.k1.lp (x);
        const float S35 = s.k3.fb() + s.k2.fb();
        float u = alpha0 * (y1 + S35);
        u = rev1 ? diodeClip (u) : fastTanh (u);
        const float y = K * s.k2.lp (u);
        s.k3.hp (y);
        return y / K;
    }

    // Korg35 high-pass.
    static float korgHP (Channel& s, float x, float g, float K, bool rev1) noexcept
    {
        const float G = g / (1.0f + g);
        s.k1.G = s.k2.G = s.k3.G = G;
        s.k2.beta = -G / (1.0f + g);
        s.k3.beta = 1.0f / (1.0f + g);
        const float alpha0 = 1.0f / (1.0f - K * G + K * G * G);
        const float y1 = s.k1.hp (x);
        const float S35 = s.k2.fb() + s.k3.fb();
        float u = alpha0 * (y1 + S35);
        u = rev1 ? diodeClip (u) : fastTanh (u);
        const float y = K * u;
        s.k3.lp (s.k2.hp (y));
        return y / K;
    }

    ParamPtr typeP, cutoffP, resP, driveP, morphP, lfoRateP, lfoDepthP, envDepthP;
    std::array<Channel, 2> ch;
    Smoother logCut, resS, driveS, morphS;
    EnvelopeFollower env;
    double lfoPhase = 0.0;
    int lastType = -1;
};
} // namespace bridge
