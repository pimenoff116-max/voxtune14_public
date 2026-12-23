#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

//==============================================================================
/** VoxTune editor: tuner arc, keyboard, pitch/tone/fx pages, presets and
    MIDI-file loading (button or drag & drop). */
class VoxTuneAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit VoxTuneAudioProcessorEditor (VoxTuneAudioProcessor&);
    ~VoxTuneAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    struct Impl;
    std::unique_ptr<Impl> impl;
    VoxTuneAudioProcessor& processor;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoxTuneAudioProcessorEditor)
};
