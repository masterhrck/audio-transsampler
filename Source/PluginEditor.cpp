#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>
#include <complex>
#include <limits>

namespace
{
    constexpr int kDisplayPoints = 512;
    constexpr int kBufferPoints = 256;
    constexpr int kTimerHz = 30;
    constexpr float kWindowSeconds = 2.0f;
    constexpr int kSpectrogramFrames = 68;
    constexpr float kSpectrogramMinHistoryAlpha = 0.34f;
    constexpr float kEqQ = 1.41421356f;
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

class TranssamplerAudioProcessorEditor::SpectralEqDisplay final : public juce::Component,
                                                                  private juce::Timer
{
public:
    explicit SpectralEqDisplay(TranssamplerAudioProcessor& proc)
        : processor(proc)
    {
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
        startTimerHz(kTimerHz);
    }

    ~SpectralEqDisplay() override
    {
        endGesture();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();

        juce::ColourGradient background(juce::Colour(0xff18252e), bounds.getTopLeft(),
            juce::Colour(0xff0c1319), bounds.getBottomRight(), false);
        g.setGradientFill(background);
        g.fillRoundedRectangle(bounds, 10.0f);

        auto plot = getPlotBounds();
        drawSpectrogram(g, plot);
        drawGrid(g, plot);
        drawResponse(g, plot);
        drawNodes(g, plot);
        drawFooter(g, plot);
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        const int nextHover = findClosestBand(event.position, 24.0f);
        if (nextHover != hoverBand)
        {
            hoverBand = nextHover;
            repaint();
        }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        hoverBand = -1;
        repaint();
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!getPlotBounds().contains(event.position))
            return;

        if (event.mods.isPopupMenu())
        {
            const int band = findClosestBand(event.position, 28.0f);
            if (band >= 0)
                deleteBand(band);
            else
                addBandAt(event.position);

            repaint();
            return;
        }

        selectedBand = findClosestBand(event.position, 28.0f);
        if (selectedBand < 0)
            selectedBand = findClosestBandByFrequency(event.position.x);

        if (selectedBand < 0)
            return;

        beginGesture(selectedBand);
        updateBandFromPoint(selectedBand, event.position);
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (selectedBand < 0)
            return;

        updateBandFromPoint(selectedBand, event.position);
        repaint();
    }

    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (!getPlotBounds().contains(event.position))
            return;

        const int band = findWheelTargetBand(event.position);
        if (band < 0)
            return;

        const float fineScale = event.mods.isShiftDown() ? 0.25f : 1.0f;
        const float coarseScale = event.mods.isCommandDown() || event.mods.isCtrlDown() ? 2.0f : 1.0f;
        const float scrollDelta = wheel.deltaY * (wheel.isReversed ? -1.0f : 1.0f);
        const float deltaDb = scrollDelta * 6.0f * fineScale * coarseScale;
        if (std::abs(deltaDb) < 0.01f)
            return;

        nudgeBandGain(band, deltaDb);
        selectedBand = band;
        hoverBand = band;
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        endGesture();
        selectedBand = -1;
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
            return;

        const int band = findClosestBand(event.position, 32.0f);
        if (band >= 0)
        {
            setParameter(TranssamplerAudioProcessor::getEqBandGainParameterID(band), 0.0f);
            selectedBand = band;
            repaint();
        }
    }

private:
    juce::Rectangle<float> getPlotBounds() const
    {
        auto area = getLocalBounds().toFloat().reduced(14.0f, 8.0f);
        area.removeFromTop(28.0f);
        area.removeFromBottom(18.0f);
        return area;
    }

    static juce::Colour spectralColour(float value)
    {
        const float v = std::pow(juce::jlimit(0.0f, 1.0f, value), 0.82f);
        const juce::Colour low(0xff081117);
        const juce::Colour deep(0xff12344a);
        const juce::Colour cyan(0xff2dd8ff);
        const juce::Colour mint(0xff74ead0);
        const juce::Colour amber(0xfff4b350);
        const juce::Colour peak(0xfffff3bd);

        if (v < 0.20f)
            return low.interpolatedWith(deep, smoothStep(v / 0.20f)).withAlpha(0.26f + v * 0.9f);
        if (v < 0.48f)
            return deep.interpolatedWith(cyan, smoothStep((v - 0.20f) / 0.28f)).withAlpha(0.58f);
        if (v < 0.70f)
            return cyan.interpolatedWith(mint, smoothStep((v - 0.48f) / 0.22f)).withAlpha(0.72f);
        if (v < 0.88f)
            return mint.interpolatedWith(amber, smoothStep((v - 0.70f) / 0.18f)).withAlpha(0.82f);
        return amber.interpolatedWith(peak, smoothStep((v - 0.88f) / 0.12f)).withAlpha(0.92f);
    }

    static float smoothStep(float value)
    {
        const float x = juce::jlimit(0.0f, 1.0f, value);
        return x * x * (3.0f - 2.0f * x);
    }

    static float spectralHistoryAlpha(float row, int rows)
    {
        const float age = 1.0f - static_cast<float>(row)
            / static_cast<float>(juce::jmax(1, rows - 1));
        return kSpectrogramMinHistoryAlpha
            + (1.0f - kSpectrogramMinHistoryAlpha) * std::pow(juce::jlimit(0.0f, 1.0f, age), 0.72f);
    }

    static float sampleFrameMagnitude(const TranssamplerAudioProcessor::SpectrogramFrame& frame, float binPosition)
    {
        const int lastBin = TranssamplerAudioProcessor::spectrogramBinCount - 1;
        const float clamped = juce::jlimit(0.0f, static_cast<float>(lastBin), binPosition);
        const int bin0 = juce::jlimit(0, lastBin, static_cast<int>(std::floor(clamped)));
        const int bin1 = juce::jmin(lastBin, bin0 + 1);
        const float blend = clamped - static_cast<float>(bin0);
        const float a = frame.magnitudes[static_cast<size_t>(bin0)];
        const float b = frame.magnitudes[static_cast<size_t>(bin1)];
        return a + (b - a) * blend;
    }

    float sampleSpectrogramMagnitude(float binPosition, float framePosition, int rows) const
    {
        const int row0 = juce::jlimit(0, rows - 1, static_cast<int>(std::floor(framePosition)));
        const int row1 = juce::jmin(rows - 1, row0 + 1);
        const float blend = framePosition - static_cast<float>(row0);
        const auto& newerFrame = frames[static_cast<size_t>(frames.size() - 1 - row0)];
        const auto& olderFrame = frames[static_cast<size_t>(frames.size() - 1 - row1)];
        const float newer = sampleFrameMagnitude(newerFrame, binPosition);
        const float older = sampleFrameMagnitude(olderFrame, binPosition);
        return newer + (older - newer) * blend;
    }

    float getMaxFrequency() const
    {
        const float nyquist = static_cast<float>(processor.getCurrentSampleRate() * 0.5);
        return juce::jlimit(TranssamplerAudioProcessor::eqMinFrequencyHz + 1.0f,
            TranssamplerAudioProcessor::eqMaxFrequencyHz,
            juce::jmin(TranssamplerAudioProcessor::eqMaxFrequencyHz, nyquist * 0.9f));
    }

    float normaliseFrequency(float frequencyHz) const
    {
        const float minLog = std::log(TranssamplerAudioProcessor::eqMinFrequencyHz);
        const float maxLog = std::log(getMaxFrequency());
        const float clamped = juce::jlimit(TranssamplerAudioProcessor::eqMinFrequencyHz,
            getMaxFrequency(), frequencyHz);
        return (std::log(clamped) - minLog) / juce::jmax(0.001f, maxLog - minLog);
    }

    float frequencyFromNormalised(float normalised) const
    {
        const float minLog = std::log(TranssamplerAudioProcessor::eqMinFrequencyHz);
        const float maxLog = std::log(getMaxFrequency());
        return std::exp(minLog + (maxLog - minLog) * juce::jlimit(0.0f, 1.0f, normalised));
    }

    float xForFrequency(juce::Rectangle<float> plot, float frequencyHz) const
    {
        return plot.getX() + plot.getWidth() * normaliseFrequency(frequencyHz);
    }

    float frequencyForX(juce::Rectangle<float> plot, float x) const
    {
        const float normalised = (x - plot.getX()) / juce::jmax(1.0f, plot.getWidth());
        return frequencyFromNormalised(normalised);
    }

    float yForGain(juce::Rectangle<float> plot, float gainDb) const
    {
        const float normalised = (TranssamplerAudioProcessor::eqMaxGainDb - gainDb)
            / (TranssamplerAudioProcessor::eqMaxGainDb - TranssamplerAudioProcessor::eqMinGainDb);
        return plot.getY() + plot.getHeight() * juce::jlimit(0.0f, 1.0f, normalised);
    }

    float gainForY(juce::Rectangle<float> plot, float y) const
    {
        const float normalised = (y - plot.getY()) / juce::jmax(1.0f, plot.getHeight());
        return TranssamplerAudioProcessor::eqMaxGainDb
            - juce::jlimit(0.0f, 1.0f, normalised)
                * (TranssamplerAudioProcessor::eqMaxGainDb - TranssamplerAudioProcessor::eqMinGainDb);
    }

    bool isBandEnabled(int band) const
    {
        if (auto* value = processor.getAPVTS().getRawParameterValue(
                TranssamplerAudioProcessor::getEqBandEnabledParameterID(band)))
        {
            return value->load() > 0.5f;
        }

        return band < TranssamplerAudioProcessor::defaultEqBandCount;
    }

    float getBandFrequency(int band) const
    {
        if (auto* value = processor.getAPVTS().getRawParameterValue(
                TranssamplerAudioProcessor::getEqBandFrequencyParameterID(band)))
        {
            return value->load();
        }

        return TranssamplerAudioProcessor::getEqBandDefaultFrequency(band);
    }

    float getBandGain(int band) const
    {
        if (auto* value = processor.getAPVTS().getRawParameterValue(
                TranssamplerAudioProcessor::getEqBandGainParameterID(band)))
        {
            return value->load();
        }

        return 0.0f;
    }

    int getFirstInactiveBand() const
    {
        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
            if (!isBandEnabled(band))
                return band;

        return -1;
    }

    juce::Point<float> getBandPoint(int band, juce::Rectangle<float> plot) const
    {
        return
        {
            xForFrequency(plot, getBandFrequency(band)),
            yForGain(plot, getBandGain(band))
        };
    }

    int findClosestBand(juce::Point<float> point, float maxDistance) const
    {
        const auto plot = getPlotBounds();
        int closest = -1;
        float closestDistance = maxDistance;

        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
        {
            if (!isBandEnabled(band))
                continue;

            const auto bandPoint = getBandPoint(band, plot);
            const float distance = bandPoint.getDistanceFrom(point);
            if (distance < closestDistance)
            {
                closest = band;
                closestDistance = distance;
            }
        }

        return closest;
    }

    int findClosestBandByFrequency(float x) const
    {
        const auto plot = getPlotBounds();
        int closest = -1;
        float closestDistance = std::numeric_limits<float>::max();

        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
        {
            if (!isBandEnabled(band))
                continue;

            const float distance = std::abs(xForFrequency(plot, getBandFrequency(band)) - x);
            if (distance < closestDistance)
            {
                closest = band;
                closestDistance = distance;
            }
        }

        return closest;
    }

    int findWheelTargetBand(juce::Point<float> point) const
    {
        if (hoverBand >= 0 && isBandEnabled(hoverBand))
            return hoverBand;

        const int nearestPoint = findClosestBand(point, 32.0f);
        if (nearestPoint >= 0)
            return nearestPoint;

        if (selectedBand >= 0 && isBandEnabled(selectedBand))
            return selectedBand;

        return findClosestBandByFrequency(point.x);
    }

    void setParameter(const juce::String& parameterID, float value)
    {
        if (auto* param = processor.getAPVTS().getParameter(parameterID))
            param->setValueNotifyingHost(param->convertTo0to1(value));
    }

    void nudgeBandGain(int band, float deltaDb)
    {
        if (!isBandEnabled(band))
            return;

        if (auto* param = processor.getAPVTS().getParameter(
                TranssamplerAudioProcessor::getEqBandGainParameterID(band)))
        {
            const float nextGain = juce::jlimit(TranssamplerAudioProcessor::eqMinGainDb,
                TranssamplerAudioProcessor::eqMaxGainDb, getBandGain(band) + deltaDb);
            param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(nextGain));
            param->endChangeGesture();
        }
    }

    void deleteBand(int band)
    {
        endGesture();
        setParameter(TranssamplerAudioProcessor::getEqBandGainParameterID(band), 0.0f);
        setParameter(TranssamplerAudioProcessor::getEqBandEnabledParameterID(band), 0.0f);
        if (hoverBand == band)
            hoverBand = -1;
        if (selectedBand == band)
            selectedBand = -1;
    }

    void addBandAt(juce::Point<float> point)
    {
        const int band = getFirstInactiveBand();
        if (band < 0)
            return;

        const auto plot = getPlotBounds();
        const float frequencyHz = juce::jlimit(TranssamplerAudioProcessor::eqMinFrequencyHz,
            getMaxFrequency(), frequencyForX(plot, point.x));
        const float gainDb = juce::jlimit(TranssamplerAudioProcessor::eqMinGainDb,
            TranssamplerAudioProcessor::eqMaxGainDb, gainForY(plot, point.y));

        setParameter(TranssamplerAudioProcessor::getEqBandFrequencyParameterID(band), frequencyHz);
        setParameter(TranssamplerAudioProcessor::getEqBandGainParameterID(band), gainDb);
        setParameter(TranssamplerAudioProcessor::getEqBandEnabledParameterID(band), 1.0f);
        selectedBand = band;
        hoverBand = band;
    }

    void beginGesture(int band)
    {
        if (band < 0 || gestureBand == band)
            return;

        endGesture();
        gestureBand = band;
        if (auto* gain = processor.getAPVTS().getParameter(
                TranssamplerAudioProcessor::getEqBandGainParameterID(band)))
            gain->beginChangeGesture();
        if (auto* frequency = processor.getAPVTS().getParameter(
                TranssamplerAudioProcessor::getEqBandFrequencyParameterID(band)))
            frequency->beginChangeGesture();
    }

    void endGesture()
    {
        if (gestureBand < 0)
            return;

        if (auto* gain = processor.getAPVTS().getParameter(
                TranssamplerAudioProcessor::getEqBandGainParameterID(gestureBand)))
            gain->endChangeGesture();
        if (auto* frequency = processor.getAPVTS().getParameter(
                TranssamplerAudioProcessor::getEqBandFrequencyParameterID(gestureBand)))
            frequency->endChangeGesture();
        gestureBand = -1;
    }

    void updateBandFromPoint(int band, juce::Point<float> point)
    {
        const auto plot = getPlotBounds();
        const float frequencyHz = juce::jlimit(TranssamplerAudioProcessor::eqMinFrequencyHz,
            getMaxFrequency(), frequencyForX(plot, point.x));
        const float gainDb = juce::jlimit(TranssamplerAudioProcessor::eqMinGainDb,
            TranssamplerAudioProcessor::eqMaxGainDb, gainForY(plot, point.y));

        setParameter(TranssamplerAudioProcessor::getEqBandFrequencyParameterID(band), frequencyHz);
        setParameter(TranssamplerAudioProcessor::getEqBandGainParameterID(band), gainDb);
    }

    float bandResponseDb(float frequencyHz, float centreFrequencyHz, float gainDb) const
    {
        if (std::abs(gainDb) <= 0.001f)
            return 0.0f;

        const float sampleRate = static_cast<float>(juce::jmax(1.0, processor.getCurrentSampleRate()));
        const float frequency = juce::jlimit(TranssamplerAudioProcessor::eqMinFrequencyHz,
            sampleRate * 0.45f, centreFrequencyHz);
        const float amplitude = std::sqrt(juce::Decibels::decibelsToGain(gainDb));
        const float omega = juce::MathConstants<float>::twoPi * frequency / sampleRate;
        const float sinOmega = std::sin(omega);
        const float cosOmega = std::cos(omega);
        const float alpha = sinOmega / (2.0f * kEqQ);

        const float rawB0 = 1.0f + alpha * amplitude;
        const float rawB1 = -2.0f * cosOmega;
        const float rawB2 = 1.0f - alpha * amplitude;
        const float rawA0 = 1.0f + alpha / amplitude;
        const float rawA1 = -2.0f * cosOmega;
        const float rawA2 = 1.0f - alpha / amplitude;

        const float b0 = rawB0 / rawA0;
        const float b1 = rawB1 / rawA0;
        const float b2 = rawB2 / rawA0;
        const float a1 = rawA1 / rawA0;
        const float a2 = rawA2 / rawA0;

        const float targetOmega = juce::MathConstants<float>::twoPi * frequencyHz / sampleRate;
        const std::complex<float> z1(std::cos(-targetOmega), std::sin(-targetOmega));
        const auto z2 = z1 * z1;
        const auto numerator = b0 + b1 * z1 + b2 * z2;
        const auto denominator = 1.0f + a1 * z1 + a2 * z2;
        return juce::Decibels::gainToDecibels(std::abs(numerator / denominator), -48.0f);
    }

    float responseDbAt(float frequencyHz) const
    {
        float response = 0.0f;
        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
        {
            if (!isBandEnabled(band))
                continue;

            response += bandResponseDb(frequencyHz, getBandFrequency(band), getBandGain(band));
        }

        return juce::jlimit(TranssamplerAudioProcessor::eqMinGainDb,
            TranssamplerAudioProcessor::eqMaxGainDb, response);
    }

    void drawSpectrogram(juce::Graphics& g, juce::Rectangle<float> plot)
    {
        g.saveState();
        g.reduceClipRegion(plot.toNearestInt());

        g.setColour(juce::Colour(0xff071016));
        g.fillRect(plot);

        if (frames.empty())
        {
            juce::ColourGradient idle(juce::Colour(0x302dd8ff), plot.getTopLeft(),
                juce::Colour(0x10f4b350), plot.getBottomRight(), false);
            g.setGradientFill(idle);
            g.fillRect(plot);
        }
        else
        {
            const int rows = juce::jmin(static_cast<int>(frames.size()), kSpectrogramFrames);
            const auto imageArea = plot.toNearestInt();
            const int imageWidth = juce::jmax(1, imageArea.getWidth());
            const int imageHeight = juce::jmax(1, imageArea.getHeight());
            juce::Image spectrogramImage(juce::Image::ARGB, imageWidth, imageHeight, true);
            const float binScale = static_cast<float>(TranssamplerAudioProcessor::spectrogramBinCount - 1)
                / static_cast<float>(juce::jmax(1, imageWidth - 1));
            const float frameScale = static_cast<float>(rows - 1)
                / static_cast<float>(juce::jmax(1, imageHeight - 1));

            juce::Image::BitmapData pixels(spectrogramImage, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < imageHeight; ++y)
            {
                const float framePosition = static_cast<float>(y) * frameScale;
                const float historyAlpha = spectralHistoryAlpha(framePosition, rows);

                for (int x = 0; x < imageWidth; ++x)
                {
                    const float magnitude = sampleSpectrogramMagnitude(static_cast<float>(x) * binScale,
                        framePosition, rows);
                    if (magnitude <= 0.006f)
                        continue;

                    pixels.setPixelColour(x, y, spectralColour(magnitude).withMultipliedAlpha(historyAlpha));
                }
            }

            g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
            g.drawImageAt(spectrogramImage, imageArea.getX(), imageArea.getY());
        }

        juce::ColourGradient veil(juce::Colour(0x00000000), plot.getX(), plot.getY(),
            juce::Colour(0x22000000), plot.getX(), plot.getBottom(), false);
        veil.addColour(0.60, juce::Colour(0x08000000));
        g.setGradientFill(veil);
        g.fillRect(plot);

        g.restoreState();

        g.setColour(juce::Colour(0x66000000));
        g.drawRoundedRectangle(plot, 8.0f, 1.0f);
    }

    void drawGrid(juce::Graphics& g, juce::Rectangle<float> plot)
    {
        g.setColour(juce::Colour(0x14cfe7f0));
        for (float gain : { TranssamplerAudioProcessor::eqMaxGainDb, 0.0f, TranssamplerAudioProcessor::eqMinGainDb })
        {
            const float y = yForGain(plot, gain);
            g.drawLine(plot.getX(), y, plot.getRight(), y, gain == 0.0f ? 1.1f : 0.6f);
        }

        const std::array<float, 10> frequencies
        {
            31.0f, 63.0f, 125.0f, 250.0f, 500.0f,
            1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
        };

        g.setFont(juce::Font(11.0f, juce::Font::bold));
        for (float frequency : frequencies)
        {
            if (frequency > getMaxFrequency())
                continue;

            const float x = xForFrequency(plot, frequency);
            g.setColour(juce::Colour(0x10cfe7f0));
            g.drawLine(x, plot.getY(), x, plot.getBottom(), 0.6f);
            g.setColour(juce::Colour(0x70cfe7f0));
            g.drawText(TranssamplerAudioProcessor::formatFrequency(frequency),
                juce::Rectangle<int>(static_cast<int>(x - 28.0f), static_cast<int>(plot.getBottom() + 2.0f), 56, 14),
                juce::Justification::centred);
        }

        g.setColour(juce::Colour(0x66cfe7f0));
        g.drawText("+12", juce::Rectangle<int>(static_cast<int>(plot.getX()), static_cast<int>(plot.getY() - 1.0f), 34, 14),
            juce::Justification::centredLeft);
        g.drawText("0 dB", juce::Rectangle<int>(static_cast<int>(plot.getX()), static_cast<int>(yForGain(plot, 0.0f) - 8.0f), 42, 16),
            juce::Justification::centredLeft);
        g.drawText("-12", juce::Rectangle<int>(static_cast<int>(plot.getX()), static_cast<int>(plot.getBottom() - 13.0f), 34, 14),
            juce::Justification::centredLeft);
    }

    void drawResponse(juce::Graphics& g, juce::Rectangle<float> plot)
    {
        juce::Path response;
        juce::Path fill;
        const int points = 240;

        for (int i = 0; i < points; ++i)
        {
            const float normalised = static_cast<float>(i) / static_cast<float>(points - 1);
            const float frequency = frequencyFromNormalised(normalised);
            const float x = plot.getX() + plot.getWidth() * normalised;
            const float y = yForGain(plot, responseDbAt(frequency));

            if (i == 0)
            {
                response.startNewSubPath(x, y);
                fill.startNewSubPath(x, yForGain(plot, 0.0f));
                fill.lineTo(x, y);
            }
            else
            {
                response.lineTo(x, y);
                fill.lineTo(x, y);
            }
        }

        fill.lineTo(plot.getRight(), yForGain(plot, 0.0f));
        fill.closeSubPath();

        juce::ColourGradient fillGradient(juce::Colour(0x402dd8ff), plot.getX(), plot.getY(),
            juce::Colour(0x34f4b350), plot.getRight(), plot.getY(), false);
        g.setGradientFill(fillGradient);
        g.fillPath(fill);

        juce::ColourGradient lineGradient(juce::Colour(0xff2dd8ff), plot.getX(), plot.getY(),
            juce::Colour(0xfff4b350), plot.getRight(), plot.getY(), false);
        g.setGradientFill(lineGradient);
        g.strokePath(response, juce::PathStrokeType(2.6f, juce::PathStrokeType::curved,
            juce::PathStrokeType::rounded));
    }

    void drawNodes(juce::Graphics& g, juce::Rectangle<float> plot)
    {
        g.setFont(juce::Font(11.0f, juce::Font::bold));

        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
        {
            if (!isBandEnabled(band))
                continue;

            const auto point = getBandPoint(band, plot);
            const float gain = getBandGain(band);
            const bool active = std::abs(gain) > 0.05f;
            const bool selected = band == selectedBand || band == hoverBand;
            const float radius = selected ? 7.5f : 6.0f;
            const auto colour = gain >= 0.0f ? juce::Colour(0xfff4b350) : juce::Colour(0xff2dd8ff);

            g.setColour(juce::Colour(0xaa000000));
            g.fillEllipse(point.x - radius - 2.0f, point.y - radius + 2.0f,
                (radius + 2.0f) * 2.0f, (radius + 2.0f) * 2.0f);

            g.setColour(colour.withAlpha(active || selected ? 0.95f : 0.55f));
            g.fillEllipse(point.x - radius, point.y - radius, radius * 2.0f, radius * 2.0f);

            g.setColour(juce::Colour(0xffcfe7f0).withAlpha(selected ? 0.95f : 0.45f));
            g.drawEllipse(point.x - radius - 3.0f, point.y - radius - 3.0f,
                (radius + 3.0f) * 2.0f, (radius + 3.0f) * 2.0f, selected ? 1.8f : 1.0f);

            if (selected || active)
            {
                const auto label = TranssamplerAudioProcessor::formatFrequency(getBandFrequency(band))
                    + "  " + juce::String(gain, 1) + " dB";
                auto bubble = juce::Rectangle<float>(point.x - 52.0f,
                    point.y < plot.getCentreY() ? point.y + 12.0f : point.y - 30.0f, 104.0f, 20.0f);
                bubble = bubble.getIntersection(plot.expanded(0.0f, 18.0f));
                g.setColour(juce::Colour(0xd60b1117));
                g.fillRoundedRectangle(bubble, 5.0f);
                g.setColour(colour.withAlpha(0.9f));
                g.drawRoundedRectangle(bubble, 5.0f, 1.0f);
                g.setColour(juce::Colour(0xffe8f8ff));
                g.drawText(label, bubble.toNearestInt(), juce::Justification::centred);
            }
        }
    }

    void drawFooter(juce::Graphics& g, juce::Rectangle<float> plot)
    {
        juce::ignoreUnused(plot);
        const auto footer = getLocalBounds().toFloat().removeFromBottom(18.0f).reduced(14.0f, 0.0f);
        g.setFont(juce::Font(11.0f));
        g.setColour(juce::Colour(0x96cfe7f0));
        g.drawText("Drag or scroll points to tune. Right-click empty space to add, right-click a point to delete, double-click to flatten.",
            footer.toNearestInt(), juce::Justification::centredLeft);
    }

    void timerCallback() override
    {
        processor.getSpectrogramSnapshot(frames, kSpectrogramFrames);
        repaint();
    }

    TranssamplerAudioProcessor& processor;
    std::vector<TranssamplerAudioProcessor::SpectrogramFrame> frames;
    int hoverBand = -1;
    int selectedBand = -1;
    int gestureBand = -1;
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

    eqTitleLabel.setText("Spectral EQ", juce::dontSendNotification);
    eqTitleLabel.setJustificationType(juce::Justification::centredLeft);
    eqTitleLabel.setColour(juce::Label::textColourId, juce::Colour(0xffcfe7f0));

    resetEqButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b343c));
    resetEqButton.setColour(juce::TextButton::textColourOnId, juce::Colour(0xffcfe7f0));
    resetEqButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffcfe7f0));
    resetEqButton.setLookAndFeel(&buttonLookAndFeel);
    resetEqButton.onClick = [this]
    {
        for (int band = 0; band < TranssamplerAudioProcessor::eqBandCount; ++band)
        {
            const bool enabled = band < TranssamplerAudioProcessor::defaultEqBandCount;
            if (auto* param = processor.getAPVTS().getParameter(
                    TranssamplerAudioProcessor::getEqBandEnabledParameterID(band)))
                param->setValueNotifyingHost(param->convertTo0to1(enabled ? 1.0f : 0.0f));

            if (auto* param = processor.getAPVTS().getParameter(
                    TranssamplerAudioProcessor::getEqBandFrequencyParameterID(band)))
                param->setValueNotifyingHost(param->convertTo0to1(
                    TranssamplerAudioProcessor::getEqBandDefaultFrequency(band)));

            if (auto* param = processor.getAPVTS().getParameter(
                    TranssamplerAudioProcessor::getEqBandGainParameterID(band)))
                param->setValueNotifyingHost(param->convertTo0to1(0.0f));
        }
    };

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
    inputPitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "inputPitch", inputPitchSlider);
    outputPitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "outputPitch", outputPitchSlider);
    mediaPauseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.getAPVTS(), "mediaPauseEnabled", mediaPauseToggle);
    bufferPauseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.getAPVTS(), "bufferPauseEnabled", bufferPauseToggle);

    display = std::make_unique<WaveformDisplay>(processor);
    spectralEqDisplay = std::make_unique<SpectralEqDisplay>(processor);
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
    addAndMakeVisible(*spectralEqDisplay);
    addAndMakeVisible(eqTitleLabel);
    addAndMakeVisible(resetEqButton);
    addAndMakeVisible(mediaPauseToggle);
    addAndMakeVisible(bufferPauseToggle);
    addAndMakeVisible(flushBufferButton);
    addAndMakeVisible(settingsButton);
    addAndMakeVisible(*display);
    addAndMakeVisible(*rateMarker);

    startTimerHz(10);
    updateControlMode();

    setSize(1100, 590);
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
    auto eqArea = bounds.removeFromTop(154);
    eqPanelBounds = eqArea.toNearestInt();
    auto eqInner = eqPanelBounds.reduced(10, 8);
    auto eqHeader = eqInner.removeFromTop(22);
    resetEqButton.setBounds(eqHeader.removeFromRight(96).reduced(0, 2));
    eqTitleLabel.setBounds(eqHeader);
    spectralEqDisplay->setBounds(eqPanelBounds);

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
