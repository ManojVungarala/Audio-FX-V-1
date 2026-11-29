#pragma once

#include "ModuleBase.h"
#include <juce_dsp/juce_dsp.h>

namespace bridge
{
// "Ember": 4x oversampled saturator with 8 characters.
// Tape, Tube, Transistor, Diode, Transformer, Console, Fuzz, Fold.
// Bias adds even harmonics; Tone is a post tilt EQ; Auto Gain keeps RMS level matched.
class SaturatorModule final : public ModuleBase
{
public:
    enum Type { Tape, Tube, Transistor, Diode, Transformer, Console, Fuzz, Fold };

    explicit SaturatorModule (juce::AudioProcessorValueTreeState& s) : ModuleBase (s, "sat_on", nullptr)
    {
        typeP = param ("sat_type"); driveP = param ("sat_drive"); biasP = param ("sat_bias");
        toneP = param ("sat_tone"); outP = param ("sat_output"); autoP = param ("sat_autogain");
        satMixP = param ("sat_mix");
    }

private:
    struct Channel
    {
        OnePole dc, hfLoss, bump, xfmrSplit, tilt;
        float mem = 0.0f;
        double inMS = 0.0, outMS = 0.0;
        void reset() { dc.reset(); hfLoss.reset(); bump.reset(); xfmrSplit.reset(); tilt.reset(); mem = 0; inMS = outMS = 0; }
    };

    void prepareModule (double fs, int) override
    {
        os = std::make_unique<juce::dsp::Oversampling<float>> (
            2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        os->initProcessing ((size_t) kMaxChunk);
        osRate = fs * 4.0;
        for (auto& c : ch)
        {
            c.dc.setCutoff (8.0f, osRate);
            c.bump.setCutoff (90.0f, osRate);
            c.xfmrSplit.setCutoff (160.0f, osRate);
            c.tilt.setCutoff (900.0f, osRate);
        }
        driveS.prepare (osRate, 20.0f); biasS.prepare (osRate, 20.0f); toneS.prepare (osRate, 20.0f);
        outS.prepare (osRate, 20.0f); mixInt.prepare (osRate, 25.0f); agS.prepare (osRate, 120.0f);
        msCoeff = std::exp (-1.0 / (osRate * 0.3));
    }

    void resetState() override
    {
        if (os) os->reset();
        for (auto& c : ch) c.reset();
        driveS.reset (pv (driveP)); biasS.reset (pv (biasP)); toneS.reset (pv (toneP));
        outS.reset (pv (outP)); mixInt.reset (pv (satMixP)); agS.reset (1.0f);
    }

    static float shape (int type, float x, Channel& c) noexcept
    {
        switch (type)
        {
            case Tape:
            {
                // soft symmetric compression with a little memory (hysteresis feel)
                const float y = fastTanh (0.85f * x + 0.15f * c.mem);
                c.mem = y;
                return y;
            }
            case Tube:
                return x >= 0.0f ? 1.0f - std::exp (-x) : -0.7f * (1.0f - std::exp (1.4286f * x));
            case Transistor:
                return x / std::pow (1.0f + std::pow (std::abs (x), 2.5f), 0.4f);
            case Diode:
                return x >= 0.0f ? 0.5f * (1.0f - std::exp (-2.0f * x)) : -0.8f * (1.0f - std::exp (1.25f * x));
            case Transformer:
            {
                const float lo = c.xfmrSplit.lp (x);
                const float hi = x - lo;
                return fastTanh (lo * 1.8f) / 1.8f + fastTanh (hi * 0.7f) / 0.7f;
            }
            case Console:
                return std::sin (std::clamp (x, -1.5707963f, 1.5707963f));
            case Fuzz:
            {
                const float hard = std::clamp (x * 3.0f, -0.6f, 0.6f);
                return 0.75f * hard + 0.25f * fastTanh (x * 2.0f);
            }
            case Fold:
                return std::sin (x * 1.5707963f);
            default: return x;
        }
    }

    void processWet (float* L, float* R, int n, const Transport&) override
    {
        const int type = pi (typeP);
        driveS.setTarget (pv (driveP)); biasS.setTarget (pv (biasP)); toneS.setTarget (pv (toneP));
        outS.setTarget (pv (outP)); mixInt.setTarget (pv (satMixP));
        const bool autoGain = pb (autoP);

        float* chans[2] = { L, R };
        juce::dsp::AudioBlock<float> block (chans, 2, (size_t) n);
        auto up = os->processSamplesUp (block);
        const int un = (int) up.getNumSamples();
        float* u[2] = { up.getChannelPointer (0), up.getChannelPointer (1) };

        for (int i = 0; i < un; ++i)
        {
            const float drive = dbToGain (driveS.next());
            const float bias = biasS.next() * 0.5f;
            const float tone = toneS.next();
            const float outG = dbToGain (outS.next());
            const float mix = mixInt.next();
            const float gLow = dbToGain (-6.0f * tone), gHigh = dbToGain (6.0f * tone);

            float wet[2], dry[2];
            for (int c = 0; c < 2; ++c)
            {
                auto& st = ch[(size_t) c];
                const float x = u[c][i];
                dry[c] = x;
                float y = shape (type, x * drive + bias, st);
                y = st.dc.hp (y);
                if (type == Tape)
                {
                    st.hfLoss.setCutoff (std::max (16000.0f - 300.0f * gainToDb (drive), 7000.0f), osRate);
                    y = st.hfLoss.lp (y);
                    y += 0.2f * st.bump.lp (y);
                }
                const float lo = st.tilt.lp (y);
                y = lo * gLow + (y - lo) * gHigh;
                st.inMS = x * x + (st.inMS - x * x) * msCoeff;
                st.outMS = y * y + (st.outMS - y * y) * msCoeff;
                wet[c] = y;
            }

            if (autoGain)
            {
                const double inMS = ch[0].inMS + ch[1].inMS, outMS = ch[0].outMS + ch[1].outMS;
                float target = 1.0f;
                if (inMS > 1.0e-8 && outMS > 1.0e-10)
                    target = (float) std::sqrt (inMS / outMS);
                agS.setTarget (std::clamp (target, 0.06f, 4.0f));
            }
            else
                agS.setTarget (1.0f);
            const float ag = agS.next();

            for (int c = 0; c < 2; ++c)
                u[c][i] = dry[c] + (wet[c] * ag * outG - dry[c]) * mix;
        }

        os->processSamplesDown (block);
    }

    ParamPtr typeP, driveP, biasP, toneP, outP, autoP, satMixP;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    double osRate = 192000.0, msCoeff = 0.999;
    std::array<Channel, 2> ch;
    Smoother driveS, biasS, toneS, outS, mixInt, agS;
};
} // namespace bridge
