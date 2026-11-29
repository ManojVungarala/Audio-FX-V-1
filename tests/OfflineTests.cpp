// Offline stress test for the Bridge DSP chain.
// For each module (solo) and for the full chain: renders noise bursts, a sine sweep and drum-like
// transients at 48 kHz with a running host transport, randomises that module's parameters every
// half second, and fails on NaN/Inf, runaway level (> +24 dBFS) or a stuck DC offset.
// Also reports the real-time factor of the full chain.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include "PluginProcessor.h"
#include <chrono>
#include <cstdio>

namespace
{
struct FakePlayHead final : juce::AudioPlayHead
{
    double ppq = 0.0, bpm = 128.0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (ppq);
        p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

struct Result { bool ok = true; float peak = 0.0f; juce::String why; };

void setParam (BridgeAudioProcessor& p, const juce::String& id, float normalised)
{
    if (auto* prm = p.apvts.getParameter (id)) prm->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
}

Result render (BridgeAudioProcessor& p, FakePlayHead& ph, const juce::StringArray& randomise, double seconds,
               juce::Random& rng, double& cpuSeconds, juce::StringArray fixedOn = {})
{
    const double fs = 48000.0;
    const int block = 480;
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    Result res;
    double phase = 0.0;
    const int blocks = (int) (seconds * fs / block);
    const int randEvery = (int) (0.5 * fs / block);
    double dcSum[2] {};
    long long dcCount = 0;

    for (int b = 0; b < blocks; ++b)
    {
        if (b % randEvery == 0)
        {
            for (auto& id : randomise) setParam (p, id, rng.nextFloat());
            for (auto& id : fixedOn) setParam (p, id, 1.0f);
        }
        for (int i = 0; i < block; ++i)
        {
            const double t = (double) (b * block + i) / fs;
            const double sec = std::fmod (t, 6.0);
            float x;
            if (sec < 2.0)       x = (rng.nextFloat() * 2.0f - 1.0f) * 0.3f * (std::fmod (t, 0.5) < 0.25 ? 1.0f : 0.0f);
            else if (sec < 4.0)  { const double f = 40.0 * std::pow (400.0, (sec - 2.0) / 2.0); phase += f / fs; x = 0.4f * (float) std::sin (juce::MathConstants<double>::twoPi * phase); }
            else                 { const double beat = std::fmod (t, 60.0 / 128.0); x = (float) (std::exp (-beat * 30.0) * std::sin (beat * 2.0 * 3.14159 * 55.0) * 0.8); }
            buf.setSample (0, i, x);
            buf.setSample (1, i, x * 0.9f);
        }
        const auto t0 = std::chrono::steady_clock::now();
        p.processBlock (buf, midi);
        cpuSeconds += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        ph.ppq += block / fs * ph.bpm / 60.0;

        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float v = buf.getSample (c, i);
                if (! std::isfinite (v))
                {
                    res.ok = false;
                    res.why = "non-finite sample at block " + juce::String (b) + " with:";
                    for (auto& id : randomise)
                        res.why << " " << id << "=" << p.apvts.getParameter (id)->getCurrentValueAsText();
                    return res;
                }
                res.peak = juce::jmax (res.peak, std::abs (v));
                dcSum[c] += v;
            }
        dcCount += block;
    }
    if (res.peak > 15.85f) { res.ok = false; res.why = "runaway level"; }
    for (int c = 0; c < 2; ++c)
        if (std::abs (dcSum[c] / (double) dcCount) > 0.05) { res.ok = false; res.why = "DC offset"; }
    return res;
}

juce::StringArray idsWithPrefix (BridgeAudioProcessor& p, const juce::String& prefix)
{
    juce::StringArray ids;
    for (auto* prm : p.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
            if (rp->getParameterID().startsWith (prefix) && ! rp->getParameterID().endsWith ("_on")
                && ! rp->getParameterID().endsWith ("_freeze"))
                ids.add (rp->getParameterID());
    return ids;
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::Random rng (1234);
    const char* modules[] = { "flt_", "sat_", "grn_", "dly_", "rev_", "grt_", "utl_" };
    int failures = 0;

    for (auto* prefix : modules)
    {
        BridgeAudioProcessor p;
        FakePlayHead ph;
        p.setPlayHead (&ph);
        for (auto* other : modules) setParam (p, juce::String (other) + "on", 0.0f);
        setParam (p, juce::String (prefix) + "on", 1.0f);
        p.prepareToPlay (48000.0, 480);
        double cpu = 0.0;
        auto r = render (p, ph, idsWithPrefix (p, prefix), 30.0, rng, cpu);
        std::printf ("%-6s %s  peak %+6.1f dBFS  cpu %5.2f%% of real time  %s\n", prefix, r.ok ? "PASS" : "FAIL",
                     juce::Decibels::gainToDecibels (r.peak), cpu / 30.0 * 100.0, r.why.toRawUTF8());
        failures += r.ok ? 0 : 1;
    }

    // Freeze modes (reverb / granular) with defaults.
    for (auto* prefix : { "rev_", "grn_" })
    {
        BridgeAudioProcessor p;
        FakePlayHead ph;
        p.setPlayHead (&ph);
        setParam (p, juce::String (prefix) + "on", 1.0f);
        p.prepareToPlay (48000.0, 480);
        double cpu = 0.0;
        render (p, ph, {}, 3.0, rng, cpu);
        setParam (p, juce::String (prefix) + "freeze", 1.0f);
        auto r = render (p, ph, {}, 20.0, rng, cpu);
        std::printf ("%sfreeze %s  peak %+6.1f dBFS  %s\n", prefix, r.ok ? "PASS" : "FAIL",
                     juce::Decibels::gainToDecibels (r.peak), r.why.toRawUTF8());
        failures += r.ok ? 0 : 1;
    }

    // Full chain, everything on, heavy settings: CPU budget.
    {
        BridgeAudioProcessor p;
        FakePlayHead ph;
        p.setPlayHead (&ph);
        for (auto* prefix : modules) setParam (p, juce::String (prefix) + "on", 1.0f);
        if (auto* v = p.apvts.getParameter ("grn_voices")) v->setValueNotifyingHost (1.0f);       // 256 grains
        if (auto* d = p.apvts.getParameter ("grn_density")) d->setValueNotifyingHost (1.0f);      // 400 Hz
        if (auto* s = p.apvts.getParameter ("grn_size")) s->setValueNotifyingHost (0.55f);
        p.prepareToPlay (48000.0, 480);
        double cpu = 0.0;
        auto r = render (p, ph, {}, 20.0, rng, cpu);
        std::printf ("chain  %s  peak %+6.1f dBFS  cpu %5.2f%% of real time (all modules, 256-grain cloud)  %s\n",
                     r.ok ? "PASS" : "FAIL", juce::Decibels::gainToDecibels (r.peak), cpu / 20.0 * 100.0, r.why.toRawUTF8());
        failures += r.ok ? 0 : 1;
    }

    std::printf ("%s (%d failure%s)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
