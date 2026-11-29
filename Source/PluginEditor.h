#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

namespace bridge
{
class BridgeLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    BridgeLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::FontOptions (13.0f); }
    juce::Font getPopupMenuFont() override { return juce::FontOptions (13.0f); }
};

// One labelled control bound to a parameter (knob, dropdown or switch).
class ParamControl final : public juce::Component
{
public:
    ParamControl (juce::AudioProcessorValueTreeState& state, juce::RangedAudioParameter& p, bool large);
    void resized() override;
    bool isKnob() const noexcept { return slider != nullptr; }
    bool isLarge() const noexcept { return large; }

private:
    bool large;
    juce::Label label;
    std::unique_ptr<juce::Slider> slider;
    std::unique_ptr<juce::ComboBox> combo;
    std::unique_ptr<juce::ToggleButton> toggle;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sa;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> ca;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> ba;
};

// The controls of one module: main controls large on top, the rest small below.
class ModulePanel final : public juce::Component
{
public:
    ModulePanel (juce::AudioProcessorValueTreeState& state, const juce::AudioProcessorParameterGroup& group,
                 const juce::StringArray& mainIds, const juce::String& blurb);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::String title, blurb;
    std::vector<std::unique_ptr<ParamControl>> mainControls, moreControls;
};

// Left-hand list entry: module name + power switch; click selects the module.
class ModuleButton final : public juce::Component, private juce::AudioProcessorValueTreeState::Listener
{
public:
    ModuleButton (juce::AudioProcessorValueTreeState& state, const juce::String& name, const juce::String& onId);
    ~ModuleButton() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void setSelected (bool s) { selected = s; repaint(); }
    std::function<void()> onSelect;

private:
    void parameterChanged (const juce::String&, float) override;
    juce::AudioProcessorValueTreeState& apvts;
    juce::String name, onId;
    juce::ToggleButton power;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    bool selected = false;
};
} // namespace bridge

class BridgeAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit BridgeAudioProcessorEditor (BridgeAudioProcessor&);
    ~BridgeAudioProcessorEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    void selectModule (int index);

private:
    BridgeAudioProcessor& proc;
    bridge::BridgeLookAndFeel lnf;
    std::vector<std::unique_ptr<bridge::ModuleButton>> buttons;
    std::vector<std::unique_ptr<bridge::ModulePanel>> panels;
    std::vector<std::unique_ptr<bridge::ParamControl>> globals;
    int current = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BridgeAudioProcessorEditor)
};
