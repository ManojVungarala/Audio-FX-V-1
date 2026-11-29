#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Anchor": global utility at the end of the chain.
//  - Tempo-synced variable speed (tape-style re-pitching): Hold (constant speed), Brake
//    (ramps from 1x to the target speed across the cycle), Spin Up (target -> 1x). Cycles are
//    locked to the host's bar/beat grid when the transport runs; speeds above 1x replay audio
//    from the previous cycle so they never need future input. Crossfades hide every jump.
//  - Bass mono below a selectable crossover (LR4), stereo width, output gain.
class UtilityModule final : public ModuleBase
{
public:
    enum SpeedMode { Off, Hold, Brake, SpinUp };

    explicit UtilityModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "utl_on", nullptr)
    {
        monoP = param ("utl_bassmono"); monoFreqP = param ("utl_mono_freq"); widthP = param ("utl_width");
        gainP = param ("utl_gain"); modeP = param ("utl_speed_mode"); speedP = param ("utl_speed"); cycleP = param ("utl_cycle");
    }

private:
    void prepareModule (double fs, int) override
    {
        int size = 1;
        while (size < (int) (fs * 20.0)) size <<= 1;
        bufL.assign ((size_t) size, 0.0f);
        bufR.assign ((size_t) size, 0.0f);
        mask = size - 1;
        maxLag = (double) (fs * 19.0);
        xfadeLen = (int) (fs * 0.015);
        widthS.prepare (fs, 30.0f);
        gainS.prepare (fs, 30.0f);
        monoMix.prepare (fs, 30.0f);
    }

    void resetState() override
    {
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        w = 0; lag = 0.0; oldLag = 0.0; oldSpeed = 1.0; xfade = 0;
        cyclePos = 0.0; lastCycleIndex = -1; lastMode = Off;
        for (auto& s : split) s.reset();
        widthS.reset (pv (widthP));
        gainS.reset (dbToGain (pv (gainP)));
        monoMix.reset (pb (monoP) ? 1.0f : 0.0f);
    }

    void readAt (double delay, float& l, float& r) const noexcept
    {
        const double pos = (double) w - delay;
        const double fl = std::floor (pos);
        const int i = (int) (int64_t) fl;
        const float t = (float) (pos - fl);
        if (delay < 2.0)
        {
            const auto a = (size_t) (i & mask), b = (size_t) ((i + 1) & mask);
            l = bufL[a] + (bufL[b] - bufL[a]) * t;
            r = bufR[a] + (bufR[b] - bufR[a]) * t;
            return;
        }
        const auto m1 = (size_t) ((i - 1) & mask), z0 = (size_t) (i & mask), p1 = (size_t) ((i + 1) & mask), p2 = (size_t) ((i + 2) & mask);
        l = hermite (bufL[m1], bufL[z0], bufL[p1], bufL[p2], t);
        r = hermite (bufR[m1], bufR[z0], bufR[p1], bufR[p2], t);
    }

    void startXfade (double newLag, double currentSpeed) noexcept
    {
        oldLag = lag; oldSpeed = currentSpeed; lag = newLag; xfade = xfadeLen;
    }

    void processWet (float* L, float* R, int n, const Transport& t) override
    {
        const int mode = pi (modeP);
        const double S = pv (speedP);
        const double beat = 4.0 / (double) std::max (t.timeSigDen, 1);   // one beat in quarter notes
        const double bar = beat * (double) std::max (t.timeSigNum, 1);
        const double cycleQ[5] = { beat, 2.0 * beat, bar, 2.0 * bar, 4.0 * bar };
        const double B = cycleQ[std::clamp (pi (cycleP), 0, 4)];
        const double spb = t.samplesPerBeat();
        const double C = std::min (B * spb, maxLag * 0.5);
        const double avg = mode == Hold ? S : 0.5 * (1.0 + S);
        const double lag0 = std::clamp ((avg - 1.0) * C, 0.0, maxLag);

        for (auto& s : split) s.set (pv (monoFreqP), sr);
        widthS.setTarget (pv (widthP));
        gainS.setTarget (dbToGain (pv (gainP)));
        monoMix.setTarget (pb (monoP) ? 1.0f : 0.0f);

        if (mode != lastMode)
        {
            startXfade (mode == Off ? 0.0 : lag, 1.0);
            lastMode = mode;
            lastCycleIndex = -1;
        }

        for (int i = 0; i < n; ++i)
        {
            const auto wi = (size_t) (w & mask);
            bufL[wi] = L[i]; bufR[wi] = R[i];

            double speed = 1.0;
            if (mode != Off)
            {
                // cycle position (host-locked when playing)
                int64_t idx;
                if (t.playing)
                {
                    const double ppq = t.ppq + (double) i / spb;
                    idx = (int64_t) std::floor (ppq / B);
                    cyclePos = (ppq - (double) idx * B) * spb;
                }
                else
                {
                    cyclePos += 1.0;
                    if (cyclePos >= C) cyclePos -= C;
                    idx = lastCycleIndex + (cyclePos < 1.0 ? 1 : 0);
                    if (lastCycleIndex < 0) idx = 0;
                }
                const double frac = std::clamp (cyclePos / std::max (C, 1.0), 0.0, 1.0);
                speed = mode == Hold ? S : mode == Brake ? 1.0 + (S - 1.0) * frac : S + (1.0 - S) * frac;

                if (idx != lastCycleIndex)
                {
                    if (lastCycleIndex >= 0) startXfade (lag0, speed);
                    lastCycleIndex = idx;
                }
            }

            float l, r;
            if (mode == Off && xfade == 0 && lag < 1.0e-9) { l = L[i]; r = R[i]; }
            else readAt (lag, l, r);

            if (xfade > 0)
            {
                float ol, orr;
                readAt (oldLag, ol, orr);
                const float g = (float) xfade / (float) xfadeLen;
                l = l * (1.0f - g) + ol * g;
                r = r * (1.0f - g) + orr * g;
                oldLag = std::clamp (oldLag + 1.0 - oldSpeed, 0.0, maxLag);
                --xfade;
            }

            lag = mode == Off ? 0.0 : std::clamp (lag + 1.0 - speed, 0.0, maxLag);
            ++w;

            // bass mono
            const float mm = monoMix.next();
            if (mm > 0.0f)
            {
                float lo1, hi1, lo2, hi2;
                split[0].process (l, lo1, hi1);
                split[1].process (r, lo2, hi2);
                const float m = 0.5f * (lo1 + lo2);
                l = (lo1 + (m - lo1) * mm) + hi1;
                r = (lo2 + (m - lo2) * mm) + hi2;
            }
            else
            {
                float a, b;
                split[0].process (l, a, b);
                split[1].process (r, a, b);
            }

            const float wd = widthS.next();
            const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * wd;
            const float g = gainS.next();
            L[i] = (mid + side) * g;
            R[i] = (mid - side) * g;
        }
    }

    ParamPtr monoP, monoFreqP, widthP, gainP, modeP, speedP, cycleP;
    std::vector<float> bufL, bufR;
    int mask = 0;
    int64_t w = 0;
    double lag = 0.0, oldLag = 0.0, oldSpeed = 1.0, maxLag = 0.0, cyclePos = 0.0;
    int xfade = 0, xfadeLen = 512;
    int64_t lastCycleIndex = -1;
    int lastMode = Off;
    std::array<LR4Split, 2> split;
    Smoother widthS, gainS, monoMix;
};
} // namespace bridge
