#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

class TranssamplerAudioProcessor;

class TranssamplerAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit TranssamplerAudioProcessorEditor(TranssamplerAudioProcessor&);
    ~TranssamplerAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    class WaveformDisplay;

    TranssamplerAudioProcessor& processor;

    juce::Label rateLabel;
    juce::Slider rateSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> rateAttachment;
    juce::Label inputRateLabel;
    juce::TextButton snapRateButton { "Snap to Input" };
    juce::Label bufferLabel;
    juce::Slider bufferSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> bufferAttachment;

    std::unique_ptr<WaveformDisplay> display;
    std::unique_ptr<class InputRateMarker> rateMarker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TranssamplerAudioProcessorEditor)
};
