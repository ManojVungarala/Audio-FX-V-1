#include "Parameters.h"
#include "dsp/Common.h"

namespace bridge
{
using Group = juce::AudioProcessorParameterGroup;
using juce::ParameterID;

juce::StringArray divisionNames()
{
    juce::StringArray s;
    for (auto& d : divisions()) s.add (d.name);
    return s;
}

namespace
{
    juce::NormalisableRange<float> range (float lo, float hi, float centre = 0.0f, float step = 0.0f)
    {
        juce::NormalisableRange<float> r (lo, hi, step);
        if (centre > lo && centre < hi) r.setSkewForCentre (centre);
        return r;
    }

    void addF (Group& g, const char* id, const char* name, juce::NormalisableRange<float> r, float def,
               const char* label = "", int decimals = 2)
    {
        auto attrs = juce::AudioParameterFloatAttributes().withLabel (label)
                         .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals); });
        g.addChild (std::make_unique<juce::AudioParameterFloat> (ParameterID { id, kParamVersion }, name, r, def, attrs));
    }

    void addHz (Group& g, const char* id, const char* name, float lo, float hi, float def, float centre)
    {
        auto attrs = juce::AudioParameterFloatAttributes().withLabel ("Hz")
                         .withStringFromValueFunction ([] (float v, int) {
                             return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + "k" : juce::String (v, 0); })
                         .withValueFromStringFunction ([] (const juce::String& t) {
                             const auto s = t.trim().toLowerCase();
                             return s.containsChar ('k') ? s.getFloatValue() * 1000.0f : s.getFloatValue(); });
        g.addChild (std::make_unique<juce::AudioParameterFloat> (ParameterID { id, kParamVersion }, name,
                                                                 range (lo, hi, centre), def, attrs));
    }

    void addPct (Group& g, const char* id, const char* name, float def)
    {
        auto attrs = juce::AudioParameterFloatAttributes().withLabel ("%")
                         .withStringFromValueFunction ([] (float v, int) { return juce::String (v * 100.0f, 1); })
                         .withValueFromStringFunction ([] (const juce::String& t) { return t.getFloatValue() / 100.0f; });
        g.addChild (std::make_unique<juce::AudioParameterFloat> (ParameterID { id, kParamVersion }, name,
                                                                 juce::NormalisableRange<float> (0.0f, 1.0f), def, attrs));
    }

    void addC (Group& g, const char* id, const char* name, juce::StringArray choices, int def)
    {
        g.addChild (std::make_unique<juce::AudioParameterChoice> (ParameterID { id, kParamVersion }, name, choices, def));
    }

    void addB (Group& g, const char* id, const char* name, bool def)
    {
        g.addChild (std::make_unique<juce::AudioParameterBool> (ParameterID { id, kParamVersion }, name, def));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto divs = divisionNames();

    // ---------------- Sculpt (filter) ----------------
    {
        auto g = std::make_unique<Group> ("flt", "Sculpt", "|");
        addB (*g, "flt_on", "Sculpt On", true);
        addC (*g, "flt_type", "Filter Type",
              { "LP 12", "LP 24", "HP 12", "HP 24", "Band Pass", "Notch",
                "SEM Morph", "MS Rev1 LP", "MS Rev1 HP", "MS Rev2 LP", "MS Rev2 HP",
                "Comb +", "Comb -" }, 1);
        addHz (*g, "flt_cutoff", "Cutoff", 20.0f, 20000.0f, 20000.0f, 1000.0f);
        addPct (*g, "flt_res", "Resonance", 0.2f);
        addF (*g, "flt_drive", "Drive", range (0.0f, 24.0f), 0.0f, "dB", 1);
        addPct (*g, "flt_morph", "SEM Morph", 0.0f);
        addC (*g, "flt_lfo_rate", "LFO Rate", divs, 15);
        addF (*g, "flt_lfo_depth", "LFO Depth", range (-1.0f, 1.0f), 0.0f);
        addF (*g, "flt_env_depth", "Env Depth", range (-1.0f, 1.0f), 0.0f);
        addPct (*g, "flt_mix", "Sculpt Mix", 1.0f);
        layout.add (std::move (g));
    }

    // ---------------- Ember (saturator) ----------------
    {
        auto g = std::make_unique<Group> ("sat", "Ember", "|");
        addB (*g, "sat_on", "Ember On", false);
        addC (*g, "sat_type", "Saturation Type",
              { "Tape", "Tube", "Transistor", "Diode", "Transformer", "Console", "Fuzz", "Fold" }, 0);
        addF (*g, "sat_drive", "Drive", range (0.0f, 36.0f), 6.0f, "dB", 1);
        addF (*g, "sat_bias", "Bias", range (-1.0f, 1.0f), 0.0f);
        addF (*g, "sat_tone", "Tone", range (-1.0f, 1.0f), 0.0f);
        addF (*g, "sat_output", "Output", range (-24.0f, 12.0f), 0.0f, "dB", 1);
        addB (*g, "sat_autogain", "Auto Gain", true);
        addPct (*g, "sat_mix", "Ember Mix", 1.0f);
        layout.add (std::move (g));
    }

    // ---------------- Cloud (granular) ----------------
    {
        auto g = std::make_unique<Group> ("grn", "Cloud", "|");
        addB (*g, "grn_on", "Cloud On", false);
        addF (*g, "grn_size", "Grain Size", range (5.0f, 2000.0f, 120.0f), 120.0f, "ms", 0);
        addF (*g, "grn_density", "Density", range (0.5f, 400.0f, 30.0f), 30.0f, "Hz", 1);
        addB (*g, "grn_sync", "Density Sync", false);
        addC (*g, "grn_div", "Sync Rate", divs, 4);
        addF (*g, "grn_voices", "Polyphony", range (4.0f, 256.0f, 64.0f, 1.0f), 96.0f, "", 0);
        addPct (*g, "grn_position", "Position", 0.1f);
        addPct (*g, "grn_spray", "Spray", 0.2f);
        addF (*g, "grn_pitch", "Pitch", range (-24.0f, 24.0f, 0.0f, 0.01f), 0.0f, "st", 2);
        addF (*g, "grn_pitch_spray", "Pitch Spray", range (0.0f, 12.0f), 0.0f, "st", 2);
        addC (*g, "grn_quant", "Pitch Quantise", { "Off", "Octaves", "Fifths", "Major", "Minor" }, 0);
        addPct (*g, "grn_reverse", "Reverse", 0.0f);
        addC (*g, "grn_shape", "Window", { "Smooth", "Tukey", "Triangle", "Pluck" }, 0);
        addPct (*g, "grn_spread", "Stereo Spread", 0.6f);
        addPct (*g, "grn_feedback", "Feedback", 0.0f);
        addB (*g, "grn_freeze", "Freeze", false);
        addHz (*g, "grn_lowkeep", "Low Keep", 20.0f, 500.0f, 20.0f, 120.0f);
        addHz (*g, "grn_tone", "Tone", 500.0f, 20000.0f, 20000.0f, 4000.0f);
        addPct (*g, "grn_mix", "Cloud Mix", 0.5f);
        layout.add (std::move (g));
    }

    // ---------------- Drift (echo) ----------------
    {
        auto g = std::make_unique<Group> ("dly", "Drift", "|");
        addB (*g, "dly_on", "Drift On", false);
        addC (*g, "dly_mode", "Echo Mode", { "Digital", "Tape", "Multi-Head" }, 1);
        addB (*g, "dly_sync", "Sync", true);
        addC (*g, "dly_div_l", "Time L (sync)", divs, 7);
        addC (*g, "dly_div_r", "Time R (sync)", divs, 8);
        addF (*g, "dly_ms_l", "Time L", range (1.0f, 2000.0f, 300.0f), 375.0f, "ms", 0);
        addF (*g, "dly_ms_r", "Time R", range (1.0f, 2000.0f, 300.0f), 500.0f, "ms", 0);
        addB (*g, "dly_link", "Link L/R", false);
        addC (*g, "dly_stereo", "Stereo Mode", { "Stereo", "Ping Pong", "Mid/Side" }, 0);
        addC (*g, "dly_heads", "Heads",
              { "1", "2", "3", "1+2", "2+3", "1+3", "1+2+3" }, 6);
        addF (*g, "dly_feedback", "Feedback", range (0.0f, 1.1f), 0.45f);
        addHz (*g, "dly_hp", "Low Cut", 20.0f, 2000.0f, 80.0f, 300.0f);
        addHz (*g, "dly_lp", "High Cut", 500.0f, 20000.0f, 6000.0f, 4000.0f);
        addF (*g, "dly_drive", "Drive", range (0.0f, 24.0f), 3.0f, "dB", 1);
        addPct (*g, "dly_wow", "Wow", 0.25f);
        addPct (*g, "dly_flutter", "Flutter", 0.2f);
        addPct (*g, "dly_noise", "Tape Noise", 0.1f);
        addF (*g, "dly_mod_rate", "Mod Rate", range (0.05f, 8.0f, 1.0f), 0.6f, "Hz", 2);
        addPct (*g, "dly_mod_depth", "Mod Depth", 0.0f);
        addPct (*g, "dly_duck", "Ducking", 0.0f);
        addPct (*g, "dly_mix", "Drift Mix", 0.35f);
        layout.add (std::move (g));
    }

    // ---------------- Halo (reverb) ----------------
    {
        auto g = std::make_unique<Group> ("rev", "Halo", "|");
        addB (*g, "rev_on", "Halo On", false);
        addC (*g, "rev_algo", "Space",
              { "Spring", "Room", "Chamber", "Hall", "Plate", "Cathedral", "Bloom", "Shimmer" }, 3);
        addPct (*g, "rev_size", "Size", 0.5f);
        addF (*g, "rev_decay", "Decay", range (0.2f, 30.0f, 3.0f), 2.8f, "s", 2);
        addF (*g, "rev_predelay", "Pre-delay", range (0.0f, 500.0f, 60.0f), 20.0f, "ms", 0);
        addHz (*g, "rev_damp", "Damping", 1000.0f, 20000.0f, 9000.0f, 6000.0f);
        addF (*g, "rev_bass", "Bass Decay", range (0.5f, 2.0f, 1.0f), 1.1f, "x", 2);
        addHz (*g, "rev_lowcut", "Low Cut", 20.0f, 500.0f, 60.0f, 120.0f);
        addPct (*g, "rev_diffusion", "Diffusion", 0.75f);
        addPct (*g, "rev_mod_depth", "Mod Depth", 0.35f);
        addF (*g, "rev_mod_rate", "Mod Rate", range (0.05f, 5.0f, 0.8f), 0.7f, "Hz", 2);
        addF (*g, "rev_width", "Width", range (0.0f, 1.5f), 1.0f);
        addPct (*g, "rev_shimmer", "Shimmer", 0.3f);
        addC (*g, "rev_interval", "Shimmer Interval", { "+12", "+7", "+19", "-12", "+24" }, 0);
        addB (*g, "rev_freeze", "Freeze", false);
        addPct (*g, "rev_mix", "Halo Mix", 0.3f);
        layout.add (std::move (g));
    }

    // ---------------- Grit (dynamics + lo-fi texture) ----------------
    {
        auto g = std::make_unique<Group> ("grt", "Grit", "|");
        addB (*g, "grt_on", "Grit On", false);
        addPct (*g, "grt_dust", "Dust", 0.0f);
        addPct (*g, "grt_warble", "Warble", 0.0f);
        addPct (*g, "grt_crush", "Crush", 0.0f);
        addPct (*g, "grt_age", "Age", 0.0f);
        addPct (*g, "grt_fade", "Fade", 0.0f);
        addF (*g, "grt_comp_thresh", "Comp Threshold", range (-48.0f, 0.0f), 0.0f, "dB", 1);
        addF (*g, "grt_comp_ratio", "Comp Ratio", range (1.0f, 20.0f, 4.0f), 4.0f, ":1", 1);
        addF (*g, "grt_comp_attack", "Comp Attack", range (0.1f, 100.0f, 10.0f), 10.0f, "ms", 1);
        addF (*g, "grt_comp_release", "Comp Release", range (10.0f, 1000.0f, 120.0f), 120.0f, "ms", 0);
        addF (*g, "grt_comp_makeup", "Comp Makeup", range (0.0f, 24.0f), 0.0f, "dB", 1);
        addPct (*g, "grt_ott", "Multiband Depth", 0.0f);
        addF (*g, "grt_ott_time", "Multiband Time", range (0.1f, 10.0f, 1.0f), 1.0f, "x", 2);
        addPct (*g, "grt_ott_up", "Upward", 1.0f);
        addPct (*g, "grt_ott_down", "Downward", 1.0f);
        addF (*g, "grt_clip", "Clip Drive", range (0.0f, 24.0f), 0.0f, "dB", 1);
        addC (*g, "grt_clip_mode", "Clip Mode", { "Soft", "Hard", "Warm" }, 0);
        addB (*g, "grt_limit", "Limiter", true);
        addF (*g, "grt_ceiling", "Ceiling", range (-12.0f, 0.0f), -0.3f, "dB", 1);
        addPct (*g, "grt_mix", "Grit Mix", 1.0f);
        layout.add (std::move (g));
    }

    // ---------------- Anchor (utility) ----------------
    {
        auto g = std::make_unique<Group> ("utl", "Anchor", "|");
        addB (*g, "utl_on", "Anchor On", true);
        addB (*g, "utl_bassmono", "Bass Mono", false);
        addHz (*g, "utl_mono_freq", "Mono Below", 20.0f, 500.0f, 120.0f, 120.0f);
        addF (*g, "utl_width", "Width", range (0.0f, 2.0f), 1.0f);
        addF (*g, "utl_gain", "Gain", range (-24.0f, 24.0f), 0.0f, "dB", 1);
        addC (*g, "utl_speed_mode", "Speed Mode", { "Off", "Hold", "Brake", "Spin Up" }, 0);
        addF (*g, "utl_speed", "Speed", range (0.25f, 2.0f, 1.0f), 0.5f, "x", 2);
        addC (*g, "utl_cycle", "Speed Cycle", { "1 Beat", "2 Beats", "1 Bar", "2 Bars", "4 Bars" }, 2);
        layout.add (std::move (g));
    }

    // ---------------- Global ----------------
    {
        auto g = std::make_unique<Group> ("glb", "Global", "|");
        addF (*g, "glb_in", "Input", range (-24.0f, 24.0f), 0.0f, "dB", 1);
        addF (*g, "glb_out", "Output", range (-24.0f, 24.0f), 0.0f, "dB", 1);
        addPct (*g, "glb_mix", "Global Mix", 1.0f);
        addB (*g, "glb_autogain", "Auto Gain", false);
        layout.add (std::move (g));
    }

    return layout;
}
} // namespace bridge
