#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    constexpr int kDisplayPoints = 512;
    constexpr int kBufferPoints = 256;
    constexpr int kTimerHz = 30;
    constexpr float kWindowSeconds = 2.0f;
}

class TranssamplerAudioProcessorEditor::WaveformDisplay final : public juce::Component,
                                                               private juce::Timer
{
public:
    explicit WaveformDisplay(TranssamplerAudioProcessor& proc)
        : processor(proc)
    {
        startTimerHz(kTimerHz);
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        auto plot = bounds.reduced(12.0f, 12.0f);

        juce::ColourGradient background(
            juce::Colour(0xff0d141a), bounds.getTopLeft(),
            juce::Colour(0xff15212b), bounds.getBottomRight(), false);
        g.setGradientFill(background);
        g.fillAll();

        const float totalWidth = plot.getWidth();
        const float sideWidth = totalWidth * 0.22f;
        const float maxBufferWidth = juce::jmax(0.0f, totalWidth - sideWidth * 2.0f);
        const float bufferSeconds = points.empty() ? 0.0f : points.back().bufferSeconds;
        const float maxSeconds = static_cast<float>(processor.getMaxBufferSeconds());
        const float ratio = juce::jlimit(0.0f, 1.0f, bufferSeconds / juce::jmax(0.1f, maxSeconds));
        const float bufferWidth = maxBufferWidth * ratio;
        const float trioWidth = sideWidth * 2.0f + bufferWidth;
        const float startX = plot.getX() + (totalWidth - trioWidth) * 0.5f;

        auto leftPanel = juce::Rectangle<float>(startX, plot.getY(), sideWidth, plot.getHeight());
        auto midPanel = juce::Rectangle<float>(leftPanel.getRight(), plot.getY(), bufferWidth, plot.getHeight());
        auto rightPanel = juce::Rectangle<float>(midPanel.getRight(), plot.getY(), sideWidth, plot.getHeight());

        drawPanelBase(g, leftPanel, juce::Colour(0x22000000));
        drawPanelBase(g, rightPanel, juce::Colour(0x22000000));

        if (points.empty())
        {
            g.setColour(juce::Colour(0x88ffffff));
            g.setFont(juce::Font(14.0f, juce::Font::bold));
            g.drawText("Waiting for audio...", bounds.toNearestInt(), juce::Justification::centred);
            return;
        }

        const float midY = leftPanel.getCentreY();
        const float halfHeight = leftPanel.getHeight() * 0.45f;

        g.setColour(juce::Colour(0x22ffffff));
        g.drawLine(leftPanel.getX(), midY, rightPanel.getRight(), midY, 1.0f);

        drawGlowDivider(g, leftPanel.getRight(), plot);
        if (midPanel.getWidth() > 2.0f)
            drawGlowDivider(g, midPanel.getRight(), plot);

        drawWaveformWindow(g, leftPanel, false, true);
        drawBufferPanel(g, midPanel);
        drawWaveformWindow(g, rightPanel, true, false);

        g.setColour(juce::Colour(0x88ffffff));
        g.setFont(juce::Font(12.0f));
        g.drawText("Buffer: " + juce::String(bufferSeconds, 2) + " s", midPanel.toNearestInt(),
            juce::Justification::topLeft);

        g.setFont(juce::Font(12.0f, juce::Font::bold));
        g.setColour(juce::Colour(0x88ffffff));
        g.drawText("Output", leftPanel.toNearestInt().reduced(6), juce::Justification::topLeft);
        g.drawText("Input", rightPanel.toNearestInt().reduced(6), juce::Justification::topRight);
    }

    void resized() override
    {
    }

private:
    struct WindowSlice
    {
        TranssamplerAudioProcessor::VisPoint point;
        float seconds = 0.0f;
    };

    void drawPanelBase(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour tint)
    {
        g.setColour(tint);
        g.fillRoundedRectangle(area, 10.0f);
    }

    void drawWaveformWindow(juce::Graphics& g, juce::Rectangle<float> area, bool drawInput, bool drawOutput)
    {
        std::vector<WindowSlice> slices;
        float accumulated = 0.0f;

        for (int i = static_cast<int>(points.size()) - 1; i >= 0; --i)
        {
            const auto& point = points[static_cast<size_t>(i)];
            const float seconds = point.blockSeconds > 0.0f ? point.blockSeconds : (1.0f / 60.0f);
            slices.push_back({ point, seconds });
            accumulated += seconds;
            if (accumulated >= kWindowSeconds)
                break;
        }

        if (slices.empty())
            return;

        const float midY = area.getCentreY();
        const float halfHeight = area.getHeight() * 0.45f;

        juce::Colour inputColour(0xff2dd8ff);
        juce::Colour outputColour(0xff9cff4f);
        juce::Colour silenceColour(0xffe03a3a);

        float x = area.getRight();

        for (size_t i = 0; i < slices.size(); ++i)
        {
            const auto& slice = slices[i];
            const float width = area.getWidth() * (slice.seconds / kWindowSeconds);
            const float left = x - width;

            if (drawInput && slice.point.silent)
            {
                const float glow = static_cast<float>(i) / static_cast<float>(slices.size());
                juce::Colour overlay = silenceColour.withAlpha(0.10f + 0.25f * (1.0f - glow));
                g.setColour(overlay);
                g.fillRect(juce::Rectangle<float>(left, area.getY(), width, area.getHeight()));
                g.setColour(silenceColour.withAlpha(0.6f));
                g.drawLine(x, area.getY(), left, area.getBottom(), 1.2f);
            }

            const float xLine = left + width * 0.5f;
            const float stroke = juce::jlimit(1.0f, 3.0f, width);

            if (drawInput)
            {
                const float inTop = midY - slice.point.inMax * halfHeight;
                const float inBottom = midY - slice.point.inMin * halfHeight;
                g.setColour(inputColour.withAlpha(0.6f));
                g.drawLine(xLine, inTop, xLine, inBottom, stroke);
            }

            if (drawOutput)
            {
                const float outTop = midY - slice.point.outMax * halfHeight;
                const float outBottom = midY - slice.point.outMin * halfHeight;
                g.setColour(outputColour.withAlpha(0.85f));
                g.drawLine(xLine, outTop, xLine, outBottom, stroke + 0.5f);
            }

            x = left;
            if (x <= area.getX())
                break;
        }
    }

    void drawBufferPanel(juce::Graphics& g, juce::Rectangle<float> area)
    {
        if (bufferPoints.empty() || area.getWidth() < 2.0f)
            return;
        g.setColour(juce::Colour(0x2a000000));
        g.fillRoundedRectangle(area, 8.0f);

        const float midY = area.getCentreY();
        const float halfHeight = area.getHeight() * 0.45f;

        const auto& pointsToDraw = smoothedBufferPoints.empty() ? bufferPoints : smoothedBufferPoints;
        juce::Path waveform;
        const float dx = area.getWidth() / static_cast<float>(pointsToDraw.size());
        const float startX = area.getX();

        for (size_t i = 0; i < pointsToDraw.size(); ++i)
        {
            const float x = startX + static_cast<float>(i) * dx;
            const float top = midY - pointsToDraw[i].max * halfHeight;
            const float bottom = midY - pointsToDraw[i].min * halfHeight;
            waveform.addRectangle(x, top, juce::jmax(1.0f, dx * 0.85f), bottom - top);
        }

        g.setColour(juce::Colour(0xfff4b350).withAlpha(0.85f));
        g.fillPath(waveform);
    }

    void drawGlowDivider(juce::Graphics& g, float x, juce::Rectangle<float> area)
    {
        juce::Colour core(0xff2dd8ff);
        const float centreY = area.getCentreY();
        const float notchHeight = juce::jmin(28.0f, area.getHeight() * 0.22f);
        auto glowArea = juce::Rectangle<float>(x - 4.0f, centreY - notchHeight * 0.75f,
            8.0f, notchHeight * 1.5f);
        auto notchArea = juce::Rectangle<float>(x - 0.75f, centreY - notchHeight * 0.5f,
            1.5f, notchHeight);

        juce::ColourGradient glow(core.withAlpha(0.0f), glowArea.getCentreX(), glowArea.getY(),
            core.withAlpha(0.22f), glowArea.getCentreX(), glowArea.getCentreY(), false);
        glow.addColour(1.0, core.withAlpha(0.0f));
        g.setGradientFill(glow);
        g.fillRoundedRectangle(glowArea, 4.0f);

        juce::ColourGradient notch(core.withAlpha(0.0f), x, notchArea.getY(),
            core.withAlpha(0.58f), x, notchArea.getCentreY(), false);
        notch.addColour(1.0, core.withAlpha(0.0f));
        g.setGradientFill(notch);
        g.fillRoundedRectangle(notchArea, 1.0f);
    }

    void timerCallback() override
    {
        processor.getVisualizationSnapshot(points, kDisplayPoints);
        processor.getBufferSnapshot(bufferPoints, kBufferPoints);
        smoothBufferPoints();
        repaint();
    }

    void smoothBufferPoints()
    {
        if (bufferPoints.empty())
        {
            smoothedBufferPoints.clear();
            return;
        }

        if (smoothedBufferPoints.size() != bufferPoints.size())
        {
            smoothedBufferPoints = bufferPoints;
            return;
        }

        const float blend = 0.25f;
        for (size_t i = 0; i < bufferPoints.size(); ++i)
        {
            smoothedBufferPoints[i].min = smoothedBufferPoints[i].min * (1.0f - blend)
                + bufferPoints[i].min * blend;
            smoothedBufferPoints[i].max = smoothedBufferPoints[i].max * (1.0f - blend)
                + bufferPoints[i].max * blend;
        }
    }

    TranssamplerAudioProcessor& processor;
    std::vector<TranssamplerAudioProcessor::VisPoint> points;
    std::vector<TranssamplerAudioProcessor::BufferPoint> bufferPoints;
    std::vector<TranssamplerAudioProcessor::BufferPoint> smoothedBufferPoints;

    friend class TranssamplerAudioProcessorEditor;
};

class InputRateMarker final : public juce::Component,
                              private juce::Timer
{
public:
    InputRateMarker(TranssamplerAudioProcessor& proc, juce::Slider& sliderToTrack)
        : processor(proc)
        , slider(sliderToTrack)
    {
        setInterceptsMouseClicks(false, false);
        startTimerHz(20);
    }

    void paint(juce::Graphics& g) override
    {
        const auto range = slider.getRange();
        const double min = range.getStart();
        const double max = range.getEnd();

        if (max <= min)
            return;

        const double inputRate = processor.getCurrentSampleRate();
        const double clamped = juce::jlimit(min, max, inputRate);
        const float xRaw = static_cast<float>(slider.getPositionOfValue(clamped));

        auto track = slider.getLocalBounds().toFloat().reduced(2.0f, 2.0f);
        const float textBoxWidth = static_cast<float>(slider.getTextBoxWidth());
        const float textBoxHeight = static_cast<float>(slider.getTextBoxHeight());
        const auto textPos = slider.getTextBoxPosition();

        if (textPos == juce::Slider::TextBoxRight)
            track = track.withTrimmedRight(textBoxWidth + 4.0f);
        else if (textPos == juce::Slider::TextBoxLeft)
            track = track.withTrimmedLeft(textBoxWidth + 4.0f);
        else if (textPos == juce::Slider::TextBoxAbove)
            track = track.withTrimmedTop(textBoxHeight + 4.0f);
        else if (textPos == juce::Slider::TextBoxBelow)
            track = track.withTrimmedBottom(textBoxHeight + 4.0f);

        const float x = juce::jlimit(track.getX(), track.getRight(), xRaw);

        g.setColour(juce::Colour(0xffe03a3a));
        g.drawLine(x, track.getY(), x, track.getBottom(), 2.0f);
    }

private:
    void timerCallback() override
    {
        repaint();
    }

    TranssamplerAudioProcessor& processor;
    juce::Slider& slider;
};

TranssamplerAudioProcessorEditor::TranssamplerAudioProcessorEditor(TranssamplerAudioProcessor& proc)
    : AudioProcessorEditor(proc)
    , processor(proc)
{
    modeLabel.setText("Control Mode", juce::dontSendNotification);
    modeLabel.setJustificationType(juce::Justification::centredLeft);
    modeLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    sampleModeButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1a232d));
    sampleModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    sampleModeButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xff0b0f14));
    sampleModeButton.setClickingTogglesState(true);
    sampleModeButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("controlMode"))
            param->setValueNotifyingHost(param->convertTo0to1(0.0f));
        updateControlMode();
    };

    pitchModeButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1a232d));
    pitchModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    pitchModeButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xff0b0f14));
    pitchModeButton.setClickingTogglesState(true);
    pitchModeButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("controlMode"))
            param->setValueNotifyingHost(param->convertTo0to1(1.0f));
        updateControlMode();
    };

    rateLabel.setText("Output Sample Rate", juce::dontSendNotification);
    rateLabel.setJustificationType(juce::Justification::centredLeft);
    rateLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    rateSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    rateSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, 24);
    rateSlider.setColour(juce::Slider::thumbColourId, juce::Colour(0xff9cff4f));
    rateSlider.setColour(juce::Slider::trackColourId, juce::Colour(0xff2dd8ff));

    bufferLabel.setText("Max Buffer (s)", juce::dontSendNotification);
    bufferLabel.setJustificationType(juce::Justification::centredLeft);
    bufferLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    bufferSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    bufferSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, 24);
    bufferSlider.setColour(juce::Slider::thumbColourId, juce::Colour(0xfff4b350));
    bufferSlider.setColour(juce::Slider::trackColourId, juce::Colour(0xfff0c274));

    outputGainLabel.setText("Volume (dB)", juce::dontSendNotification);
    outputGainLabel.setJustificationType(juce::Justification::centred);
    outputGainLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    outputGainSlider.setSliderStyle(juce::Slider::LinearVertical);
    outputGainSlider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 72, 20);
    outputGainSlider.setColour(juce::Slider::thumbColourId, juce::Colour(0xff9cff4f));
    outputGainSlider.setColour(juce::Slider::trackColourId, juce::Colour(0xff9cff4f));

    eqTitleLabel.setText("Graphic EQ (+/-12 dB)", juce::dontSendNotification);
    eqTitleLabel.setJustificationType(juce::Justification::centredLeft);
    eqTitleLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    resetEqButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    resetEqButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    resetEqButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    resetEqButton.setLookAndFeel(&buttonLookAndFeel);
    resetEqButton.onClick = [this]
    {
        for (int band = 0; band < kEqBandCount; ++band)
        {
            if (auto* param = processor.getAPVTS().getParameter(
                    TranssamplerAudioProcessor::getEqBandParameterID(band)))
            {
                param->setValueNotifyingHost(param->convertTo0to1(0.0f));
            }
        }
    };

    for (int band = 0; band < kEqBandCount; ++band)
    {
        auto& label = eqBandLabels[static_cast<size_t>(band)];
        label.setText(TranssamplerAudioProcessor::getEqBandLabel(band), juce::dontSendNotification);
        label.setJustificationType(juce::Justification::centred);
        label.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

        auto& slider = eqBandSliders[static_cast<size_t>(band)];
        slider.setSliderStyle(juce::Slider::LinearVertical);
        slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 46, 18);
        slider.setDoubleClickReturnValue(true, 0.0);
        slider.setColour(juce::Slider::thumbColourId, juce::Colour(0xff2dd8ff));
        slider.setColour(juce::Slider::trackColourId, juce::Colour(0xff2dd8ff));
        slider.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffcfe7f0));
        slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0x33000000));
    }

    mediaPauseToggle.setButtonText("Pause on new track");
    mediaPauseToggle.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffcfe7f0));
    mediaPauseToggle.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff2dd8ff));
    mediaPauseToggle.setColour(juce::ToggleButton::tickDisabledColourId, juce::Colour(0x882dd8ff));

    bufferPauseToggle.setButtonText("Pause when buffer full");
    bufferPauseToggle.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffcfe7f0));
    bufferPauseToggle.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff2dd8ff));
    bufferPauseToggle.setColour(juce::ToggleButton::tickDisabledColourId, juce::Colour(0x882dd8ff));

    if (!processor.supportsMediaSessionControl())
    {
        mediaPauseToggle.setButtonText("Pause on new track (unavailable)");
        bufferPauseToggle.setButtonText("Pause when buffer full (unavailable)");
        mediaPauseToggle.setEnabled(false);
        bufferPauseToggle.setEnabled(false);
    }

    flushBufferButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    flushBufferButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    flushBufferButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    flushBufferButton.setLookAndFeel(&buttonLookAndFeel);
    flushBufferButton.onClick = [this]
    {
        processor.flushBuffer();
    };

    settingsButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1a232d));
    settingsButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    settingsButton.onClick = [this]
    {
        showSettings = !showSettings;
        resized();
    };

    inputPitchLabel.setText("Input Pitch (Hz)", juce::dontSendNotification);
    inputPitchLabel.setJustificationType(juce::Justification::centredLeft);
    inputPitchLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    inputPitchSlider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    inputPitchSlider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 80, 18);
    inputPitchSlider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0x33000000));
    inputPitchSlider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xff2dd8ff));

    outputPitchLabel.setText("Output Pitch (Hz)", juce::dontSendNotification);
    outputPitchLabel.setJustificationType(juce::Justification::centredLeft);
    outputPitchLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    outputPitchSlider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    outputPitchSlider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 80, 18);
    outputPitchSlider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0x33000000));
    outputPitchSlider.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xff9cff4f));

    detectedPitchLabel.setJustificationType(juce::Justification::centredLeft);
    detectedPitchLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    detectedOutputPitchLabel.setJustificationType(juce::Justification::centredLeft);
    detectedOutputPitchLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    applyDetectedButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    applyDetectedButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    applyDetectedButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    applyDetectedButton.setLookAndFeel(&buttonLookAndFeel);
    applyDetectedButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("inputPitch"))
        {
            const float value = processor.getDetectedInputPitch();
            param->setValueNotifyingHost(param->convertTo0to1(value));
        }
    };

    inputRateLabel.setJustificationType(juce::Justification::centredLeft);
    inputRateLabel.setColour(juce::Label::textColourId, juce::Colour(0xfff2b6b6));

    resetRateButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    resetRateButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    resetRateButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    resetRateButton.setLookAndFeel(&buttonLookAndFeel);
    resetRateButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("targetRate"))
        {
            const float value = static_cast<float>(processor.getCurrentSampleRate());
            param->setValueNotifyingHost(param->convertTo0to1(value));
        }
    };

    resetOutputPitchButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    resetOutputPitchButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    resetOutputPitchButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    resetOutputPitchButton.setLookAndFeel(&buttonLookAndFeel);
    resetOutputPitchButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("outputPitch"))
        {
            param->setValueNotifyingHost(param->convertTo0to1(440.0f));
        }
    };

    rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "targetRate", rateSlider);
    bufferAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "maxBufferSeconds", bufferSlider);
    outputGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "outputGainDb", outputGainSlider);
    for (int band = 0; band < kEqBandCount; ++band)
    {
        eqBandAttachments[static_cast<size_t>(band)] =
            std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                processor.getAPVTS(),
                TranssamplerAudioProcessor::getEqBandParameterID(band),
                eqBandSliders[static_cast<size_t>(band)]);
    }
    inputPitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "inputPitch", inputPitchSlider);
    outputPitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "outputPitch", outputPitchSlider);
    mediaPauseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.getAPVTS(), "mediaPauseEnabled", mediaPauseToggle);
    bufferPauseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.getAPVTS(), "bufferPauseEnabled", bufferPauseToggle);

    display = std::make_unique<WaveformDisplay>(processor);
    rateMarker = std::make_unique<InputRateMarker>(processor, rateSlider);

    addAndMakeVisible(modeLabel);
    addAndMakeVisible(sampleModeButton);
    addAndMakeVisible(pitchModeButton);
    addAndMakeVisible(rateLabel);
    addAndMakeVisible(rateSlider);
    addAndMakeVisible(inputRateLabel);
    addAndMakeVisible(resetRateButton);
    addAndMakeVisible(inputPitchLabel);
    addAndMakeVisible(inputPitchSlider);
    addAndMakeVisible(outputPitchLabel);
    addAndMakeVisible(outputPitchSlider);
    addAndMakeVisible(resetOutputPitchButton);
    addAndMakeVisible(detectedPitchLabel);
    addAndMakeVisible(applyDetectedButton);
    addAndMakeVisible(detectedOutputPitchLabel);
    addAndMakeVisible(bufferLabel);
    addAndMakeVisible(bufferSlider);
    addAndMakeVisible(outputGainLabel);
    addAndMakeVisible(outputGainSlider);
    addAndMakeVisible(eqTitleLabel);
    addAndMakeVisible(resetEqButton);
    for (int band = 0; band < kEqBandCount; ++band)
    {
        addAndMakeVisible(eqBandLabels[static_cast<size_t>(band)]);
        addAndMakeVisible(eqBandSliders[static_cast<size_t>(band)]);
    }
    addAndMakeVisible(mediaPauseToggle);
    addAndMakeVisible(bufferPauseToggle);
    addAndMakeVisible(flushBufferButton);
    addAndMakeVisible(settingsButton);
    addAndMakeVisible(*display);
    addAndMakeVisible(*rateMarker);

    startTimerHz(10);
    updateControlMode();

    setSize(1100, 540);
}

TranssamplerAudioProcessorEditor::~TranssamplerAudioProcessorEditor()
{
    resetRateButton.setLookAndFeel(nullptr);
    resetOutputPitchButton.setLookAndFeel(nullptr);
    applyDetectedButton.setLookAndFeel(nullptr);
    flushBufferButton.setLookAndFeel(nullptr);
    resetEqButton.setLookAndFeel(nullptr);
}

void TranssamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b0f14));

    auto drawPanelGlow = [&g](juce::Rectangle<int> bounds, bool active, juce::Colour base, juce::Colour glow)
    {
        if (bounds.isEmpty())
            return;

        auto area = bounds.toFloat();
        juce::ColourGradient panelFill(base.brighter(0.1f), area.getCentreX(), area.getY(),
            base.darker(0.25f), area.getCentreX(), area.getBottom(), false);
        g.setGradientFill(panelFill);
        g.fillRoundedRectangle(area, 10.0f);

        if (active)
        {
            g.setColour(base.brighter(0.35f).withAlpha(0.6f));
            g.fillRoundedRectangle(area.reduced(2.0f, 2.0f), 9.0f);
        }

        if (active)
        {
            juce::ColourGradient halo(glow.withAlpha(0.45f), area.getCentreX(), area.getY(),
                glow.withAlpha(0.0f), area.getCentreX(), area.getBottom(), false);
            g.setGradientFill(halo);
            g.fillRoundedRectangle(area.expanded(3.0f, 3.0f), 12.0f);
        }

        g.setColour(juce::Colour(0x33000000));
        g.drawRoundedRectangle(area, 10.0f, 1.0f);
    };

    const int mode = static_cast<int>(processor.getAPVTS().getRawParameterValue("controlMode")->load());
    const bool pitchActive = (mode == 1);

    const juce::Colour panelBase(0x4a233846);
    drawPanelGlow(samplePanelBounds, !pitchActive, panelBase, juce::Colour(0xff2dd8ff));
    drawPanelGlow(pitchPanelBounds, pitchActive, panelBase, juce::Colour(0xff2dd8ff));
    drawPanelGlow(eqPanelBounds, false, juce::Colour(0xff17242d), juce::Colour(0xff9cff4f));

    if (!bufferProgressBounds.isEmpty() && display)
    {
        const auto bufferSeconds = display->points.empty() ? 0.0f : display->points.back().bufferSeconds;
        const float maxSeconds = static_cast<float>(processor.getMaxBufferSeconds());
        const float ratio = juce::jlimit(0.0f, 1.0f, bufferSeconds / juce::jmax(0.1f, maxSeconds));

        auto bar = bufferProgressBounds.toFloat();
        g.setColour(juce::Colour(0x1a000000));
        g.fillRoundedRectangle(bar, 6.0f);

        auto fill = bar;
        fill.setWidth(bar.getWidth() * ratio);
        juce::ColourGradient fillGrad(juce::Colour(0xff2dd8ff), fill.getX(), fill.getY(),
            juce::Colour(0xfff4b350), fill.getRight(), fill.getY(), false);
        g.setGradientFill(fillGrad);
        g.fillRoundedRectangle(fill, 6.0f);

        g.setColour(juce::Colour(0x66ffffff));
        g.setFont(juce::Font(11.0f, juce::Font::bold));
        g.drawText("Buffer " + juce::String(bufferSeconds, 2) + "s", bufferProgressBounds,
            juce::Justification::centred);
    }
}

void TranssamplerAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced(12);
    auto dashboard = bounds.removeFromTop(showSettings ? 270 : 210);
    auto outputGainColumn = dashboard.removeFromRight(88);
    auto top = dashboard.removeFromTop(showSettings ? 240 : 180);
    auto row = top.removeFromTop(26);

    modeLabel.setBounds(row.removeFromLeft(160));
    settingsButton.setBounds(row.removeFromLeft(100).reduced(0, 2));

    top.removeFromTop(6);
    auto panelRow = top.removeFromTop(120);
    auto leftGroup = panelRow.removeFromLeft(panelRow.getWidth() / 2);
    auto rightGroup = panelRow;

    samplePanelBounds = leftGroup.toNearestInt();
    pitchPanelBounds = rightGroup.toNearestInt();

    auto sampleHeader = samplePanelBounds;
    auto pitchHeader = pitchPanelBounds;
    sampleModeButton.setBounds(sampleHeader.removeFromTop(24));
    pitchModeButton.setBounds(pitchHeader.removeFromTop(24));

    auto leftInner = leftGroup.reduced(10.0f, 8.0f);
    auto rightInner = rightGroup.reduced(10.0f, 8.0f);
    leftInner.removeFromTop(30);
    rightInner.removeFromTop(30);

    rateLabel.setBounds(leftInner.removeFromTop(18));
    rateSlider.setBounds(leftInner.removeFromTop(26));
    auto rateInfoRow = leftInner.removeFromTop(18);
    inputRateLabel.setBounds(rateInfoRow.removeFromLeft(140));
    auto rateButtons = leftInner.removeFromTop(34);
    resetRateButton.setBounds(rateButtons.removeFromLeft(180).reduced(2, 2));
    rateMarker->setBounds(rateSlider.getBounds());

    auto pitchLabelRow = rightInner.removeFromTop(18);
    inputPitchLabel.setBounds(pitchLabelRow.removeFromLeft(140));
    outputPitchLabel.setBounds(pitchLabelRow.removeFromLeft(140));
    auto pitchRow = rightInner.removeFromTop(36);
    inputPitchSlider.setBounds(pitchRow.removeFromLeft(140));
    outputPitchSlider.setBounds(pitchRow.removeFromLeft(140));
    resetOutputPitchButton.setBounds(pitchRow.removeFromLeft(140).reduced(0, 2));

    auto detectRow = rightInner.removeFromTop(18);
    detectedPitchLabel.setBounds(detectRow.removeFromLeft(160));
    detectedOutputPitchLabel.setBounds(detectRow.removeFromLeft(160));

    auto applyRow = rightInner.removeFromTop(22);
    applyDetectedButton.setBounds(applyRow.removeFromLeft(140).reduced(0, 2));

    bufferLabel.setVisible(showSettings);
    bufferSlider.setVisible(showSettings);
    mediaPauseToggle.setVisible(showSettings);
    bufferPauseToggle.setVisible(showSettings);
    if (showSettings)
    {
        row = top.removeFromTop(34);
        bufferLabel.setBounds(row.removeFromLeft(160));
        bufferSlider.setBounds(row);
        row = top.removeFromTop(26);
        mediaPauseToggle.setBounds(row.removeFromLeft(260));
        row = top.removeFromTop(26);
        bufferPauseToggle.setBounds(row.removeFromLeft(220));
    }

    outputGainLabel.setBounds(outputGainColumn.removeFromTop(20));
    outputGainSlider.setBounds(outputGainColumn.reduced(8, 2));

    dashboard.removeFromTop(8);
    auto progressArea = dashboard.removeFromTop(22);
    flushBufferButton.setBounds(progressArea.removeFromRight(120).reduced(0, 1));
    bufferProgressBounds = progressArea.reduced(8, 6);

    bounds.removeFromTop(6);
    auto eqArea = bounds.removeFromTop(112);
    eqPanelBounds = eqArea.toNearestInt();
    auto eqInner = eqPanelBounds.reduced(10, 8);
    auto eqHeader = eqInner.removeFromTop(22);
    resetEqButton.setBounds(eqHeader.removeFromRight(70).reduced(0, 2));
    eqTitleLabel.setBounds(eqHeader);

    auto bandArea = eqInner.reduced(2, 0);
    const int bandWidth = bandArea.getWidth() / kEqBandCount;
    for (int band = 0; band < kEqBandCount; ++band)
    {
        auto bandBounds = bandArea.removeFromLeft(bandWidth).reduced(2, 0);
        eqBandLabels[static_cast<size_t>(band)].setBounds(bandBounds.removeFromTop(16));
        eqBandSliders[static_cast<size_t>(band)].setBounds(bandBounds);
    }

    bounds.removeFromTop(6);
    display->setBounds(bounds);
}

void TranssamplerAudioProcessorEditor::timerCallback()
{
    inputRateLabel.setText("Input: " + juce::String(processor.getCurrentSampleRate(), 0) + " Hz",
        juce::dontSendNotification);
    detectedPitchLabel.setText("Detected: " + juce::String(processor.getDetectedInputPitch(), 1) + " Hz",
        juce::dontSendNotification);
    detectedOutputPitchLabel.setText("Out: " + juce::String(processor.getDetectedOutputPitch(), 1) + " Hz",
        juce::dontSendNotification);
    updateControlMode();
}

void TranssamplerAudioProcessorEditor::updateControlMode()
{
    const int mode = static_cast<int>(processor.getAPVTS().getRawParameterValue("controlMode")->load());
    const bool usePitch = (mode == 1);

    const float activeAlpha = 1.0f;
    const float inactiveAlpha = 0.4f;

    auto setGroup = [](juce::Component& comp, bool enabled, float alpha)
    {
        comp.setEnabled(enabled);
        comp.setAlpha(alpha);
    };

    setGroup(rateLabel, !usePitch, usePitch ? inactiveAlpha : activeAlpha);
    setGroup(rateSlider, !usePitch, usePitch ? inactiveAlpha : activeAlpha);
    setGroup(inputRateLabel, !usePitch, usePitch ? inactiveAlpha : activeAlpha);
    setGroup(resetRateButton, !usePitch, usePitch ? inactiveAlpha : activeAlpha);
    if (rateMarker)
        rateMarker->setAlpha(usePitch ? inactiveAlpha : activeAlpha);

    setGroup(inputPitchLabel, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(inputPitchSlider, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(outputPitchLabel, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(outputPitchSlider, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(resetOutputPitchButton, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(detectedPitchLabel, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(applyDetectedButton, usePitch, usePitch ? activeAlpha : inactiveAlpha);
    setGroup(detectedOutputPitchLabel, usePitch, usePitch ? activeAlpha : inactiveAlpha);

    sampleModeButton.setToggleState(!usePitch, juce::dontSendNotification);
    pitchModeButton.setToggleState(usePitch, juce::dontSendNotification);

    const juce::Colour transparent(0x00000000);
    sampleModeButton.setColour(juce::TextButton::buttonColourId, transparent);
    pitchModeButton.setColour(juce::TextButton::buttonColourId, transparent);

    sampleModeButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffffffff));
    sampleModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));

    pitchModeButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffffffff));
    pitchModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));

    repaint();
}
