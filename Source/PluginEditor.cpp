#include "PluginEditor.h"

namespace bridge
{
namespace colours
{
    const juce::Colour bg     { 0xff121418 };
    const juce::Colour panel  { 0xff1b1e24 };
    const juce::Colour raised { 0xff252932 };
    const juce::Colour line   { 0xff2e333d };
    const juce::Colour accent { 0xff58d6b0 };
    const juce::Colour text   { 0xffe6e8ee };
    const juce::Colour dim    { 0xff8a90a0 };
}

// ---------------------------------------------------------------- look and feel
BridgeLookAndFeel::BridgeLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, colours::bg);
    setColour (juce::Label::textColourId, colours::text);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, colours::accent.withAlpha (0.3f));
    setColour (juce::ComboBox::backgroundColourId, colours::raised);
    setColour (juce::ComboBox::outlineColourId, colours::line);
    setColour (juce::ComboBox::textColourId, colours::text);
    setColour (juce::ComboBox::arrowColourId, colours::dim);
    setColour (juce::PopupMenu::backgroundColourId, colours::raised);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::textColourId, colours::text);
    setColour (juce::PopupMenu::highlightedTextColourId, colours::text);
    setColour (juce::TextEditor::backgroundColourId, colours::raised);
    setColour (juce::TextEditor::textColourId, colours::text);
    setColour (juce::CaretComponent::caretColourId, colours::accent);
}

void BridgeLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                          float start, float end, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float thick = radius > 30.0f ? 4.0f : 3.0f;

    // bipolar parameters fill from the centre
    const auto range = s.getRange();
    const bool bipolar = range.getStart() < 0.0 && range.getEnd() > 0.0;
    const float from = bipolar ? start + (float) ((0.0 - range.getStart()) / range.getLength()) * (end - start) : start;

    juce::Path track, value;
    track.addCentredArc (c.x, c.y, radius, radius, 0.0f, start, end, true);
    value.addCentredArc (c.x, c.y, radius, radius, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
    const juce::PathStrokeType stroke (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (colours::line);
    g.strokePath (track, stroke);
    g.setColour (s.isEnabled() ? colours::accent : colours::dim);
    g.strokePath (value, stroke);

    const float knobR = radius - thick - 3.0f;
    g.setColour (colours::raised);
    g.fillEllipse (c.x - knobR, c.y - knobR, knobR * 2.0f, knobR * 2.0f);
    juce::Path tick;
    tick.addRoundedRectangle (-1.25f, -knobR + 3.0f, 2.5f, knobR * 0.45f, 1.25f);
    g.setColour (colours::text);
    g.fillPath (tick, juce::AffineTransform::rotation (angle).translated (c.x, c.y));
}

void BridgeLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool)
{
    // pill switch + optional text
    auto r = b.getLocalBounds().toFloat();
    const float pillW = 30.0f, pillH = 16.0f;
    auto pill = juce::Rectangle<float> (pillW, pillH).withCentre ({ b.getButtonText().isEmpty() ? r.getCentreX() : r.getX() + pillW * 0.5f + 2.0f, r.getCentreY() });
    const bool on = b.getToggleState();
    g.setColour (on ? colours::accent : colours::line.brighter (highlighted ? 0.2f : 0.0f));
    g.fillRoundedRectangle (pill, pillH * 0.5f);
    const float d = pillH - 4.0f;
    g.setColour (on ? colours::bg : colours::dim);
    g.fillEllipse (on ? pill.getRight() - d - 2.0f : pill.getX() + 2.0f, pill.getY() + 2.0f, d, d);
    if (b.getButtonText().isNotEmpty())
    {
        g.setColour (colours::text);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (b.getButtonText(), r.withTrimmedLeft (pillW + 10.0f), juce::Justification::centredLeft);
    }
}

void BridgeLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (colours::raised);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.hasKeyboardFocus (true) ? colours::accent : colours::line);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 16.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (colours::dim);
    g.fillPath (arrow);
}

// ---------------------------------------------------------------- ParamControl
ParamControl::ParamControl (juce::AudioProcessorValueTreeState& state, juce::RangedAudioParameter& p, bool isLarge)
    : large (isLarge)
{
    const auto id = p.getParameterID();
    label.setText (p.getName (32), juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setFont (juce::FontOptions (large ? 13.0f : 11.5f));
    label.setColour (juce::Label::textColourId, colours::dim);
    label.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (label);

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&p))
    {
        combo = std::make_unique<juce::ComboBox>();
        combo->addItemList (choice->choices, 1);
        ca = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, *combo);
        addAndMakeVisible (*combo);
    }
    else if (dynamic_cast<juce::AudioParameterBool*> (&p) != nullptr)
    {
        toggle = std::make_unique<juce::ToggleButton>();
        ba = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, *toggle);
        addAndMakeVisible (*toggle);
    }
    else
    {
        slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
        slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, large ? 96 : 76, 16);
        slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        if (p.getLabel().isNotEmpty() && p.getLabel() != "Hz") slider->setTextValueSuffix (" " + p.getLabel());
        else if (p.getLabel() == "Hz") slider->setTextValueSuffix (" Hz");
        sa = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *slider);
        slider->setDoubleClickReturnValue (true, p.convertFrom0to1 (p.getDefaultValue()));
        slider->setColour (juce::Slider::textBoxTextColourId, large ? colours::text : colours::text.withAlpha (0.8f));
        addAndMakeVisible (*slider);
    }
}

void ParamControl::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (large ? 18 : 16));
    if (slider) slider->setBounds (r);
    else if (combo) combo->setBounds (r.withSizeKeepingCentre (juce::jmin (r.getWidth() - 8, 150), 26).withY (r.getY() + 6));
    else if (toggle) toggle->setBounds (r.withSizeKeepingCentre (40, 24).withY (r.getY() + 6));
}

// ---------------------------------------------------------------- ModulePanel
ModulePanel::ModulePanel (juce::AudioProcessorValueTreeState& state, const juce::AudioProcessorParameterGroup& group,
                          const juce::StringArray& mainIds, const juce::String& text)
    : title (group.getName()), blurb (text)
{
    for (auto& id : mainIds)
        if (auto* p = state.getParameter (id))
        {
            mainControls.push_back (std::make_unique<ParamControl> (state, *p, true));
            addAndMakeVisible (*mainControls.back());
        }

    for (auto* prm : group.getParameters (false))
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
        {
            const auto id = p->getParameterID();
            if (id.endsWith ("_on") || mainIds.contains (id)) continue;
            moreControls.push_back (std::make_unique<ParamControl> (state, *p, false));
            addAndMakeVisible (*moreControls.back());
        }
}

void ModulePanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().reduced (20, 16);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText (title, r.removeFromTop (28), juce::Justification::centredLeft);
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (12.5f));
    g.drawText (blurb, r.removeFromTop (18), juce::Justification::centredLeft);

    if (! moreControls.empty())
    {
        const int y = moreControls.front()->getY() - 14;
        g.setColour (colours::line);
        g.drawHorizontalLine (y, 20.0f, (float) getWidth() - 20.0f);
    }
}

void ModulePanel::resized()
{
    auto r = getLocalBounds().reduced (20, 16);
    r.removeFromTop (58);

    // main row: big knobs, up to 6 across
    const int bigW = juce::jmin (120, r.getWidth() / juce::jmax (1, (int) mainControls.size()));
    auto mainRow = r.removeFromTop (128);
    for (auto& c : mainControls)
        c->setBounds (mainRow.removeFromLeft (bigW).reduced (4, 0));

    r.removeFromTop (28);

    // secondary grid: small knobs
    const int cellW = 86, cellH = 92;
    const int cols = juce::jmax (1, r.getWidth() / cellW);
    int i = 0;
    for (auto& c : moreControls)
    {
        c->setBounds (r.getX() + (i % cols) * cellW, r.getY() + (i / cols) * cellH, cellW, cellH - 6);
        ++i;
    }
}

// ---------------------------------------------------------------- ModuleButton
ModuleButton::ModuleButton (juce::AudioProcessorValueTreeState& state, const juce::String& n, const juce::String& on)
    : apvts (state), name (n), onId (on)
{
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, onId, power);
    addAndMakeVisible (power);
    apvts.addParameterListener (onId, this);
}

ModuleButton::~ModuleButton() { apvts.removeParameterListener (onId, this); }

void ModuleButton::parameterChanged (const juce::String&, float)
{
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ModuleButton> (this)] {
        if (safe != nullptr) safe->repaint(); });
}

void ModuleButton::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (8.0f, 3.0f);
    if (selected)
    {
        g.setColour (colours::raised);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (colours::accent);
        g.fillRoundedRectangle (r.getX(), r.getY() + 8.0f, 3.0f, r.getHeight() - 16.0f, 1.5f);
    }
    const bool on = power.getToggleState();
    g.setColour (on ? colours::text : colours::dim);
    g.setFont (juce::FontOptions (15.0f, selected ? juce::Font::bold : juce::Font::plain));
    g.drawText (name, r.withTrimmedLeft (16.0f).withTrimmedRight (48.0f), juce::Justification::centredLeft);
}

void ModuleButton::resized()
{
    power.setBounds (getWidth() - 56, (getHeight() - 24) / 2, 40, 24);
}

void ModuleButton::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked() && onSelect) onSelect();
}
} // namespace bridge

// ---------------------------------------------------------------- editor
namespace
{
struct ModuleInfo { const char* groupId; const char* onId; juce::StringArray main; const char* blurb; };

const std::vector<ModuleInfo>& moduleInfo()
{
    static const std::vector<ModuleInfo> info {
        { "flt", "flt_on", { "flt_type", "flt_cutoff", "flt_res", "flt_drive", "flt_mix" }, "Filter  |  SVF, SEM morph, MS Rev1/Rev2, comb" },
        { "sat", "sat_on", { "sat_type", "sat_drive", "sat_tone", "sat_output", "sat_mix" }, "Saturation  |  8 analog characters, 4x oversampled" },
        { "grn", "grn_on", { "grn_size", "grn_density", "grn_position", "grn_pitch", "grn_mix" }, "Granular  |  up to 256 grains, freeze, Low Keep for bass" },
        { "dly", "dly_on", { "dly_mode", "dly_div_l", "dly_div_r", "dly_feedback", "dly_mix" }, "Echo  |  digital, tape and multi-head" },
        { "rev", "rev_on", { "rev_algo", "rev_decay", "rev_size", "rev_predelay", "rev_mix" }, "Reverb  |  spring to cathedral, bloom and shimmer" },
        { "grt", "grt_on", { "grt_dust", "grt_warble", "grt_crush", "grt_age", "grt_ott", "grt_mix" }, "Lo-fi + dynamics  |  texture, compress, squash, clip, limit" },
        { "utl", "utl_on", { "utl_speed_mode", "utl_speed", "utl_cycle", "utl_width", "utl_gain" }, "Utility  |  tempo-synced speed, bass mono, width" },
    };
    return info;
}
}

BridgeAudioProcessorEditor::BridgeAudioProcessorEditor (BridgeAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);

    const auto groups = proc.getParameterTree().getSubgroups (false);
    auto findGroup = [&groups] (const juce::String& id) -> const juce::AudioProcessorParameterGroup* {
        for (auto* g : groups) if (g->getID() == id) return g;
        return nullptr;
    };

    int index = 0;
    for (auto& m : moduleInfo())
    {
        auto* group = findGroup (m.groupId);
        if (group == nullptr) continue;
        auto btn = std::make_unique<bridge::ModuleButton> (proc.apvts, group->getName(), m.onId);
        btn->onSelect = [this, index] { selectModule (index); };
        addAndMakeVisible (*btn);
        buttons.push_back (std::move (btn));
        auto panel = std::make_unique<bridge::ModulePanel> (proc.apvts, *group, m.main, m.blurb);
        addChildComponent (*panel);
        panels.push_back (std::move (panel));
        ++index;
    }

    for (auto* id : { "glb_in", "glb_mix", "glb_out", "glb_autogain" })
        if (auto* prm = proc.apvts.getParameter (id))
        {
            globals.push_back (std::make_unique<bridge::ParamControl> (proc.apvts, *prm, false));
            addAndMakeVisible (*globals.back());
        }

    setResizable (true, true);
    setResizeLimits (860, 560, 1600, 1100);
    setSize (980, 620);
    selectModule (0);
}

BridgeAudioProcessorEditor::~BridgeAudioProcessorEditor()
{
    setLookAndFeel (nullptr);
}

void BridgeAudioProcessorEditor::selectModule (int index)
{
    current = juce::jlimit (0, (int) panels.size() - 1, index);
    for (size_t i = 0; i < panels.size(); ++i)
    {
        panels[i]->setVisible ((int) i == current);
        buttons[i]->setSelected ((int) i == current);
    }
}

void BridgeAudioProcessorEditor::paint (juce::Graphics& g)
{
    using namespace bridge;
    g.fillAll (colours::bg);

    auto r = getLocalBounds();
    auto header = r.removeFromTop (52);
    g.setColour (colours::panel);
    g.fillRect (header);
    g.setColour (colours::line);
    g.drawHorizontalLine (header.getBottom() - 1, 0.0f, (float) getWidth());
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText ("BRIDGE", header.reduced (20, 0), juce::Justification::centredLeft);
    g.setColour (colours::accent);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("PROTOTYPE 0.1", header.reduced (20, 0).withTrimmedLeft (98), juce::Justification::centredLeft);

    // sidebar
    auto side = r.withWidth (190);
    g.setColour (colours::panel);
    g.fillRect (side);
    g.setColour (colours::line);
    g.drawVerticalLine (side.getRight(), (float) side.getY(), (float) side.getBottom());
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (10.5f));
    g.drawText ("SIGNAL CHAIN", side.reduced (20, 0).removeFromTop (34), juce::Justification::centredLeft);

    // global strip
    auto main = r.withTrimmedLeft (191);
    auto footer = main.removeFromBottom (96);
    g.setColour (colours::panel);
    g.fillRect (footer);
    g.setColour (colours::line);
    g.drawHorizontalLine (footer.getY(), (float) footer.getX(), (float) footer.getRight());
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (10.5f));
    g.drawText ("OUTPUT", footer.reduced (20, 0).removeFromLeft (70), juce::Justification::centredLeft);
}

void BridgeAudioProcessorEditor::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (52);

    auto side = r.removeFromLeft (190);
    side.removeFromTop (34);
    for (auto& b : buttons) b->setBounds (side.removeFromTop (44));

    // global strip along the bottom of the main area
    auto footer = r.removeFromBottom (96).reduced (20, 8);
    footer.removeFromLeft (70);
    for (auto& c : globals) c->setBounds (footer.removeFromLeft (92));

    for (auto& p : panels) p->setBounds (r);
}
