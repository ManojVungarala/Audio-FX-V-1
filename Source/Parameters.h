#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace bridge
{
// Builds the full parameter layout. Every module owns one group; parameter IDs
// are prefixed by module (flt_, sat_, grn_, dly_, rev_, grt_, utl_, glb_).
juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

juce::StringArray divisionNames();

constexpr int kParamVersion = 1;
}
