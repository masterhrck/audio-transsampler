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

        const float dx = area.getWidth() / static_cast<float>(bufferPoints.size());
        const float startX = area.getX();

        g.setColour(juce::Colour(0xfff4b350).withAlpha(0.9f));

        for (size_t i = 0; i < bufferPoints.size(); ++i)
        {
            const float x = startX + static_cast<float>(i) * dx;
            const float top = midY - bufferPoints[i].max * halfHeight;
            const float bottom = midY - bufferPoints[i].min * halfHeight;
            g.drawLine(x, top, x, bottom, 1.4f);
        }
    }

    void drawGlowDivider(juce::Graphics& g, float x, juce::Rectangle<float> area)
    {
        juce::Colour core(0xff2dd8ff);
        juce::Colour edge(0x002dd8ff);
        juce::ColourGradient glow(edge, x - 6.0f, area.getCentreY(), core, x, area.getCentreY(), true);
        glow.addColour(1.0, edge);
        g.setGradientFill(glow);
        g.fillRect(juce::Rectangle<float>(x - 6.0f, area.getY(), 12.0f, area.getHeight()));

        juce::ColourGradient vertical(core.withAlpha(0.0f), x, area.getY(),
            core.withAlpha(0.0f), x, area.getBottom(), false);
        vertical.addColour(0.5, core.withAlpha(0.9f));
        vertical.addColour(1.0, core.withAlpha(0.0f));
        g.setGradientFill(vertical);
        g.fillRect(juce::Rectangle<float>(x - 0.75f, area.getY(), 1.5f, area.getHeight()));
    }

    void timerCallback() override
    {
        processor.getVisualizationSnapshot(points, kDisplayPoints);
        processor.getBufferSnapshot(bufferPoints, kBufferPoints);
        repaint();
    }

    TranssamplerAudioProcessor& processor;
    std::vector<TranssamplerAudioProcessor::VisPoint> points;
    std::vector<TranssamplerAudioProcessor::BufferPoint> bufferPoints;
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

        auto tag = juce::Rectangle<float>(x + 6.0f, track.getY() - 16.0f, 88.0f, 16.0f);
        if (tag.getRight() > track.getRight())
            tag.setX(track.getRight() - tag.getWidth());
        if (tag.getX() < track.getX())
            tag.setX(track.getX());
        g.setColour(juce::Colour(0xaa0d0f14));
        g.fillRoundedRectangle(tag, 4.0f);
        g.setColour(juce::Colour(0xffe03a3a));
        g.setFont(juce::Font(11.0f, juce::Font::bold));
        g.drawText("Input", tag.toNearestInt(), juce::Justification::centred);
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
    rateLabel.setText("Input Sample Rate", juce::dontSendNotification);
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

    inputRateLabel.setJustificationType(juce::Justification::centredLeft);
    inputRateLabel.setColour(juce::Label::textColourId, juce::Colour(0xfff2b6b6));

    snapRateButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    snapRateButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffe03a3a));
    snapRateButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe03a3a));
    snapRateButton.onClick = [this]
    {
        if (auto* param = processor.getAPVTS().getParameter("targetRate"))
        {
            const float value = static_cast<float>(processor.getCurrentSampleRate());
            param->setValueNotifyingHost(param->convertTo0to1(value));
        }
    };

    rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "targetRate", rateSlider);
    bufferAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "maxBufferSeconds", bufferSlider);

    display = std::make_unique<WaveformDisplay>(processor);
    rateMarker = std::make_unique<InputRateMarker>(processor, rateSlider);

    addAndMakeVisible(rateLabel);
    addAndMakeVisible(rateSlider);
    addAndMakeVisible(inputRateLabel);
    addAndMakeVisible(snapRateButton);
    addAndMakeVisible(bufferLabel);
    addAndMakeVisible(bufferSlider);
    addAndMakeVisible(*display);
    addAndMakeVisible(*rateMarker);

    setSize(1100, 380);
}

TranssamplerAudioProcessorEditor::~TranssamplerAudioProcessorEditor() = default;

void TranssamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b0f14));

    inputRateLabel.setText("Input: " + juce::String(processor.getCurrentSampleRate(), 0) + " Hz",
        juce::dontSendNotification);
}

void TranssamplerAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced(12);
    auto top = bounds.removeFromTop(70);
    auto row = top.removeFromTop(34);

    rateLabel.setBounds(row.removeFromLeft(160));
    rateSlider.setBounds(row.removeFromLeft(row.getWidth() - 140));
    auto rateButtons = row;
    inputRateLabel.setBounds(rateButtons.removeFromTop(16));
    snapRateButton.setBounds(rateButtons.removeFromTop(18).reduced(0, 2));
    rateMarker->setBounds(rateSlider.getBounds());

    row = top.removeFromTop(34);
    bufferLabel.setBounds(row.removeFromLeft(160));
    bufferSlider.setBounds(row);

    bounds.removeFromTop(8);
    display->setBounds(bounds);
}
