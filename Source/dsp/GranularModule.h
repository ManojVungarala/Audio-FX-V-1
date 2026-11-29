#pragma once

#include "ModuleBase.h"

namespace bridge
{
// "Cloud": granular texture engine.
//  - 8 s stereo capture buffer, up to 256 simultaneous grains (Polyphony), density up to 400 grains/s
//    or tempo-synced triggering
//  - position / spray, pitch with random spread and musical quantisation, reverse probability,
//    four window shapes, stereo spread, feedback into the buffer (ambient washes), freeze
//  - Low Keep: everything below the crossover bypasses the granulator untouched, so sub and kick
//    stay tight and mono-compatible in bass-heavy material
class GranularModule final : public ModuleBase
{
public:
    static constexpr int kMaxGrains = 256;
    static constexpr int kWin = 1024;

    explicit GranularModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "grn_on", "grn_mix")
    {
        sizeP = param ("grn_size"); densP = param ("grn_density"); syncP = param ("grn_sync"); divP = param ("grn_div");
        voicesP = param ("grn_voices"); posP = param ("grn_position"); sprayP = param ("grn_spray");
        pitchP = param ("grn_pitch"); pSprayP = param ("grn_pitch_spray"); quantP = param ("grn_quant");
        revP = param ("grn_reverse"); shapeP = param ("grn_shape"); spreadP = param ("grn_spread");
        fbP = param ("grn_feedback"); freezeP = param ("grn_freeze"); lowKeepP = param ("grn_lowkeep");
        toneP = param ("grn_tone");
        buildWindows();
    }

private:
    struct Grain
    {
        bool active = false;
        double pos = 0.0;
        float inc = 1.0f, wpos = 0.0f, winc = 0.0f, gl = 0.0f, gr = 0.0f;
        int start = 0;
    };

    void buildWindows()
    {
        for (int i = 0; i <= kWin; ++i)
        {
            const float x = (float) i / kWin;
            win[0][(size_t) i] = 0.5f - 0.5f * std::cos (kTwoPi * x);
            const float a = 0.3f;
            win[1][(size_t) i] = x < a * 0.5f ? 0.5f * (1.0f - std::cos (kTwoPi * x / a))
                               : x > 1.0f - a * 0.5f ? 0.5f * (1.0f - std::cos (kTwoPi * (1.0f - x) / a)) : 1.0f;
            win[2][(size_t) i] = 1.0f - std::abs (2.0f * x - 1.0f);
            win[3][(size_t) i] = x < 0.03f ? x / 0.03f : std::exp (-5.0f * (x - 0.03f)) * (1.0f - x) * 1.2f;
        }
    }

    void prepareModule (double fs, int) override
    {
        int size = 1;
        while (size < (int) (fs * 8.0)) size <<= 1;
        bufL.assign ((size_t) size, 0.0f);
        bufR.assign ((size_t) size, 0.0f);
        mask = size - 1;
        usable = (int) (fs * 8.0) - 256;
        normS.prepare (fs, 150.0f);
    }

    void resetState() override
    {
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        writePos = 0;
        for (auto& g : grains) g.active = false;
        std::fill (std::begin (fbL), std::end (fbL), 0.0f);
        std::fill (std::begin (fbR), std::end (fbR), 0.0f);
        for (auto& x : split) x.reset();
        for (auto& t : tone) t.reset();
        schedPhase = 1.0;
        normS.reset (0.5f);
    }

    float quantise (float semis, int mode) noexcept
    {
        static const int sets[5][8] = {
            { 0 }, { 0 }, { 0, 7 }, { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 } };
        static const int sizes[5] = { 0, 1, 2, 7, 7 };
        if (mode <= 0) return semis;
        const float oct = std::floor (semis / 12.0f);
        const float rem = semis - oct * 12.0f;
        float best = 0.0f, bestD = 100.0f;
        for (int k = 0; k <= sizes[mode]; ++k)
        {
            const float cand = k == sizes[mode] ? 12.0f : (float) sets[mode][k];
            const float d = std::abs (cand - rem);
            if (d < bestD) { bestD = d; best = cand; }
        }
        return oct * 12.0f + best;
    }

    void spawn (int offset, int blockStart)
    {
        const int voices = std::clamp (pi (voicesP), 1, kMaxGrains);
        int activeCount = 0, freeIdx = -1;
        for (int k = 0; k < kMaxGrains; ++k)
        {
            if (grains[(size_t) k].active) ++activeCount;
            else if (freeIdx < 0 && k < voices) freeIdx = k;
        }
        if (freeIdx < 0 || activeCount >= voices) return;

        const float fs = (float) sr;
        const int len = (int) std::clamp (pv (sizeP) * 0.001f * fs, 64.0f, 2.0f * fs);
        float semis = pv (pitchP) + quantise (rng.next() * pv (pSprayP), pi (quantP));
        const float ratio = std::exp2 (semis / 12.0f);
        const bool rev = rng.uniform01() < pv (revP);
        const float inc = rev ? -ratio : ratio;

        float minDelay = 64.0f;
        if (! pb (freezeP) && inc > 1.0f) minDelay += (float) len * (inc - 1.0f);
        if (inc < 0.0f) minDelay += (float) len * ratio;   // reverse grain runs back from its start
        float delay = pv (posP) * (float) usable * 0.5f + pv (sprayP) * rng.uniform01() * fs * 1.5f;
        delay = std::clamp (std::max (delay, minDelay), 64.0f, (float) usable - (float) len * ratio - 64.0f);

        const float pan = std::clamp (pv (spreadP) * rng.next(), -1.0f, 1.0f);
        auto& g = grains[(size_t) freeIdx];
        g.active = true;
        g.start = offset;
        g.pos = (double) (blockStart + offset) - (double) delay;
        g.inc = inc;
        g.wpos = 0.0f;
        g.winc = (float) kWin / (float) len;
        g.gl = std::cos ((pan + 1.0f) * 0.25f * kPi) * 1.41421f;
        g.gr = std::sin ((pan + 1.0f) * 0.25f * kPi) * 1.41421f;
    }

    void processWet (float* L, float* R, int n, const Transport& t) override
    {
        const float fs = (float) sr;
        const float lowKeep = pv (lowKeepP);
        const bool useSplit = lowKeep > 21.0f;
        for (auto& x : split) x.set (lowKeep, sr);
        for (auto& tf : tone) tf.set (pv (toneP), 0.707f, sr);

        float lowL[kMaxChunk], lowR[kMaxChunk];
        const bool freeze = pb (freezeP);
        const float fb = pv (fbP) * 0.95f;
        const int blockStart = writePos;

        // 1) write input (minus the low band) + last block's feedback into the buffer
        for (int i = 0; i < n; ++i)
        {
            float hl = L[i], hr = R[i];
            if (useSplit)
            {
                split[0].process (L[i], lowL[i], hl);
                split[1].process (R[i], lowR[i], hr);
            }
            else lowL[i] = lowR[i] = 0.0f;

            if (! freeze)
            {
                const int w = (blockStart + i) & mask;
                bufL[(size_t) w] = hl + fb * fastTanh (fbL[i]);
                bufR[(size_t) w] = hr + fb * fastTanh (fbR[i]);
            }
        }
        if (! freeze) writePos = (blockStart + n) & mask;

        // 2) schedule new grains in this block
        double rate;
        if (pb (syncP))
        {
            const double beats = divisions()[(size_t) std::clamp (pi (divP), 0, (int) divisions().size() - 1)].beats;
            rate = 1.0 / std::max (beats * t.samplesPerBeat(), 16.0);
        }
        else rate = pv (densP) / fs;

        const int headPos = freeze ? writePos - n : blockStart;   // frozen buffer: positions relative to last head
        for (int i = 0; i < n; ++i)
        {
            schedPhase += rate;
            if (schedPhase >= 1.0)
            {
                schedPhase -= 1.0;
                if (! pb (syncP)) schedPhase -= 0.25 * rng.uniform01() * pv (sprayP);
                spawn (i, freeze ? headPos : blockStart);
            }
        }

        // 3) render grains
        float accL[kMaxChunk] {}, accR[kMaxChunk] {};
        const int shape = std::clamp (pi (shapeP), 0, 3);
        const float* wt = win[(size_t) shape].data();
        for (auto& g : grains)
        {
            if (! g.active) continue;
            for (int i = g.start; i < n; ++i)
            {
                const int wi = (int) g.wpos;
                if (wi >= kWin) { g.active = false; break; }
                const float wf = g.wpos - (float) wi;
                const float w = wt[wi] + (wt[wi + 1] - wt[wi]) * wf;
                const double fl = std::floor (g.pos);
                const int idx = (int) (int64_t) fl;
                const float fr = (float) (g.pos - fl);
                const auto m1 = (size_t) ((idx - 1) & mask), z0 = (size_t) (idx & mask),
                           p1 = (size_t) ((idx + 1) & mask), p2 = (size_t) ((idx + 2) & mask);
                const float sl = hermite (bufL[m1], bufL[z0], bufL[p1], bufL[p2], fr);
                const float sr2 = hermite (bufR[m1], bufR[z0], bufR[p1], bufR[p2], fr);
                accL[i] += sl * w * g.gl;
                accR[i] += sr2 * w * g.gr;
                g.pos += g.inc;
                g.wpos += g.winc;
            }
            g.start = 0;
        }

        // 4) overlap normalisation, tone, low band back in
        const float overlap = pb (syncP) ? (float) (rate * fs) * pv (sizeP) * 0.001f
                                         : pv (densP) * pv (sizeP) * 0.001f;
        const float voicesF = (float) std::clamp (pi (voicesP), 1, kMaxGrains);
        normS.setTarget (1.0f / std::sqrt (std::clamp (std::min (overlap, voicesF), 1.0f, 512.0f)));
        for (int i = 0; i < n; ++i)
        {
            const float g = normS.next();
            const float ol = tone[0].lp (accL[i] * g);
            const float orr = tone[1].lp (accR[i] * g);
            fbL[i] = ol; fbR[i] = orr;
            L[i] = ol + lowL[i];
            R[i] = orr + lowR[i];
        }
        for (int i = n; i < kMaxChunk; ++i) fbL[i] = fbR[i] = 0.0f;
    }

    ParamPtr sizeP, densP, syncP, divP, voicesP, posP, sprayP, pitchP, pSprayP, quantP, revP, shapeP,
             spreadP, fbP, freezeP, lowKeepP, toneP;
    std::array<std::array<float, kWin + 1>, 4> win {};
    std::vector<float> bufL, bufR;
    int mask = 0, usable = 0, writePos = 0;
    std::array<Grain, kMaxGrains> grains;
    float fbL[kMaxChunk] {}, fbR[kMaxChunk] {};
    std::array<LR4Split, 2> split;
    std::array<SVF, 2> tone;
    double schedPhase = 1.0;
    Smoother normS;
    Noise rng { 0xC10D5EEDu };
};
} // namespace bridge
