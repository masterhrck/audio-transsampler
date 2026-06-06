#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

class TranssamplerAudioProcessor;

class TranssamplerAudioProcessorEditor : public juce::AudioProcessorEditor,
                                         private juce::Timer
{
public:
    explicit TranssamplerAudioProcessorEditor(TranssamplerAudioProcessor&);
    ~TranssamplerAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    class WaveformDisplay;
    class SpectralEqDisplay;
    void timerCallback() override;
    void updateControlMode();

    TranssamplerAudioProcessor& processor;

    juce::Label rateLabel;
    juce::Slider rateSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> rateAttachment;
    juce::Label inputRateLabel;
    juce::TextButton resetRateButton { "Match Input" };

    juce::Label modeLabel;
    juce::TextButton sampleModeButton { "Sample Rate" };
    juce::TextButton pitchModeButton { "Pitch Ratio" };

    juce::Label inputPitchLabel;
    juce::Slider inputPitchSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inputPitchAttachment;
    juce::Label outputPitchLabel;
    juce::Slider outputPitchSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputPitchAttachment;
    juce::TextButton resetOutputPitchButton { "Reset Output" };
    juce::Label detectedPitchLabel;
    juce::TextButton applyDetectedButton { "Use Detected" };
    juce::Label detectedOutputPitchLabel;
    juce::Label bufferLabel;
    juce::Slider bufferSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> bufferAttachment;
    juce::Label outputGainLabel;
    juce::Slider outputGainSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputGainAttachment;
    juce::Label eqTitleLabel;
    juce::TextButton resetEqButton { "Reset EQ" };
    juce::ToggleButton mediaPauseToggle;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> mediaPauseAttachment;
    juce::ToggleButton bufferPauseToggle;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bufferPauseAttachment;
    juce::TextButton flushBufferButton { "Flush Buffer" };
    juce::TextButton settingsButton { "Settings" };
    bool showSettings = false;

    juce::Rectangle<int> samplePanelBounds;
    juce::Rectangle<int> pitchPanelBounds;
    juce::Rectangle<int> eqPanelBounds;
    juce::Rectangle<int> bufferProgressBounds;

    struct ButtonLookAndFeel final : juce::LookAndFeel_V4
    {
        juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override
        {
            return juce::Font(juce::jmax(12.0f, buttonHeight * 0.5f), juce::Font::bold);
        }
    };

    ButtonLookAndFeel buttonLookAndFeel;

    std::unique_ptr<WaveformDisplay> display;
    std::unique_ptr<SpectralEqDisplay> spectralEqDisplay;
    std::unique_ptr<class InputRateMarker> rateMarker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TranssamplerAudioProcessorEditor)
};
