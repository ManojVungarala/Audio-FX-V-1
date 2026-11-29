#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Drift": stereo echo.
//  Modes: Digital (clean, re-pitching time changes), Tape (saturated loop, wow/flutter, hiss,
//  HF loss), Multi-Head (three playback heads at 1x/2x/3x the repeat time on one tape loop,
//  selectable head combinations, heads panned across the stereo field, as on classic
//  spring/tape space echo units).
//  Stereo modes: Stereo, Ping Pong, Mid/Side. Filters, drive and ducking act on the loop/wet path.
class EchoModule final : public ModuleBase
{
public:
    enum Mode { Digital, Tape, MultiHead };
    enum Stereo { St, PingPong, MidSide };

    explicit EchoModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "dly_on", "dly_mix")
    {
        modeP = param ("dly_mode"); syncP = param ("dly_sync"); divLP = param ("dly_div_l"); divRP = param ("dly_div_r");
        msLP = param ("dly_ms_l"); msRP = param ("dly_ms_r"); linkP = param ("dly_link"); stereoP = param ("dly_stereo");
        headsP = param ("dly_heads"); fbP = param ("dly_feedback"); hpP = param ("dly_hp"); lpP = param ("dly_lp");
        driveP = param ("dly_drive"); wowP = param ("dly_wow"); flutterP = param ("dly_flutter"); noiseP = param ("dly_noise");
        modRateP = param ("dly_mod_rate"); modDepthP = param ("dly_mod_depth"); duckP = param ("dly_duck");
    }

private:
    struct Channel
    {
        DelayLine line;
        Smoother time;
        SVF hp, lp;
        OnePole hiss;
        float fbSig = 0.0f;
        void reset() { line.reset(); hp.reset(); lp.reset(); hiss.reset(); fbSig = 0.0f; }
    };

    void prepareModule (double fs, int) override
    {
        maxDelay = (int) (fs * 8.0);
        for (auto& c : ch) { c.line.prepare (maxDelay + 64); c.time.prepare (fs, 90.0f); c.hiss.setCutoff (6000.0f, fs); }
        fbS.prepare (fs, 30.0f); driveS.prepare (fs, 30.0f);
        duckEnv.prepare (fs, 5.0f, 250.0f);
    }

    void resetState() override
    {
        for (int c = 0; c < 2; ++c) { ch[(size_t) c].reset(); ch[(size_t) c].time.reset (targetTime (c)); }
        fbS.reset (pv (fbP)); driveS.reset (pv (driveP)); duckEnv.reset();
        wowPhase = flutterPhase = modPhase = 0.0f; drift = 0.0f;
    }

    float targetTime (int c) const
    {
        const bool link = pb (linkP);
        const int idx = (c == 1 && ! link) ? 1 : 0;
        float samples;
        if (pb (syncP))
        {
            const int d = std::clamp (pi (idx == 0 ? divLP : divRP), 0, (int) divisions().size() - 1);
            samples = (float) (divisions()[(size_t) d].beats * lastSpb);
        }
        else
            samples = pv (idx == 0 ? msLP : msRP) * 0.001f * (float) sr;

        const float maxT = pi (modeP) == MultiHead ? (float) maxDelay / 3.0f - 64.0f : (float) maxDelay - 64.0f;
        return std::clamp (samples, 8.0f, maxT);
    }

    void processWet (float* L, float* R, int n, const Transport& t) override
    {
        lastSpb = t.samplesPerBeat();
        const int mode = pi (modeP), stereo = pi (stereoP);
        const int heads = pi (headsP);
        static constexpr int headMask[7] = { 1, 2, 4, 3, 6, 5, 7 };
        const int mask = headMask[std::clamp (heads, 0, 6)];
        const int numHeads = ((mask & 1) ? 1 : 0) + ((mask & 2) ? 1 : 0) + ((mask & 4) ? 1 : 0);
        const float headNorm = 1.0f / std::sqrt ((float) numHeads);
        const bool tape = mode != Digital;

        for (int c = 0; c < 2; ++c)
        {
            ch[(size_t) c].time.setTarget (targetTime (c));
            ch[(size_t) c].hp.set (pv (hpP), 0.6f, sr);
            ch[(size_t) c].lp.set (pv (lpP), 0.6f, sr);
        }
        fbS.setTarget (pv (fbP));
        driveS.setTarget (pv (driveP));
        const float wow = tape ? pv (wowP) : 0.0f, flutter = tape ? pv (flutterP) : 0.0f;
        const float hissAmt = tape ? pv (noiseP) * 0.003f : 0.0f;
        const float modDepth = pv (modDepthP) * 0.003f * (float) sr;
        const float modInc = pv (modRateP) / (float) sr;
        const float wowInc = 0.45f / (float) sr, flInc = 6.3f / (float) sr;
        const float duck = pv (duckP);
        const float fs = (float) sr;

        for (int i = 0; i < n; ++i)
        {
            float inL = L[i], inR = R[i];
            if (stereo == MidSide) { const float m = 0.5f * (inL + inR), s = 0.5f * (inL - inR); inL = m; inR = s; }

            // shared modulation (one transport, like a single tape)
            wowPhase += wowInc; if (wowPhase >= 1.0f) wowPhase -= 1.0f;
            flutterPhase += flInc; if (flutterPhase >= 1.0f) flutterPhase -= 1.0f;
            modPhase += modInc; if (modPhase >= 1.0f) modPhase -= 1.0f;
            drift += (noise.next() * 0.02f - drift) * 0.0005f;
            const float tapeMod = (wow * (std::sin (kTwoPi * wowPhase) + 4.0f * drift) * 0.004f
                                   + flutter * std::sin (kTwoPi * flutterPhase) * 0.0004f) * fs;

            const float fb = fbS.next();
            const float drive = dbToGain (driveS.next());
            float out[2];

            for (int c = 0; c < 2; ++c)
            {
                auto& st = ch[(size_t) c];
                const float base = st.time.next();
                const float chorus = modDepth * std::sin (kTwoPi * (modPhase + 0.25f * (float) c));
                const float d = base + tapeMod + chorus + 2.0f;

                float tap = 0.0f;
                if (mode == MultiHead)
                {
                    const float h1 = (mask & 1) ? st.line.read (d) : 0.0f;
                    const float h2 = (mask & 2) ? st.line.read (d * 2.0f) : 0.0f;
                    const float h3 = (mask & 4) ? st.line.read (d * 3.0f) : 0.0f;
                    // feedback uses all enabled heads; output pans head 2 left, head 3 right
                    st.fbSig = (h1 + h2 + h3) * headNorm;
                    const float pan2 = c == 0 ? 1.25f : 0.75f, pan3 = c == 0 ? 0.75f : 1.25f;
                    tap = (h1 + h2 * pan2 + h3 * pan3) * headNorm;
                }
                else
                {
                    tap = st.line.read (d);
                    st.fbSig = tap;
                }

                float f = st.lp.lp (st.hp.hp (st.fbSig));
                if (tape) f = fastTanh (f * drive) / std::sqrt (drive);
                else if (std::abs (f) > 0.9f) f = fastTanh (f);
                f += hissAmt * st.hiss.lp (noise.next());
                st.fbSig = f;
                out[c] = tap;
            }

            float wL, wR;
            if (stereo == PingPong)
            {
                wL = 0.5f * (inL + inR) + fb * ch[1].fbSig;
                wR = fb * ch[0].fbSig;
            }
            else
            {
                wL = inL + fb * ch[0].fbSig;
                wR = inR + fb * ch[1].fbSig;
            }
            ch[0].line.push (flushDenormal (wL));
            ch[1].line.push (flushDenormal (wR));

            if (stereo == MidSide) { const float m = out[0], s = out[1]; out[0] = m + s; out[1] = m - s; }

            const float e = std::min (duckEnv.process (0.5f * (std::abs (L[i]) + std::abs (R[i]))) * 4.0f, 1.0f);
            const float dg = 1.0f - duck * e;
            L[i] = out[0] * dg;
            R[i] = out[1] * dg;
        }
    }

    ParamPtr modeP, syncP, divLP, divRP, msLP, msRP, linkP, stereoP, headsP, fbP, hpP, lpP, driveP,
             wowP, flutterP, noiseP, modRateP, modDepthP, duckP;
    std::array<Channel, 2> ch;
    Smoother fbS, driveS;
    EnvelopeFollower duckEnv;
    Noise noise { 0xBEEF1234u };
    int maxDelay = 0;
    double lastSpb = 24000.0;
    float wowPhase = 0, flutterPhase = 0, modPhase = 0, drift = 0;
};
} // namespace bridge
