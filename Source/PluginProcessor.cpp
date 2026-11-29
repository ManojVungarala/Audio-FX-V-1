#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace bridge;

BridgeAudioProcessor::BridgeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "BridgeState", createParameterLayout())
{
    inP = apvts.getRawParameterValue ("glb_in");
    outP = apvts.getRawParameterValue ("glb_out");
    mixP = apvts.getRawParameterValue ("glb_mix");
    agP = apvts.getRawParameterValue ("glb_autogain");
}

bool BridgeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    const auto in = layouts.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::stereo()) return false;
    return in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono();
}

void BridgeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto* m : chain) m->prepare (sampleRate, juce::jmin (samplesPerBlock, kMaxChunk));
    inS.prepare (sampleRate, 20.0f);  inS.reset (dbToGain (pv (inP)));
    outS.prepare (sampleRate, 20.0f); outS.reset (dbToGain (pv (outP)));
    mixS.prepare (sampleRate, 25.0f); mixS.reset (pv (mixP));
    agS.prepare (sampleRate, 600.0f); agS.reset (1.0f);
    for (auto* f : { &kwHPIn, &kwHPOut }) { f->set (38.0f, 0.5f, sampleRate); f->reset(); }
    for (auto* f : { &kwShelfIn, &kwShelfOut }) { f->set (1500.0f, 0.707f, sampleRate); f->reset(); }
    msIn = msOut = 0.0;
    msCoeff = std::exp (-1.0 / (sampleRate * 0.4));
    setLatencySamples (0);
}

Transport BridgeAudioProcessor::readTransport (int numSamples)
{
    Transport t;
    t.sampleRate = currentSampleRate;
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm()) t.bpm = juce::jlimit (20.0, 999.0, *bpm);
            if (auto ppq = pos->getPpqPosition()) t.ppq = *ppq;
            t.playing = pos->getIsPlaying();
            if (auto sig = pos->getTimeSignature()) { t.timeSigNum = sig->numerator; t.timeSigDen = sig->denominator; }
        }
    }
    if (! t.playing)
    {
        t.ppq = freeRunPpq;
        freeRunPpq += (double) numSamples / t.samplesPerBeat();
    }
    else
        freeRunPpq = t.ppq;
    return t;
}

void BridgeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();
    if (getTotalNumInputChannels() == 1) buffer.copyFrom (1, 0, buffer, 0, 0, total);
    for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, total);

    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);
    Transport t = readTransport (total);
    const double spb = t.samplesPerBeat();

    inS.setTarget (dbToGain (pv (inP)));
    outS.setTarget (dbToGain (pv (outP)));
    mixS.setTarget (pv (mixP));
    const bool autoGain = pb (agP);

    float dryL[kMaxChunk], dryR[kMaxChunk];

    for (int start = 0; start < total; start += kMaxChunk)
    {
        const int n = juce::jmin (kMaxChunk, total - start);
        float* l = L + start;
        float* r = R + start;

        for (int i = 0; i < n; ++i)
        {
            const float g = inS.next();
            l[i] *= g; r[i] *= g;
            dryL[i] = l[i]; dryR[i] = r[i];
        }

        Transport tc = t;
        tc.ppq = t.ppq + (double) start / spb;
        for (auto* m : chain) m->process (l, r, n, tc);

        for (int i = 0; i < n; ++i)
        {
            // short-term loudness match (approximate K-weighting)
            if (autoGain)
            {
                const float mi = 0.5f * (dryL[i] + dryR[i]), mo = 0.5f * (l[i] + r[i]);
                const float ki = kwHPIn.hp (mi) + 0.58f * kwShelfIn.hp (mi);
                const float ko = kwHPOut.hp (mo) + 0.58f * kwShelfOut.hp (mo);
                msIn = ki * ki + (msIn - ki * ki) * msCoeff;
                msOut = ko * ko + (msOut - ko * ko) * msCoeff;
                if (msIn > 1.0e-6 && msOut > 1.0e-9)
                    agS.setTarget (juce::jlimit (0.25f, 4.0f, (float) std::sqrt (msIn / msOut)));
            }
            else agS.setTarget (1.0f);

            const float ag = agS.next();
            const float m = mixS.next();
            const float og = outS.next();
            l[i] = (dryL[i] + (l[i] * ag - dryL[i]) * m) * og;
            r[i] = (dryR[i] + (r[i] * ag - dryR[i]) * m) * og;
        }
    }
}

void BridgeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void BridgeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* BridgeAudioProcessor::createEditor()
{
    return new BridgeAudioProcessorEditor (*this);
}

#ifndef BRIDGE_TESTS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new BridgeAudioProcessor();
}
#endif
