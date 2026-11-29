#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"
#include "dsp/FilterModule.h"
#include "dsp/SaturatorModule.h"
#include "dsp/GranularModule.h"
#include "dsp/EchoModule.h"
#include "dsp/ReverbModule.h"
#include "dsp/GritModule.h"
#include "dsp/UtilityModule.h"

class BridgeAudioProcessor final : public juce::AudioProcessor
{
public:
    BridgeAudioProcessor();
    ~BridgeAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Bridge"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 30.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // Processing order of the fixed prototype chain.
    static constexpr const char* kChainOrder = "Sculpt > Ember > Cloud > Drift > Halo > Grit > Anchor";

private:
    bridge::Transport readTransport (int numSamples);

    bridge::FilterModule filter { apvts };
    bridge::SaturatorModule saturator { apvts };
    bridge::GranularModule granular { apvts };
    bridge::EchoModule echo { apvts };
    bridge::ReverbModule reverb { apvts };
    bridge::GritModule grit { apvts };
    bridge::UtilityModule utility { apvts };
    std::array<bridge::ModuleBase*, 7> chain { &filter, &saturator, &granular, &echo, &reverb, &grit, &utility };

    bridge::ParamPtr inP, outP, mixP, agP;
    bridge::Smoother inS, outS, mixS, agS;
    bridge::SVF kwHPIn, kwHPOut, kwShelfIn, kwShelfOut;
    double msIn = 0.0, msOut = 0.0, msCoeff = 0.999;
    double freeRunPpq = 0.0;
    double currentSampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BridgeAudioProcessor)
};
