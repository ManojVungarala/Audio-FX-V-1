#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Common.h"

namespace bridge
{
constexpr int kMaxChunk = 128; // processor never hands a module more than this per call

// Common on/off crossfade and dry/wet mix handling for every module.
class ModuleBase
{
public:
    ModuleBase (juce::AudioProcessorValueTreeState& s, const char* onId, const char* mixId)
        : apvts (s)
    {
        onP = param (onId);
        mixP = mixId != nullptr ? param (mixId) : nullptr;
    }
    virtual ~ModuleBase() = default;

    void prepare (double fs, int maxBlock)
    {
        sr = fs;
        fade.prepare (fs, 12.0f);
        mixS.prepare (fs, 25.0f);
        fade.reset (pb (onP) ? 1.0f : 0.0f);
        mixS.reset (mixP ? pv (mixP) : 1.0f);
        prepareModule (fs, maxBlock);
        resetState();
    }

    void process (float* L, float* R, int n, const Transport& t)
    {
        jassert (n <= kMaxChunk);
        const bool on = pb (onP);
        fade.setTarget (on ? 1.0f : 0.0f);
        mixS.setTarget (mixP ? pv (mixP) : 1.0f);

        if (! on && fade.current < 1.0e-4f)
        {
            fade.reset (0.0f);
            if (active) { resetState(); active = false; }
            return;
        }
        active = true;

        std::copy (L, L + n, dryL);
        std::copy (R, R + n, dryR);
        processWet (L, R, n, t);

        for (int i = 0; i < n; ++i)
        {
            const float m = mixS.next() * fade.next();
            L[i] = dryL[i] + (L[i] - dryL[i]) * m;
            R[i] = dryR[i] + (R[i] - dryR[i]) * m;
        }
    }

    bool isActive() const noexcept { return active; }

protected:
    virtual void prepareModule (double fs, int maxBlock) = 0;
    virtual void resetState() = 0;
    virtual void processWet (float* L, float* R, int n, const Transport& t) = 0;

    ParamPtr param (const char* id)
    {
        auto* p = apvts.getRawParameterValue (id);
        jassert (p != nullptr);
        return p;
    }

    juce::AudioProcessorValueTreeState& apvts;
    double sr = 48000.0;
    ParamPtr onP = nullptr, mixP = nullptr;
    Smoother fade, mixS;
    bool active = false;
    float dryL[kMaxChunk] {}, dryR[kMaxChunk] {};
};
} // namespace bridge
