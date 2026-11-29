#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Grit": lo-fi texture + dynamics.
//  Texture: Warble (wow/flutter pitch drift), Crush (bit depth + sample-rate reduction),
//  Age (bandwidth narrowing + slight mono), Dust (hiss + vinyl-style crackle), Fade (random dropouts).
//  Dynamics: stereo-linked compressor -> 3-band upward/downward "squash" compressor ->
//  clipper (soft / hard / warm) -> zero-latency peak limiter with ceiling.
class GritModule final : public ModuleBase
{
public:
    explicit GritModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "grt_on", "grt_mix")
    {
        dustP = param ("grt_dust"); warbleP = param ("grt_warble"); crushP = param ("grt_crush");
        ageP = param ("grt_age"); fadeP = param ("grt_fade");
        thrP = param ("grt_comp_thresh"); ratioP = param ("grt_comp_ratio"); attP = param ("grt_comp_attack");
        relP = param ("grt_comp_release"); makeupP = param ("grt_comp_makeup");
        ottP = param ("grt_ott"); ottTimeP = param ("grt_ott_time"); ottUpP = param ("grt_ott_up"); ottDownP = param ("grt_ott_down");
        clipP = param ("grt_clip"); clipModeP = param ("grt_clip_mode"); limitP = param ("grt_limit"); ceilP = param ("grt_ceiling");
    }

private:
    struct Band { float env = 0.0f; };

    void prepareModule (double fs, int) override
    {
        for (auto& d : warbleLine) d.prepare ((int) (fs * 0.05));
        for (auto& s : split1) s.set (120.0f, fs);
        for (auto& s : split2) s.set (2500.0f, fs);
        for (auto& h : hissLP) h.setCutoff (9000.0f, fs);
        for (auto& c : crackleBP) c.set (2200.0f, 0.8f, fs);
        fadeS.prepare (fs, 25.0f);
    }

    void resetState() override
    {
        for (auto& d : warbleLine) d.reset();
        for (auto& s : split1) s.reset();
        for (auto& s : split2) s.reset();
        for (auto& f : ageLP) f.reset();
        for (auto& f : ageHP) f.reset();
        for (auto& h : hissLP) h.reset();
        for (auto& c : crackleBP) c.reset();
        for (auto& b : bands) b.env = 0.0f;
        compEnvDb = 0.0f; compGrDb = 0.0f; limG = 1.0f;
        holdCount = 0; held[0] = held[1] = 0.0f;
        wowPh = flPh = drift = 0.0f;
        fadeS.reset (1.0f); fadeTimer = 0;
    }

    static float coeff (double fs, float ms) noexcept { return std::exp (-1.0f / (float (fs) * std::max (ms, 0.01f) * 0.001f)); }

    void processWet (float* L, float* R, int n, const Transport&) override
    {
        const float fs = (float) sr;
        const float warble = pv (warbleP), crush = pv (crushP), age = pv (ageP), dust = pv (dustP), fadeAmt = pv (fadeP);
        const float lpHz = 20000.0f * std::pow (2500.0f / 20000.0f, age);
        const float hpHz = 20.0f * std::pow (250.0f / 20.0f, age);
        for (int c = 0; c < 2; ++c) { ageLP[(size_t) c].set (lpHz, 0.707f, sr); ageHP[(size_t) c].setCutoff (hpHz, sr); }
        const float bits = 16.0f - crush * 12.0f;
        const float q = std::exp2 (bits - 1.0f);
        const int holdLen = 1 + (int) (crush * crush * 20.0f);

        const float thr = pv (thrP), ratio = pv (ratioP);
        const float cAtt = coeff (sr, pv (attP)), cRel = coeff (sr, pv (relP));
        const float makeup = dbToGain (pv (makeupP));
        const float ott = pv (ottP), tScale = pv (ottTimeP), up = pv (ottUpP), down = pv (ottDownP);
        static constexpr float bAtt[3] = { 47.8f, 22.4f, 13.5f }, bRel[3] = { 282.0f, 282.0f, 132.0f };
        float baC[3], brC[3];
        for (int b = 0; b < 3; ++b) { baC[b] = coeff (sr, bAtt[b] * tScale); brC[b] = coeff (sr, bRel[b] * tScale); }
        const float clipDb = pv (clipP);
        const float clipG = dbToGain (clipDb);
        const int clipMode = pi (clipModeP);
        const bool limit = pb (limitP);
        const float ceil = dbToGain (pv (ceilP));
        const float limRel = coeff (sr, 80.0f), limAtt = coeff (sr, 0.2f);

        for (int i = 0; i < n; ++i)
        {
            float x[2] = { L[i], R[i] };

            // ---- texture ----
            if (warble > 0.0f)
            {
                wowPh += 0.55f / fs; if (wowPh >= 1.0f) wowPh -= 1.0f;
                flPh += 7.1f / fs; if (flPh >= 1.0f) flPh -= 1.0f;
                drift += (noise.next() - drift) * 0.00004f;
                const float d = 1.0f + warble * fs * (0.0035f * (1.0f + std::sin (kTwoPi * wowPh))
                                                      + 0.0003f * (1.0f + std::sin (kTwoPi * flPh))
                                                      + 0.004f * (1.0f + drift));
                for (int c = 0; c < 2; ++c) { warbleLine[(size_t) c].push (x[c]); x[c] = warbleLine[(size_t) c].read (d); }
            }
            if (crush > 0.0f)
            {
                if (++holdCount >= holdLen) { holdCount = 0; held[0] = x[0]; held[1] = x[1]; }
                for (int c = 0; c < 2; ++c) x[c] = std::round (held[c] * q) / q;
            }
            if (age > 0.0f)
            {
                for (int c = 0; c < 2; ++c) x[c] = ageHP[(size_t) c].hp (ageLP[(size_t) c].lp (x[c]));
                const float m = 0.5f * (x[0] + x[1]), s = 0.5f * (x[0] - x[1]) * (1.0f - 0.5f * age);
                x[0] = m + s; x[1] = m - s;
            }
            if (dust > 0.0f)
            {
                for (int c = 0; c < 2; ++c)
                {
                    float imp = 0.0f;
                    if (noise.uniform01() < dust * 28.0f / fs) imp = noise.next() * dust * 3.0f;
                    x[c] += hissLP[(size_t) c].lp (noise.next()) * dust * 0.006f + crackleBP[(size_t) c].bp (imp);
                }
            }
            if (fadeAmt > 0.0f)
            {
                if (fadeTimer > 0) { if (--fadeTimer == 0) fadeS.setTarget (1.0f); }
                else if (noise.uniform01() < fadeAmt * 0.9f / fs)
                {
                    fadeTimer = (int) (fs * (0.05f + 0.25f * noise.uniform01()));
                    fadeS.setTarget (1.0f - fadeAmt * (0.5f + 0.45f * noise.uniform01()));
                }
                const float fg = fadeS.next();
                x[0] *= fg; x[1] *= fg;
            }

            // ---- compressor (stereo linked, soft knee) ----
            {
                const float lvl = gainToDb (std::max (std::abs (x[0]), std::abs (x[1])));
                const float over = lvl - thr;
                const float knee = 6.0f;
                float gr = 0.0f;
                if (over > knee * 0.5f) gr = over * (1.0f - 1.0f / ratio);
                else if (over > -knee * 0.5f) { const float k = over + knee * 0.5f; gr = (1.0f - 1.0f / ratio) * k * k / (2.0f * knee); }
                const float c = gr > compGrDb ? cAtt : cRel;
                compGrDb = gr + (compGrDb - gr) * c;
                const float g = dbToGain (-compGrDb) * makeup;
                x[0] *= g; x[1] *= g;
            }

            // ---- 3-band upward/downward squash ----
            if (ott > 0.0f)
            {
                float out[2] = { 0.0f, 0.0f };
                float bandSig[3][2];
                for (int c = 0; c < 2; ++c)
                {
                    float lo, rest, mid, hi;
                    split1[(size_t) c].process (x[c], lo, rest);
                    split2[(size_t) c].process (rest, mid, hi);
                    bandSig[0][c] = lo; bandSig[1][c] = mid; bandSig[2][c] = hi;
                }
                for (int b = 0; b < 3; ++b)
                {
                    const float a = std::max (std::abs (bandSig[b][0]), std::abs (bandSig[b][1]));
                    auto& e = bands[(size_t) b].env;
                    e = a + (e - a) * (a > e ? baC[b] : brC[b]);
                    const float lvl = gainToDb (e);
                    float gDb = 0.0f;
                    if (lvl > -24.0f) gDb -= down * (lvl + 24.0f) * (1.0f - 1.0f / 10.0f);
                    if (lvl < -40.0f && lvl > -78.0f) gDb += std::min (up * (-40.0f - lvl) * (1.0f - 1.0f / 3.0f), 20.0f);
                    const float g = dbToGain (gDb + 3.0f * ott);
                    out[0] += bandSig[b][0] * g;
                    out[1] += bandSig[b][1] * g;
                }
                x[0] += (out[0] - x[0]) * ott;
                x[1] += (out[1] - x[1]) * ott;
            }

            // ---- clipper ----
            if (clipDb > 0.01f)
            {
                for (int c = 0; c < 2; ++c)
                {
                    float y = x[c] * clipG;
                    if (clipMode == 0) y = fastTanh (y);
                    else if (clipMode == 1) y = std::clamp (y, -1.0f, 1.0f);
                    else { y = std::clamp (y, -1.0f, 1.0f); y = 1.5f * y - 0.5f * y * y * y; }
                    x[c] = y;
                }
            }

            // ---- limiter ----
            if (limit)
            {
                const float pk = std::max (std::abs (x[0]), std::abs (x[1]));
                const float req = pk > ceil ? ceil / pk : 1.0f;
                limG = req < limG ? req + (limG - req) * limAtt : req + (limG - req) * limRel;
                for (int c = 0; c < 2; ++c) x[c] = std::clamp (x[c] * limG, -ceil, ceil);
            }

            L[i] = x[0]; R[i] = x[1];
        }
    }

    ParamPtr dustP, warbleP, crushP, ageP, fadeP, thrP, ratioP, attP, relP, makeupP, ottP, ottTimeP, ottUpP, ottDownP,
             clipP, clipModeP, limitP, ceilP;
    std::array<DelayLine, 2> warbleLine;
    std::array<SVF, 2> ageLP, crackleBP;
    std::array<OnePole, 2> ageHP, hissLP;
    std::array<LR4Split, 2> split1, split2;
    std::array<Band, 3> bands;
    float compEnvDb = 0.0f, compGrDb = 0.0f, limG = 1.0f;
    int holdCount = 0; float held[2] {};
    float wowPh = 0, flPh = 0, drift = 0;
    Smoother fadeS; int fadeTimer = 0;
    Noise noise { 0x6A17u };
};
} // namespace bridge
