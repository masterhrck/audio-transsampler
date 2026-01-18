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

        const float gap = 10.0f;
        const float panelWidth = (plot.getWidth() - 2.0f * gap) / 3.0f;

        auto leftPanel = plot.removeFromLeft(panelWidth);
        plot.removeFromLeft(gap);
        auto midPanel = plot.removeFromLeft(panelWidth);
        plot.removeFromLeft(gap);
        auto rightPanel = plot;

        drawPanelBase(g, leftPanel, juce::Colour(0x22000000));
        drawPanelBase(g, midPanel, juce::Colour(0x1a000000));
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

        drawWaveformWindow(g, leftPanel, false, true);
        drawBufferPanel(g, midPanel);
        drawWaveformWindow(g, rightPanel, true, false);

        const float bufferSeconds = points.back().bufferSeconds;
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
        if (bufferPoints.empty())
            return;

        const float bufferSeconds = points.back().bufferSeconds;
        const float maxSeconds = static_cast<float>(processor.getMaxBufferSeconds());
        const float ratio = juce::jlimit(0.0f, 1.0f, bufferSeconds / juce::jmax(0.1f, maxSeconds));

        auto activeArea = area;
        activeArea.setWidth(activeArea.getWidth() * ratio);

        g.setColour(juce::Colour(0x22000000));
        g.fillRoundedRectangle(activeArea, 8.0f);

        const float midY = area.getCentreY();
        const float halfHeight = area.getHeight() * 0.45f;

        const float dx = activeArea.getWidth() / static_cast<float>(bufferPoints.size());
        const float startX = activeArea.getX();

        g.setColour(juce::Colour(0xfff4b350).withAlpha(0.9f));

        for (size_t i = 0; i < bufferPoints.size(); ++i)
        {
            const float x = startX + static_cast<float>(i) * dx;
            const float top = midY - bufferPoints[i].max * halfHeight;
            const float bottom = midY - bufferPoints[i].min * halfHeight;
            g.drawLine(x, top, x, bottom, 1.4f);
        }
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

    rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "targetRate", rateSlider);

    display = std::make_unique<WaveformDisplay>(processor);

    addAndMakeVisible(rateLabel);
    addAndMakeVisible(rateSlider);
    addAndMakeVisible(*display);

    setSize(640, 360);
}

TranssamplerAudioProcessorEditor::~TranssamplerAudioProcessorEditor() = default;

void TranssamplerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b0f14));
}

void TranssamplerAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced(12);
    auto top = bounds.removeFromTop(40);

    rateLabel.setBounds(top.removeFromLeft(160));
    rateSlider.setBounds(top);

    bounds.removeFromTop(8);
    display->setBounds(bounds);
}
