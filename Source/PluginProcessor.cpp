#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <limits>
#include <functional>
#include <thread>
#include <chrono>

#if JUCE_WINDOWS
 #include <winrt/Windows.Media.Control.h>
 #include <winrt/Windows.Foundation.h>
 #include <winrt/base.h>
#elif JUCE_MAC
 #include "MacMediaSessionWatcher.h"
#endif

namespace
{
    constexpr float kSilenceThresholdDb = -60.0f;
    constexpr int kMinCapacitySamples = 2;
    constexpr float kMinTargetRate = 8000.0f;
    constexpr float kMaxTargetRate = 384000.0f;
    constexpr int kStateSchemaVersion = 4;
    constexpr float kEqQ = 1.41421356f;
    constexpr std::array<float, TranssamplerAudioProcessor::defaultEqBandCount> kEqBandFrequencies
    {
        31.0f, 63.0f, 125.0f, 250.0f, 500.0f,
        1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
    };
    constexpr std::array<const char*, TranssamplerAudioProcessor::defaultEqBandCount> kEqBandLabels
    {
        "31", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"
    };
    constexpr std::array<const char*, TranssamplerAudioProcessor::eqBandCount> kEqBandGainParameterIDs
    {
        "eq31HzGainDb", "eq63HzGainDb", "eq125HzGainDb", "eq250HzGainDb", "eq500HzGainDb",
        "eq1kHzGainDb", "eq2kHzGainDb", "eq4kHzGainDb", "eq8kHzGainDb", "eq16kHzGainDb",
        "eqBand11GainDb", "eqBand12GainDb", "eqBand13GainDb", "eqBand14GainDb",
        "eqBand15GainDb", "eqBand16GainDb", "eqBand17GainDb", "eqBand18GainDb",
        "eqBand19GainDb", "eqBand20GainDb", "eqBand21GainDb", "eqBand22GainDb",
        "eqBand23GainDb", "eqBand24GainDb"
    };
    constexpr std::array<const char*, TranssamplerAudioProcessor::eqBandCount> kEqBandFrequencyParameterIDs
    {
        "eqBand1FrequencyHz", "eqBand2FrequencyHz", "eqBand3FrequencyHz", "eqBand4FrequencyHz",
        "eqBand5FrequencyHz", "eqBand6FrequencyHz", "eqBand7FrequencyHz", "eqBand8FrequencyHz",
        "eqBand9FrequencyHz", "eqBand10FrequencyHz", "eqBand11FrequencyHz", "eqBand12FrequencyHz",
        "eqBand13FrequencyHz", "eqBand14FrequencyHz", "eqBand15FrequencyHz", "eqBand16FrequencyHz",
        "eqBand17FrequencyHz", "eqBand18FrequencyHz", "eqBand19FrequencyHz", "eqBand20FrequencyHz",
        "eqBand21FrequencyHz", "eqBand22FrequencyHz", "eqBand23FrequencyHz", "eqBand24FrequencyHz"
    };
    constexpr std::array<const char*, TranssamplerAudioProcessor::eqBandCount> kEqBandEnabledParameterIDs
    {
        "eqBand1Enabled", "eqBand2Enabled", "eqBand3Enabled", "eqBand4Enabled",
        "eqBand5Enabled", "eqBand6Enabled", "eqBand7Enabled", "eqBand8Enabled",
        "eqBand9Enabled", "eqBand10Enabled", "eqBand11Enabled", "eqBand12Enabled",
        "eqBand13Enabled", "eqBand14Enabled", "eqBand15Enabled", "eqBand16Enabled",
        "eqBand17Enabled", "eqBand18Enabled", "eqBand19Enabled", "eqBand20Enabled",
        "eqBand21Enabled", "eqBand22Enabled", "eqBand23Enabled", "eqBand24Enabled"
    };
}

#if JUCE_WINDOWS
class TranssamplerAudioProcessor::MediaSessionWatcher
{
public:
    using TrackCallback = std::function<void()>;

    explicit MediaSessionWatcher(TrackCallback callback)
        : onTrackChanged(std::move(callback))
    {
        running.store(true, std::memory_order_release);
        worker = std::thread([this] { run(); });
    }

    ~MediaSessionWatcher()
    {
        stop();
    }

    void setEnabled(bool enabled)
    {
        enabledFlag.store(enabled, std::memory_order_release);
    }

    void requestPause()
    {
        pendingPause.store(true, std::memory_order_release);
    }

    void requestPlay()
    {
        pendingPlay.store(true, std::memory_order_release);
    }

    void stop()
    {
        running.store(false, std::memory_order_release);
        if (worker.joinable())
            worker.join();
    }

private:
    void run()
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);

        winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager manager{ nullptr };
        try
        {
            manager = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        }
        catch (...)
        {
            return;
        }

        std::wstring lastId;
        bool hasId = false;

        while (running.load(std::memory_order_acquire))
        {
            const bool enabled = enabledFlag.load(std::memory_order_acquire);
            if (!enabled && !pendingPause.load(std::memory_order_acquire)
                && !pendingPlay.load(std::memory_order_acquire))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }

            try
            {
                auto session = manager.GetCurrentSession();
                if (session)
                {
                    if (pendingPause.exchange(false, std::memory_order_acq_rel))
                        session.TryPauseAsync();
                    if (pendingPlay.exchange(false, std::memory_order_acq_rel))
                        session.TryPlayAsync();

                    if (!enabled)
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(200));
                        continue;
                    }

                    auto props = session.TryGetMediaPropertiesAsync().get();
                    const std::wstring title = props.Title().c_str();
                    const std::wstring artist = props.Artist().c_str();
                    const std::wstring album = props.AlbumTitle().c_str();

                    std::wstring id = title;
                    id.append(L"|").append(artist).append(L"|").append(album);

                    if (!id.empty())
                    {
                        if (!hasId)
                        {
                            hasId = true;
                            lastId = id;
                        }
                        else if (id != lastId)
                        {
                            lastId = id;
                            if (onTrackChanged)
                                onTrackChanged();
                        }
                    }
                }
            }
            catch (...)
            {
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    std::atomic<bool> running{ false };
    std::atomic<bool> enabledFlag{ false };
    std::atomic<bool> pendingPause{ false };
    std::atomic<bool> pendingPlay{ false };
    std::thread worker;
    TrackCallback onTrackChanged;
};
#elif JUCE_MAC
class TranssamplerAudioProcessor::MediaSessionWatcher
{
public:
    using TrackCallback = std::function<void()>;

    explicit MediaSessionWatcher(TrackCallback callback)
        : watcher(std::move(callback))
    {
    }

    void setEnabled(bool enabled) { watcher.setEnabled(enabled); }
    void requestPause() { watcher.requestPause(); }
    void requestPlay() { watcher.requestPlay(); }
    void stop() { watcher.stop(); }

private:
    MacMediaSessionWatcher watcher;
};
#else
class TranssamplerAudioProcessor::MediaSessionWatcher
{
public:
    using TrackCallback = std::function<void()>;
    explicit MediaSessionWatcher(TrackCallback) {}
    void setEnabled(bool) {}
    void requestPause() {}
    void requestPlay() {}
    void stop() {}
};
#endif

TranssamplerAudioProcessor::TranssamplerAudioProcessor()
    : AudioProcessor(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true))
    , apvts(*this, nullptr, "PARAMS", createParameterLayout())
{
    configFile = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("AudioTranssampler")
        .getChildFile("config.xml");
    apvts.state.addListener(this);
    apvts.addParameterListener("targetRate", this);
    apvts.addParameterListener("maxBufferSeconds", this);
    apvts.addParameterListener("controlMode", this);
    apvts.addParameterListener("inputPitch", this);
    apvts.addParameterListener("outputPitch", this);
    apvts.addParameterListener("outputGainDb", this);
    apvts.addParameterListener("mediaPauseEnabled", this);
    apvts.addParameterListener("bufferPauseEnabled", this);
    for (int band = 0; band < eqBandCount; ++band)
    {
        apvts.addParameterListener(getEqBandGainParameterID(band), this);
        apvts.addParameterListener(getEqBandFrequencyParameterID(band), this);
        apvts.addParameterListener(getEqBandEnabledParameterID(band), this);
    }

#if JUCE_WINDOWS || JUCE_MAC
    mediaWatcher = std::make_unique<MediaSessionWatcher>([this]
    {
        mediaNewSong.store(true, std::memory_order_release);
    });
#endif

    if (auto* param = apvts.getRawParameterValue("mediaPauseEnabled"))
        setMediaPauseEnabled(param->load() > 0.5f);
    if (auto* param = apvts.getRawParameterValue("bufferPauseEnabled"))
        setBufferPauseEnabled(param->load() > 0.5f);
}

TranssamplerAudioProcessor::~TranssamplerAudioProcessor()
{
    apvts.state.removeListener(this);
    apvts.removeParameterListener("targetRate", this);
    apvts.removeParameterListener("maxBufferSeconds", this);
    apvts.removeParameterListener("controlMode", this);
    apvts.removeParameterListener("inputPitch", this);
    apvts.removeParameterListener("outputPitch", this);
    apvts.removeParameterListener("outputGainDb", this);
    apvts.removeParameterListener("mediaPauseEnabled", this);
    apvts.removeParameterListener("bufferPauseEnabled", this);
    for (int band = 0; band < eqBandCount; ++band)
    {
        apvts.removeParameterListener(getEqBandGainParameterID(band), this);
        apvts.removeParameterListener(getEqBandFrequencyParameterID(band), this);
        apvts.removeParameterListener(getEqBandEnabledParameterID(band), this);
    }

#if JUCE_WINDOWS || JUCE_MAC
    if (mediaWatcher)
        mediaWatcher->stop();
    mediaWatcher.reset();
#endif
}

const juce::String TranssamplerAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool TranssamplerAudioProcessor::acceptsMidi() const
{
    return false;
}

bool TranssamplerAudioProcessor::producesMidi() const
{
    return false;
}

bool TranssamplerAudioProcessor::isMidiEffect() const
{
    return false;
}

double TranssamplerAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int TranssamplerAudioProcessor::getNumPrograms()
{
    return 1;
}

int TranssamplerAudioProcessor::getCurrentProgram()
{
    return 0;
}

void TranssamplerAudioProcessor::setCurrentProgram(int)
{
}

const juce::String TranssamplerAudioProcessor::getProgramName(int)
{
    return {};
}

void TranssamplerAudioProcessor::changeProgramName(int, const juce::String&)
{
}

void TranssamplerAudioProcessor::prepareToPlay(double sampleRate, int)
{
    currentSampleRate = sampleRate;
    snapshotSampleRate.store(sampleRate, std::memory_order_release);
    processedSamples = 0.0;

    logMessage("prepareToPlay hasHostState=" + juce::String(hasHostState ? "true" : "false")
        + " hostStateHasValues=" + juce::String(hostStateHasValues ? "true" : "false")
        + " loadedFromFile=" + juce::String(loadedFromFile ? "true" : "false"));

    if (!loadedFromFile && (!hasHostState || !hostStateHasValues))
    {
        logMessage("prepareToPlay: loading config");
        loadStateFromFile();
        loadedFromFile = true;
        suppressSave = false;
    }

    initialiseTargetRateFromInputIfNeeded();

    const int capacitySamples = juce::jmax(kMinCapacitySamples,
        static_cast<int>(std::ceil(maxBufferSeconds * sampleRate)) + 2);
    ring.prepare(getTotalNumInputChannels(), capacitySamples);
    prepareEq(getTotalNumOutputChannels(), sampleRate);
    inputScratch.setSize(getTotalNumInputChannels(), 0);

    const int fftSize = pitchFft.getSize();
    pitchFifo.assign(static_cast<size_t>(fftSize), 0.0f);
    pitchFftData.assign(static_cast<size_t>(fftSize * 2), 0.0f);
    pitchFifoIndex = 0;
    pitchHistoryIndex = 0;
    for (auto& entry : pitchHistory)
        entry = {};
    outputPitchFifo.assign(static_cast<size_t>(fftSize), 0.0f);
    outputPitchFftData.assign(static_cast<size_t>(fftSize * 2), 0.0f);
    outputPitchFifoIndex = 0;
    outputPitchHistoryIndex = 0;
    for (auto& entry : outputPitchHistory)
        entry = {};

    const int spectrogramFftSize = spectrogramFft.getSize();
    spectrogramFifo.assign(static_cast<size_t>(spectrogramFftSize), 0.0f);
    spectrogramFftData.assign(static_cast<size_t>(spectrogramFftSize * 2), 0.0f);
    smoothedSpectrogramBins.fill(0.0f);
    spectrogramFifoIndex = 0;
}

void TranssamplerAudioProcessor::releaseResources()
{
}

bool TranssamplerAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainOut = layouts.getMainOutputChannelSet();
    const auto& mainIn = layouts.getMainInputChannelSet();

    if (mainOut != mainIn)
        return false;

    if (mainOut.isDisabled())
        return false;

    return mainOut == juce::AudioChannelSet::mono()
        || mainOut == juce::AudioChannelSet::stereo();
}

void TranssamplerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    if (numChannels == 0 || numSamples == 0)
        return;

    if (numChannels != ring.channels)
    {
        const int capacitySamples = juce::jmax(kMinCapacitySamples,
            static_cast<int>(std::ceil(maxBufferSeconds * currentSampleRate)) + 2);
        ring.prepare(numChannels, capacitySamples);
        prepareEq(numChannels, currentSampleRate);
    }
    else if (numChannels != eqPreparedChannels)
    {
        prepareEq(numChannels, currentSampleRate);
    }

    if (pendingBufferFlush.exchange(false, std::memory_order_acq_rel))
    {
        const bool shouldResumeMedia = drainingForNewSong || bufferPauseActive;
        ring.reset();
        resetEqFilters();
        snapshotTotalWritten.store(0, std::memory_order_release);
        snapshotReadPos.store(0.0, std::memory_order_release);
        mediaNewSong.store(false, std::memory_order_release);
        drainingForNewSong = false;
        mediaResumePending = false;
        bufferPauseActive = false;

        if (shouldResumeMedia)
            requestMediaPlay();
    }

    if (inputScratch.getNumChannels() != numChannels || inputScratch.getNumSamples() < numSamples)
        inputScratch.setSize(numChannels, numSamples, false, false, true);

    for (int ch = 0; ch < numChannels; ++ch)
        inputScratch.copyFrom(ch, 0, buffer, ch, 0, numSamples);

    const float maxBufferParam = apvts.getRawParameterValue("maxBufferSeconds")->load();
    const int nextMaxSeconds = juce::jlimit(5, 300, static_cast<int>(std::round(maxBufferParam)));
    if (nextMaxSeconds != maxBufferSeconds)
    {
        maxBufferSeconds = nextMaxSeconds;
        const int capacitySamples = juce::jmax(kMinCapacitySamples,
            static_cast<int>(std::ceil(maxBufferSeconds * currentSampleRate)) + 2);
        ring.prepare(numChannels, capacitySamples);
    }

    const int controlMode = static_cast<int>(apvts.getRawParameterValue("controlMode")->load());
    const float targetRate = apvts.getRawParameterValue("targetRate")->load();
    const float inputPitch = apvts.getRawParameterValue("inputPitch")->load();
    const float outputPitch = apvts.getRawParameterValue("outputPitch")->load();
    const float outputGain = juce::Decibels::decibelsToGain(
        apvts.getRawParameterValue("outputGainDb")->load());

    double availableBefore = 0.0;
    bool bufferEmpty = true;
    bool bufferFull = false;

    double desiredRate = targetRate;
    if (controlMode == 1)
    {
        const double safeIn = juce::jmax(1.0, static_cast<double>(inputPitch));
        const double safeOut = juce::jmax(1.0, static_cast<double>(outputPitch));
        desiredRate = static_cast<double>(currentSampleRate) * (safeOut / safeIn);
        desiredRate = juce::jlimit(static_cast<double>(kMinTargetRate), static_cast<double>(kMaxTargetRate), desiredRate);
    }

    float peak = 0.0f;
    float inMin = std::numeric_limits<float>::max();
    float inMax = std::numeric_limits<float>::lowest();
    for (int ch = 0; ch < numChannels; ++ch)
    {
        peak = juce::jmax(peak, buffer.getMagnitude(ch, 0, numSamples));

        const float* readPtr = buffer.getReadPointer(ch);
        for (int sample = 0; sample < numSamples; ++sample)
        {
            const float value = readPtr[sample];
            inMin = juce::jmin(inMin, value);
            inMax = juce::jmax(inMax, value);
        }
    }

    const float silenceThreshold = juce::Decibels::decibelsToGain(kSilenceThresholdDb);
    const bool isSilent = peak < silenceThreshold;

    const double nowSeconds = processedSamples / juce::jmax(1.0, currentSampleRate);
    const double bufferSeconds = ring.available() / juce::jmax(1.0, currentSampleRate);

    const bool mediaPause = mediaPauseEnabled.load(std::memory_order_acquire);
    const bool bufferPause = bufferPauseEnabled.load(std::memory_order_acquire);
    if (mediaPause && mediaNewSong.exchange(false, std::memory_order_acq_rel))
    {
        if (bufferSeconds > 1.0)
        {
            drainingForNewSong = true;
            mediaResumePending = false;
            mediaResumeUntilSeconds = 0.0;
            requestMediaPause();
        }
        else
        {
            drainingForNewSong = false;
            mediaResumePending = true;
            mediaResumeUntilSeconds = nowSeconds + 2.0;
            requestMediaPlay();
        }
    }
    if (!mediaPause)
    {
        drainingForNewSong = false;
        mediaResumePending = false;
    }

    if (drainingForNewSong && bufferSeconds <= 1.0)
    {
        drainingForNewSong = false;
        mediaResumePending = true;
        mediaResumeUntilSeconds = nowSeconds + 2.0;
        requestMediaPlay();
    }

    if (mediaResumePending)
    {
        requestMediaPlay();
        if (nowSeconds > mediaResumeUntilSeconds)
            mediaResumePending = false;
    }

    const bool shouldPushInput = !isSilent;

    if (controlMode == 1 && !isSilent)
    {
        const int fftSize = pitchFft.getSize();
        for (int sample = 0; sample < numSamples; ++sample)
        {
            float mono = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                mono += inputScratch.getSample(ch, sample);
            mono /= static_cast<float>(numChannels);

            pitchFifo[static_cast<size_t>(pitchFifoIndex++)] = mono;
            if (pitchFifoIndex >= fftSize)
            {
                std::copy(pitchFifo.begin(), pitchFifo.end(), pitchFftData.begin());
                std::fill(pitchFftData.begin() + fftSize, pitchFftData.end(), 0.0f);

                pitchWindow.multiplyWithWindowingTable(pitchFftData.data(), fftSize);
                pitchFft.performRealOnlyForwardTransform(pitchFftData.data());

                int maxBin = 1;
                float maxMag = 0.0f;
                const int maxIndex = fftSize / 2 - 1;
                for (int bin = 1; bin <= maxIndex; ++bin)
                {
                    const float real = pitchFftData[bin * 2];
                    const float imag = pitchFftData[bin * 2 + 1];
                    const float mag = real * real + imag * imag;
                    if (mag > maxMag)
                    {
                        maxMag = mag;
                        maxBin = bin;
                    }
                }

                double binOffset = 0.0;
                if (maxBin > 1 && maxBin < maxIndex)
                {
                    const float realM1 = pitchFftData[(maxBin - 1) * 2];
                    const float imagM1 = pitchFftData[(maxBin - 1) * 2 + 1];
                    const float real0 = pitchFftData[maxBin * 2];
                    const float imag0 = pitchFftData[maxBin * 2 + 1];
                    const float realP1 = pitchFftData[(maxBin + 1) * 2];
                    const float imagP1 = pitchFftData[(maxBin + 1) * 2 + 1];

                    const float magM1 = realM1 * realM1 + imagM1 * imagM1;
                    const float mag0 = real0 * real0 + imag0 * imag0;
                    const float magP1 = realP1 * realP1 + imagP1 * imagP1;

                    const float logM1 = std::log(magM1 + 1.0e-12f);
                    const float log0 = std::log(mag0 + 1.0e-12f);
                    const float logP1 = std::log(magP1 + 1.0e-12f);
                    const float denom = (logM1 - 2.0f * log0 + logP1);
                    if (std::abs(denom) > 1.0e-9f)
                        binOffset = 0.5 * (logM1 - logP1) / denom;
                }

                const double freq = (static_cast<double>(maxBin) + binOffset) * currentSampleRate
                    / static_cast<double>(fftSize);

                if (freq > 20.0 && freq < 2000.0)
                {
                    const double semitones = 12.0 * std::log2(freq / 440.0);
                    const double nearest = std::round(semitones);
                    const double detectedPitch = freq * std::pow(2.0, -nearest / 12.0);

                    const float clamped = juce::jlimit(20.0f, 2000.0f, static_cast<float>(detectedPitch));
                    smoothedInputPitch = smoothedInputPitch * 0.8f + clamped * 0.2f;

                    const double nowSeconds = processedSamples / currentSampleRate;
                    pitchHistory[static_cast<size_t>(pitchHistoryIndex)] = { nowSeconds, smoothedInputPitch };
                    pitchHistoryIndex = (pitchHistoryIndex + 1) % static_cast<int>(pitchHistory.size());

                    const double windowStart = nowSeconds - 20.0;
                    std::array<float, 512> temp{};
                    int count = 0;
                    for (const auto& entry : pitchHistory)
                    {
                        if (entry.timeSeconds >= windowStart && entry.timeSeconds > 0.0)
                            temp[static_cast<size_t>(count++)] = entry.pitch;
                    }

                    if (count > 0)
                    {
                        std::sort(temp.begin(), temp.begin() + count);
                        const float median = temp[static_cast<size_t>(count / 2)];
                        detectedInputPitch.store(median, std::memory_order_release);
                    }
                }

                pitchFifoIndex = 0;
            }
        }
    }

    availableBefore = ring.available();
    bufferEmpty = availableBefore <= 1.0;
    const double maxAvailable = static_cast<double>(juce::jmax(0, ring.capacity - 2));
    const double ratioCandidate = juce::jlimit(0.01, 4.0, static_cast<double>(desiredRate / currentSampleRate));
    const double consumed = ratioCandidate * static_cast<double>(numSamples);
    const double availableAfterRead = availableBefore - consumed;
    const bool bufferWillUnderflow = availableAfterRead < 1.0;
    const bool bufferWillOverflow = shouldPushInput && (availableAfterRead + numSamples) >= maxAvailable;
    bufferFull = availableBefore >= maxAvailable || bufferWillOverflow;

    const double pauseThresholdSeconds = juce::jmax(0.0, static_cast<double>(maxBufferSeconds) - 1.0);
    const bool bufferNearFull = bufferSeconds >= pauseThresholdSeconds || bufferFull;

    if (!bufferPause)
    {
        bufferPauseActive = false;
    }
    else if (bufferNearFull && !bufferPauseActive)
    {
        bufferPauseActive = true;
        mediaResumePending = false;
        mediaResumeUntilSeconds = 0.0;
        requestMediaPause();
    }
    else if (bufferPauseActive && bufferSeconds <= 1.0)
    {
        bufferPauseActive = false;
        mediaResumePending = true;
        mediaResumeUntilSeconds = nowSeconds + 2.0;
        requestMediaPlay();
    }

    double effectiveRate = desiredRate;
    double ratio = ratioCandidate;

    if (bufferFull || bufferWillUnderflow || (desiredRate > currentSampleRate && bufferEmpty))
    {
        effectiveRate = currentSampleRate;
        ratio = 1.0;
    }

    if (controlMode == 1)
    {
        const float desiredFloat = static_cast<float>(desiredRate);
        if (std::abs(desiredFloat - targetRate) > 0.5f)
        {
            pendingTargetRate.store(desiredFloat, std::memory_order_release);
            if (!pendingTargetUpdate.exchange(true))
                triggerAsyncUpdate();
        }
    }
    else if (controlMode == 0)
    {
        pendingTargetUpdate.store(false, std::memory_order_release);
    }

    if (controlMode == 0)
    {
        const double ratioValue = desiredRate / currentSampleRate;
        const float desiredOutput = static_cast<float>(inputPitch * ratioValue);
        const float clampedOutput = juce::jlimit(20.0f, 2000.0f, desiredOutput);
        if (std::abs(clampedOutput - outputPitch) > 0.1f)
        {
            pendingOutputPitch.store(clampedOutput, std::memory_order_release);
            if (!pendingOutputPitchUpdate.exchange(true))
                triggerAsyncUpdate();
        }
    }

    auto* const* outputs = buffer.getArrayOfWritePointers();

    double readPos = ring.readPos;
    double remaining = ring.available();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (remaining < 1.0)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                outputs[ch][sample] = 0.0f;

            continue;
        }

        for (int ch = 0; ch < numChannels; ++ch)
            outputs[ch][sample] = ring.readInterpolated(ch, readPos, remaining);

        readPos += ratio;
        remaining -= ratio;
    }

    processEq(buffer, numChannels, numSamples);
    pushSpectrogramSamples(buffer, numChannels, numSamples);

    if (std::abs(outputGain - 1.0f) > 0.000001f)
        buffer.applyGain(outputGain);

    float outMin = std::numeric_limits<float>::max();
    float outMax = std::numeric_limits<float>::lowest();
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto* readPtr = buffer.getReadPointer(ch);
        for (int sample = 0; sample < numSamples; ++sample)
        {
            const float value = readPtr[sample];
            outMin = juce::jmin(outMin, value);
            outMax = juce::jmax(outMax, value);
        }
    }

    ring.readPos = juce::jmin(readPos, static_cast<double>(ring.totalWritten));

    if (shouldPushInput)
        ring.push(inputScratch);

    if (controlMode == 1)
    {
        const int fftSize = pitchFft.getSize();
        for (int sample = 0; sample < numSamples; ++sample)
        {
            float mono = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                mono += buffer.getSample(ch, sample);
            mono /= static_cast<float>(numChannels);

            outputPitchFifo[static_cast<size_t>(outputPitchFifoIndex++)] = mono;
            if (outputPitchFifoIndex >= fftSize)
            {
                std::copy(outputPitchFifo.begin(), outputPitchFifo.end(), outputPitchFftData.begin());
                std::fill(outputPitchFftData.begin() + fftSize, outputPitchFftData.end(), 0.0f);

                pitchWindow.multiplyWithWindowingTable(outputPitchFftData.data(), fftSize);
                pitchFft.performRealOnlyForwardTransform(outputPitchFftData.data());

                int maxBin = 1;
                float maxMag = 0.0f;
                const int maxIndex = fftSize / 2 - 1;
                for (int bin = 1; bin <= maxIndex; ++bin)
                {
                    const float real = outputPitchFftData[bin * 2];
                    const float imag = outputPitchFftData[bin * 2 + 1];
                    const float mag = real * real + imag * imag;
                    if (mag > maxMag)
                    {
                        maxMag = mag;
                        maxBin = bin;
                    }
                }

                double binOffset = 0.0;
                if (maxBin > 1 && maxBin < maxIndex)
                {
                    const float realM1 = outputPitchFftData[(maxBin - 1) * 2];
                    const float imagM1 = outputPitchFftData[(maxBin - 1) * 2 + 1];
                    const float real0 = outputPitchFftData[maxBin * 2];
                    const float imag0 = outputPitchFftData[maxBin * 2 + 1];
                    const float realP1 = outputPitchFftData[(maxBin + 1) * 2];
                    const float imagP1 = outputPitchFftData[(maxBin + 1) * 2 + 1];

                    const float magM1 = realM1 * realM1 + imagM1 * imagM1;
                    const float mag0 = real0 * real0 + imag0 * imag0;
                    const float magP1 = realP1 * realP1 + imagP1 * imagP1;

                    const float logM1 = std::log(magM1 + 1.0e-12f);
                    const float log0 = std::log(mag0 + 1.0e-12f);
                    const float logP1 = std::log(magP1 + 1.0e-12f);
                    const float denom = (logM1 - 2.0f * log0 + logP1);
                    if (std::abs(denom) > 1.0e-9f)
                        binOffset = 0.5 * (logM1 - logP1) / denom;
                }

                const double freq = (static_cast<double>(maxBin) + binOffset) * currentSampleRate
                    / static_cast<double>(fftSize);

                if (freq > 20.0 && freq < 2000.0)
                {
                    const double basePitch = juce::jmax(1.0, static_cast<double>(outputPitch));
                    const double semitones = 12.0 * std::log2(freq / basePitch);
                    const double nearest = std::round(semitones);
                    const double detectedPitch = freq * std::pow(2.0, -nearest / 12.0);

                    const float clamped = juce::jlimit(20.0f, 2000.0f, static_cast<float>(detectedPitch));
                    smoothedOutputPitch = smoothedOutputPitch * 0.8f + clamped * 0.2f;

                    const double nowSeconds = processedSamples / currentSampleRate;
                    outputPitchHistory[static_cast<size_t>(outputPitchHistoryIndex)] = { nowSeconds, smoothedOutputPitch };
                    outputPitchHistoryIndex = (outputPitchHistoryIndex + 1) % static_cast<int>(outputPitchHistory.size());

                    const double windowStart = nowSeconds - 20.0;
                    std::array<float, 512> temp{};
                    int count = 0;
                    for (const auto& entry : outputPitchHistory)
                    {
                        if (entry.timeSeconds >= windowStart && entry.timeSeconds > 0.0)
                            temp[static_cast<size_t>(count++)] = entry.pitch;
                    }

                    if (count > 0)
                    {
                        std::sort(temp.begin(), temp.begin() + count);
                        const float median = temp[static_cast<size_t>(count / 2)];
                        detectedOutputPitch.store(median, std::memory_order_release);
                    }
                }

                outputPitchFifoIndex = 0;
            }
        }
    }

    processedSamples += numSamples;

    VisPoint point;
    point.inMin = (inMin == std::numeric_limits<float>::max()) ? 0.0f : inMin;
    point.inMax = (inMax == std::numeric_limits<float>::lowest()) ? 0.0f : inMax;
    point.outMin = (outMin == std::numeric_limits<float>::max()) ? 0.0f : outMin;
    point.outMax = (outMax == std::numeric_limits<float>::lowest()) ? 0.0f : outMax;
    point.bufferSeconds = static_cast<float>(ring.available() / currentSampleRate);
    point.blockSeconds = static_cast<float>(numSamples / currentSampleRate);
    point.silent = isSilent;
    history.push(point);

    snapshotTotalWritten.store(ring.totalWritten, std::memory_order_release);
    snapshotReadPos.store(ring.readPos, std::memory_order_release);
    snapshotCapacity.store(ring.capacity, std::memory_order_release);
    snapshotChannels.store(ring.channels, std::memory_order_release);
    snapshotSampleRate.store(currentSampleRate, std::memory_order_release);

}

bool TranssamplerAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* TranssamplerAudioProcessor::createEditor()
{
    return new TranssamplerAudioProcessorEditor(*this);
}

void TranssamplerAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty("schemaVersion", kStateSchemaVersion, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void TranssamplerAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    hostStateHasValues = false;
    if (auto xmlState = getXmlFromBinary(data, sizeInBytes))
    {
        hasHostState = true;
        for (auto* child : xmlState->getChildIterator())
        {
            if (child->hasAttribute("value"))
            {
                hostStateHasValues = true;
                break;
            }
        }
        suppressSave = !hostStateHasValues;
        apvts.replaceState(migrateLoadedState(juce::ValueTree::fromXml(*xmlState)));
    }
    else
    {
        hasHostState = false;
        hostStateHasValues = false;
        suppressSave = true;
    }
}

void TranssamplerAudioProcessor::valueTreePropertyChanged(juce::ValueTree& treeWhosePropertyHasChanged,
    const juce::Identifier&)
{
    if (treeWhosePropertyHasChanged == apvts.state)
    {
        if (suppressSave)
            return;
        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        {
            saveStateToFile();
        }
        else
        {
            pendingSave.store(true, std::memory_order_release);
            triggerAsyncUpdate();
        }
    }
}

void TranssamplerAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue)
{
    if (parameterID == "mediaPauseEnabled")
        setMediaPauseEnabled(newValue > 0.5f);
    if (parameterID == "bufferPauseEnabled")
        setBufferPauseEnabled(newValue > 0.5f);
    if (suppressSave)
        return;
    logMessage("parameterChanged()");
    pendingSave.store(true, std::memory_order_release);
    triggerAsyncUpdate();
}

void TranssamplerAudioProcessor::saveStateToFile()
{
    logMessage("saveStateToFile()");
    auto state = apvts.copyState();
    state.setProperty("schemaVersion", kStateSchemaVersion, nullptr);
    if (auto xml = state.createXml())
    {
        const auto folder = configFile.getParentDirectory();
        if (!folder.exists())
        {
            const bool created = folder.createDirectory();
            logMessage("createDirectory: " + juce::String(created ? "true" : "false"));
        }
        const bool wrote = xml->writeTo(configFile);
        logMessage("writeTo: " + juce::String(wrote ? "true" : "false") + " path=" + configFile.getFullPathName());
    }
    else
    {
        logMessage("createXml failed");
    }
}

void TranssamplerAudioProcessor::loadStateFromFile()
{
    logMessage("loadStateFromFile()");
    if (!configFile.existsAsFile())
    {
        logMessage("config missing: " + configFile.getFullPathName());
        return;
    }

    if (auto xml = juce::XmlDocument::parse(configFile))
    {
        apvts.replaceState(migrateLoadedState(juce::ValueTree::fromXml(*xml)));
    }
    else
        logMessage("parse failed: " + configFile.getFullPathName());
}

void TranssamplerAudioProcessor::handleAsyncUpdate()
{
    if (pendingTargetUpdate.exchange(false))
    {
        if (auto* param = apvts.getParameter("targetRate"))
        {
            const float value = pendingTargetRate.load(std::memory_order_acquire);
            param->setValueNotifyingHost(param->convertTo0to1(value));
        }
    }

    if (pendingOutputPitchUpdate.exchange(false))
    {
        if (auto* param = apvts.getParameter("outputPitch"))
        {
            const float value = pendingOutputPitch.load(std::memory_order_acquire);
            param->setValueNotifyingHost(param->convertTo0to1(value));
        }
    }


    if (pendingSave.exchange(false))
        saveStateToFile();
}

void TranssamplerAudioProcessor::flushBuffer() noexcept
{
    pendingBufferFlush.store(true, std::memory_order_release);
}

float TranssamplerAudioProcessor::getEqBandDefaultFrequency(int band) noexcept
{
    const int index = juce::jlimit(0, eqBandCount - 1, band);
    if (index < defaultEqBandCount)
        return kEqBandFrequencies[static_cast<size_t>(index)];

    const float normalised = static_cast<float>(index)
        / static_cast<float>(juce::jmax(1, eqBandCount - 1));
    const float minLog = std::log(eqMinFrequencyHz);
    const float maxLog = std::log(eqMaxFrequencyHz);
    return std::exp(minLog + (maxLog - minLog) * normalised);
}

juce::String TranssamplerAudioProcessor::getEqBandDefaultLabel(int band)
{
    const int index = juce::jlimit(0, eqBandCount - 1, band);
    if (index < defaultEqBandCount)
        return kEqBandLabels[static_cast<size_t>(index)];

    return formatFrequency(getEqBandDefaultFrequency(index));
}

juce::String TranssamplerAudioProcessor::getEqBandGainParameterID(int band)
{
    const int index = juce::jlimit(0, eqBandCount - 1, band);
    return kEqBandGainParameterIDs[static_cast<size_t>(index)];
}

juce::String TranssamplerAudioProcessor::getEqBandFrequencyParameterID(int band)
{
    const int index = juce::jlimit(0, eqBandCount - 1, band);
    return kEqBandFrequencyParameterIDs[static_cast<size_t>(index)];
}

juce::String TranssamplerAudioProcessor::getEqBandEnabledParameterID(int band)
{
    const int index = juce::jlimit(0, eqBandCount - 1, band);
    return kEqBandEnabledParameterIDs[static_cast<size_t>(index)];
}

juce::String TranssamplerAudioProcessor::formatFrequency(float frequencyHz)
{
    if (frequencyHz >= 1000.0f)
        return juce::String(frequencyHz / 1000.0f, frequencyHz >= 10000.0f ? 0 : 1) + "k";

    return juce::String(static_cast<int>(std::round(frequencyHz)));
}

void TranssamplerAudioProcessor::prepareEq(int numChannels, double sampleRate)
{
    eqPreparedChannels = juce::jmax(0, numChannels);
    currentSampleRate = sampleRate;

    for (auto& band : eqBands)
        band.prepare(eqPreparedChannels);

    lastEqGainsDb.fill(std::numeric_limits<float>::quiet_NaN());
    lastEqFrequenciesHz.fill(std::numeric_limits<float>::quiet_NaN());
    eqCoefficientSampleRate = 0.0;
    eqActive = false;
    updateEqFilters();
}

void TranssamplerAudioProcessor::resetEqFilters() noexcept
{
    for (auto& band : eqBands)
        band.reset();
}

void TranssamplerAudioProcessor::updateEqFilters()
{
    if (currentSampleRate <= 0.0)
        return;

    const bool sampleRateChanged = std::abs(eqCoefficientSampleRate - currentSampleRate) > 0.001;
    bool nextEqActive = false;

    for (int band = 0; band < eqBandCount; ++band)
    {
        bool enabled = band < defaultEqBandCount;
        if (auto* value = apvts.getRawParameterValue(getEqBandEnabledParameterID(band)))
            enabled = value->load() > 0.5f;

        float gainDb = 0.0f;
        if (enabled)
            if (auto* value = apvts.getRawParameterValue(getEqBandGainParameterID(band)))
                gainDb = value->load();

        float frequencyHz = getEqBandDefaultFrequency(band);
        if (auto* value = apvts.getRawParameterValue(getEqBandFrequencyParameterID(band)))
            frequencyHz = value->load();

        if (!std::isfinite(gainDb))
            gainDb = 0.0f;
        if (!std::isfinite(frequencyHz))
            frequencyHz = getEqBandDefaultFrequency(band);

        gainDb = juce::jlimit(eqMinGainDb, eqMaxGainDb, gainDb);
        const float nyquist = static_cast<float>(currentSampleRate * 0.5);
        frequencyHz = juce::jlimit(eqMinFrequencyHz, juce::jmin(eqMaxFrequencyHz, nyquist * 0.9f), frequencyHz);
        nextEqActive = nextEqActive || (enabled && std::abs(gainDb) > 0.001f);

        const auto index = static_cast<size_t>(band);
        if (sampleRateChanged
            || std::abs(gainDb - lastEqGainsDb[index]) > 0.001f
            || std::abs(frequencyHz - lastEqFrequenciesHz[index]) > 0.001f)
        {
            eqBands[index].update(currentSampleRate, frequencyHz, gainDb);
            lastEqGainsDb[index] = gainDb;
            lastEqFrequenciesHz[index] = frequencyHz;
        }
    }

    eqCoefficientSampleRate = currentSampleRate;

    if (!nextEqActive && eqActive)
        resetEqFilters();

    eqActive = nextEqActive;
}

void TranssamplerAudioProcessor::processEq(juce::AudioBuffer<float>& buffer, int numChannels, int numSamples)
{
    updateEqFilters();

    if (!eqActive)
        return;

    const int channels = juce::jmin(numChannels, eqPreparedChannels);
    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            float value = buffer.getSample(ch, sample);
            for (auto& band : eqBands)
                value = band.processSample(ch, value);
            buffer.setSample(ch, sample, value);
        }
    }
}

void TranssamplerAudioProcessor::pushSpectrogramSamples(const juce::AudioBuffer<float>& buffer,
    int numChannels, int numSamples)
{
    const int fftSize = spectrogramFft.getSize();
    const int hopSize = juce::jmax(1, fftSize / 6);
    if (fftSize <= 0 || spectrogramFifo.size() < static_cast<size_t>(fftSize)
        || spectrogramFftData.size() < static_cast<size_t>(fftSize * 2)
        || currentSampleRate <= 0.0 || numChannels <= 0)
    {
        return;
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float mono = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
            mono += buffer.getSample(ch, sample);
        mono /= static_cast<float>(numChannels);

        spectrogramFifo[static_cast<size_t>(spectrogramFifoIndex++)] = mono;
        if (spectrogramFifoIndex < fftSize)
            continue;

        std::copy(spectrogramFifo.begin(), spectrogramFifo.end(), spectrogramFftData.begin());
        std::fill(spectrogramFftData.begin() + fftSize, spectrogramFftData.end(), 0.0f);

        spectrogramWindow.multiplyWithWindowingTable(spectrogramFftData.data(), fftSize);
        spectrogramFft.performRealOnlyForwardTransform(spectrogramFftData.data());

        SpectrogramFrame frame;
        const float nyquist = static_cast<float>(currentSampleRate * 0.5);
        const float maxFrequency = juce::jmin(eqMaxFrequencyHz, nyquist * 0.95f);
        const float minLog = std::log(eqMinFrequencyHz);
        const float maxLog = std::log(juce::jmax(eqMinFrequencyHz + 1.0f, maxFrequency));
        const int maxBin = juce::jmax(1, fftSize / 2 - 1);
        std::array<float, spectrogramBinCount> rawMagnitudes{};
        std::array<float, spectrogramFftSize / 2 + 2> fftPowers{};
        std::array<float, spectrogramFftSize / 2 + 2> smoothedFftPowers{};

        for (int fftBin = 1; fftBin <= maxBin; ++fftBin)
        {
            const float real = spectrogramFftData[static_cast<size_t>(fftBin * 2)];
            const float imag = spectrogramFftData[static_cast<size_t>(fftBin * 2 + 1)];
            fftPowers[static_cast<size_t>(fftBin)] = real * real + imag * imag;
        }

        for (int fftBin = 1; fftBin <= maxBin; ++fftBin)
        {
            const float left = fftPowers[static_cast<size_t>(juce::jmax(1, fftBin - 1))];
            const float centre = fftPowers[static_cast<size_t>(fftBin)];
            const float right = fftPowers[static_cast<size_t>(juce::jmin(maxBin, fftBin + 1))];
            smoothedFftPowers[static_cast<size_t>(fftBin)] = centre * 0.56f + (left + right) * 0.22f;
        }

        for (int bin = 0; bin < spectrogramBinCount; ++bin)
        {
            const float binStartNorm = static_cast<float>(bin) / static_cast<float>(spectrogramBinCount);
            const float binEndNorm = static_cast<float>(bin + 1) / static_cast<float>(spectrogramBinCount);
            const float binCentreNorm = (static_cast<float>(bin) + 0.5f)
                / static_cast<float>(spectrogramBinCount);
            const float startFrequency = std::exp(minLog + (maxLog - minLog) * binStartNorm);
            const float endFrequency = std::exp(minLog + (maxLog - minLog) * binEndNorm);
            const float centreFrequency = std::exp(minLog + (maxLog - minLog) * binCentreNorm);
            const float centreBin = juce::jlimit(1.0f, static_cast<float>(maxBin),
                centreFrequency * static_cast<float>(fftSize) / static_cast<float>(currentSampleRate));
            const float bandwidthBins = juce::jmax(1.0f,
                (endFrequency - startFrequency) * static_cast<float>(fftSize)
                    / static_cast<float>(currentSampleRate));
            const float sigma = juce::jlimit(0.8f, 7.0f, bandwidthBins * 0.55f);
            const int radius = juce::jlimit(2, 18, static_cast<int>(std::ceil(sigma * 2.5f)));
            const int firstBin = juce::jlimit(1, maxBin, static_cast<int>(std::floor(centreBin)) - radius);
            const int lastBin = juce::jlimit(1, maxBin, static_cast<int>(std::ceil(centreBin)) + radius);

            float weightedPower = 0.0f;
            float totalWeight = 0.0f;
            for (int fftBin = firstBin; fftBin <= lastBin; ++fftBin)
            {
                const float distance = (static_cast<float>(fftBin) - centreBin) / sigma;
                const float weight = std::exp(-0.5f * distance * distance);
                weightedPower += smoothedFftPowers[static_cast<size_t>(fftBin)] * weight;
                totalWeight += weight;
            }

            const float magnitude = std::sqrt(weightedPower / juce::jmax(0.001f, totalWeight));
            const float db = juce::Decibels::gainToDecibels(magnitude / static_cast<float>(fftSize), -100.0f);
            const float normalised = juce::jlimit(0.0f, 1.0f, (db + 90.0f) / 72.0f);
            rawMagnitudes[static_cast<size_t>(bin)] = normalised;
        }

        for (int bin = 0; bin < spectrogramBinCount; ++bin)
        {
            const float left2 = rawMagnitudes[static_cast<size_t>(juce::jmax(0, bin - 2))];
            const float left = rawMagnitudes[static_cast<size_t>(juce::jmax(0, bin - 1))];
            const float centre = rawMagnitudes[static_cast<size_t>(bin)];
            const float right = rawMagnitudes[static_cast<size_t>(juce::jmin(spectrogramBinCount - 1, bin + 1))];
            const float right2 = rawMagnitudes[static_cast<size_t>(juce::jmin(spectrogramBinCount - 1, bin + 2))];
            const float spatiallySmoothed = centre * 0.50f + (left + right) * 0.18f + (left2 + right2) * 0.07f;
            auto& smoothed = smoothedSpectrogramBins[static_cast<size_t>(bin)];
            smoothed = smoothed * 0.30f + spatiallySmoothed * 0.70f;
            frame.magnitudes[static_cast<size_t>(bin)] = smoothed;
        }

        spectrogramHistory.push(frame);
        std::move(spectrogramFifo.begin() + hopSize, spectrogramFifo.begin() + fftSize,
            spectrogramFifo.begin());
        spectrogramFifoIndex = fftSize - hopSize;
    }
}

juce::ValueTree TranssamplerAudioProcessor::migrateLoadedState(juce::ValueTree state)
{
    const int schemaVersion = static_cast<int>(state.getProperty("schemaVersion", 0));
    if (schemaVersion >= kStateSchemaVersion)
    {
        targetRateNeedsInputInitialisation.store(false, std::memory_order_release);
        return state;
    }

    auto migrated = apvts.copyState();
    for (const auto& legacyChild : state)
    {
        const auto parameterId = legacyChild.getProperty("id").toString();
        if (schemaVersion < 1
            && (parameterId == "targetRate"
                || parameterId == "mediaPauseEnabled"
                || parameterId == "bufferPauseEnabled"))
        {
            continue;
        }

        auto migratedChild = migrated.getChildWithProperty("id", parameterId);
        if (migratedChild.isValid())
            migratedChild.setProperty("value", legacyChild.getProperty("value"), nullptr);
    }

    migrated.setProperty("schemaVersion", kStateSchemaVersion, nullptr);
    targetRateNeedsInputInitialisation.store(schemaVersion < 1, std::memory_order_release);
    return migrated;
}

void TranssamplerAudioProcessor::initialiseTargetRateFromInputIfNeeded()
{
    if (!targetRateNeedsInputInitialisation.exchange(false, std::memory_order_acq_rel))
        return;

    const float inputRate = juce::jlimit(
        kMinTargetRate, kMaxTargetRate, static_cast<float>(currentSampleRate));
    pendingTargetRate.store(inputRate, std::memory_order_release);
    if (!pendingTargetUpdate.exchange(true, std::memory_order_acq_rel))
        triggerAsyncUpdate();
}

void TranssamplerAudioProcessor::setMediaPauseEnabled(bool enabled)
{
    mediaPauseEnabled.store(enabled, std::memory_order_release);
#if JUCE_WINDOWS || JUCE_MAC
    if (mediaWatcher)
        mediaWatcher->setEnabled(enabled);
#else
    juce::ignoreUnused(enabled);
#endif
}

void TranssamplerAudioProcessor::setBufferPauseEnabled(bool enabled)
{
    bufferPauseEnabled.store(enabled, std::memory_order_release);
    if (!enabled)
        bufferPauseActive = false;
}

void TranssamplerAudioProcessor::requestMediaPause()
{
#if JUCE_WINDOWS || JUCE_MAC
    if (mediaWatcher)
        mediaWatcher->requestPause();
#endif
}

void TranssamplerAudioProcessor::requestMediaPlay()
{
#if JUCE_WINDOWS || JUCE_MAC
    if (mediaWatcher)
        mediaWatcher->requestPlay();
#endif
}

void TranssamplerAudioProcessor::logMessage(const juce::String& message) const
{
    const auto logFile = configFile.getParentDirectory().getChildFile("transsampler.log");
    const auto line = juce::Time::getCurrentTime().toString(true, true)
        + " " + message + "\n";
    logFile.appendText(line);
}

void TranssamplerAudioProcessor::getVisualizationSnapshot(std::vector<VisPoint>& dest, int maxPoints) const
{
    const int writeCounter = history.getWriteCounter();
    const int count = juce::jmin(maxPoints, VisualHistory::capacity);

    dest.resize(static_cast<size_t>(count));

    const int startIndex = writeCounter - count;
    for (int i = 0; i < count; ++i)
    {
        const int index = (startIndex + i) & (VisualHistory::capacity - 1);
        dest[static_cast<size_t>(i)] = history.points[static_cast<size_t>(index)];
    }
}

void TranssamplerAudioProcessor::getBufferSnapshot(std::vector<BufferPoint>& dest, int maxPoints) const
{
    const int capacity = snapshotCapacity.load(std::memory_order_acquire);
    const int channels = snapshotChannels.load(std::memory_order_acquire);
    const int64_t totalWritten = snapshotTotalWritten.load(std::memory_order_acquire);
    const double readPos = snapshotReadPos.load(std::memory_order_acquire);

    const double available = static_cast<double>(totalWritten) - readPos;
    if (capacity <= 0 || channels <= 0 || available <= 1.0)
    {
        dest.clear();
        return;
    }

    const int count = juce::jmin(maxPoints, 256);
    dest.resize(static_cast<size_t>(count));

    const double samplesPerPoint = juce::jmax(1.0, available / static_cast<double>(count));
    const int sampleStep = juce::jmax(1, static_cast<int>(samplesPerPoint / 8.0));

    for (int i = 0; i < count; ++i)
    {
        const double segmentStart = readPos + samplesPerPoint * static_cast<double>(i);
        const double segmentEnd = readPos + samplesPerPoint * static_cast<double>(i + 1);

        const int64_t startIndex = static_cast<int64_t>(segmentStart);
        const int64_t endIndex = static_cast<int64_t>(segmentEnd);

        float minValue = 1.0f;
        float maxValue = -1.0f;

        for (int64_t idx = startIndex; idx <= endIndex; idx += sampleStep)
        {
            float mixed = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
            {
                const int index = static_cast<int>(idx % capacity);
                const int safeIndex = index < 0 ? index + capacity : index;
                mixed += ring.data[static_cast<size_t>(ch)][static_cast<size_t>(safeIndex)];
            }
            mixed /= static_cast<float>(channels);
            minValue = juce::jmin(minValue, mixed);
            maxValue = juce::jmax(maxValue, mixed);
        }

        dest[static_cast<size_t>(i)].min = minValue;
        dest[static_cast<size_t>(i)].max = maxValue;
    }
}

void TranssamplerAudioProcessor::getSpectrogramSnapshot(std::vector<SpectrogramFrame>& dest, int maxFrames) const
{
    const int writeCounter = spectrogramHistory.getWriteCounter();
    const int count = juce::jmin(maxFrames, SpectrogramHistory::capacity);

    dest.resize(static_cast<size_t>(count));

    const int startIndex = writeCounter - count;
    for (int i = 0; i < count; ++i)
    {
        const int index = (startIndex + i) % SpectrogramHistory::capacity;
        const int safeIndex = index < 0 ? index + SpectrogramHistory::capacity : index;
        dest[static_cast<size_t>(i)] = spectrogramHistory.frames[static_cast<size_t>(safeIndex)];
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout TranssamplerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto range = juce::NormalisableRange<float>(8000.0f, 384000.0f, 1.0f, 0.5f);
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        "targetRate",
        "Output Sample Rate",
        range,
        48000.0f));

    auto bufferRange = juce::NormalisableRange<float>(5.0f, 300.0f, 1.0f, 0.5f);
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        "maxBufferSeconds",
        "Max Buffer (s)",
        bufferRange,
        30.0f));

    layout.add(std::make_unique<juce::AudioParameterChoice>(
        "controlMode",
        "Control Mode",
        juce::StringArray { "Sample Rate", "Pitch Ratio" },
        0));

    auto pitchRange = juce::NormalisableRange<float>(20.0f, 2000.0f, 0.1f, 0.5f);
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        "inputPitch",
        "Input Pitch (Hz)",
        pitchRange,
        440.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        "outputPitch",
        "Output Pitch (Hz)",
        pitchRange,
        440.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        "outputGainDb",
        "Output Volume (dB)",
        juce::NormalisableRange<float>(-60.0f, 12.0f, 0.1f),
        0.0f));

    const auto eqAttributes = juce::AudioParameterFloatAttributes()
        .withLabel("dB")
        .withStringFromValueFunction([](float value, int)
        {
            return juce::String(value, 1) + " dB";
        });
    const auto eqRange = juce::NormalisableRange<float>(eqMinGainDb, eqMaxGainDb, 0.1f);
    const auto frequencyAttributes = juce::AudioParameterFloatAttributes()
        .withLabel("Hz")
        .withStringFromValueFunction([](float value, int)
        {
            return TranssamplerAudioProcessor::formatFrequency(value) + "Hz";
        });
    const auto frequencyRange = juce::NormalisableRange<float>(eqMinFrequencyHz, eqMaxFrequencyHz, 0.1f, 0.25f);
    for (int band = 0; band < eqBandCount; ++band)
    {
        const juce::String bandName = "EQ " + juce::String(band + 1);
        layout.add(std::make_unique<juce::AudioParameterBool>(
            getEqBandEnabledParameterID(band),
            bandName + " Enabled",
            band < defaultEqBandCount));

        layout.add(std::make_unique<juce::AudioParameterFloat>(
            getEqBandFrequencyParameterID(band),
            bandName + " Frequency",
            frequencyRange,
            getEqBandDefaultFrequency(band),
            frequencyAttributes));

        layout.add(std::make_unique<juce::AudioParameterFloat>(
            getEqBandGainParameterID(band),
            bandName + " Gain",
            eqRange,
            0.0f,
            eqAttributes));
    }

    layout.add(std::make_unique<juce::AudioParameterBool>(
        "mediaPauseEnabled",
        "Pause on New Track",
        true));

    layout.add(std::make_unique<juce::AudioParameterBool>(
        "bufferPauseEnabled",
        "Pause When Buffer Full",
        true));

    return layout;
}

void TranssamplerAudioProcessor::RingBuffer::prepare(int numChannels, int capacitySamples)
{
    channels = numChannels;
    capacity = juce::jmax(kMinCapacitySamples, capacitySamples);
    data.resize(channels);

    for (auto& channel : data)
        channel.assign(static_cast<size_t>(capacity), 0.0f);

    reset();
}

void TranssamplerAudioProcessor::RingBuffer::reset()
{
    totalWritten = 0;
    readPos = 0.0;

    for (auto& channel : data)
        std::fill(channel.begin(), channel.end(), 0.0f);
}

void TranssamplerAudioProcessor::RingBuffer::push(const juce::AudioBuffer<float>& input)
{
    const int numChannels = juce::jmin(static_cast<int>(data.size()), input.getNumChannels());
    const int numSamples = input.getNumSamples();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const int index = static_cast<int>(totalWritten % capacity);

        for (int ch = 0; ch < numChannels; ++ch)
            data[static_cast<size_t>(ch)][static_cast<size_t>(index)] = input.getSample(ch, sample);

        ++totalWritten;

        const double available = static_cast<double>(totalWritten) - readPos;
        const double maxAvailable = static_cast<double>(capacity - 2);

        if (available > maxAvailable)
            readPos = static_cast<double>(totalWritten) - maxAvailable;
    }
}

float TranssamplerAudioProcessor::RingBuffer::readInterpolated(int channel, double readPosition, double available) const
{
    if (available < 1.0 || capacity == 0)
        return 0.0f;

    const int64_t baseIndex = static_cast<int64_t>(readPosition);
    const double frac = readPosition - static_cast<double>(baseIndex);

    const int indexA = static_cast<int>(baseIndex % capacity);
    const int indexB = (indexA + 1) % capacity;

    const float sampleA = data[static_cast<size_t>(channel)][static_cast<size_t>(indexA)];

    if (available < 2.0)
        return sampleA;

    const float sampleB = data[static_cast<size_t>(channel)][static_cast<size_t>(indexB)];
    return sampleA + (sampleB - sampleA) * static_cast<float>(frac);
}

void TranssamplerAudioProcessor::RingBuffer::advanceRead(double samples)
{
    readPos = juce::jmin(readPos + samples, static_cast<double>(totalWritten));
}

double TranssamplerAudioProcessor::RingBuffer::available() const
{
    return static_cast<double>(totalWritten) - readPos;
}

void TranssamplerAudioProcessor::EqBand::prepare(int numChannels)
{
    channels.resize(static_cast<size_t>(juce::jmax(0, numChannels)));
    reset();
}

void TranssamplerAudioProcessor::EqBand::reset() noexcept
{
    for (auto& channel : channels)
    {
        channel.z1 = 0.0f;
        channel.z2 = 0.0f;
    }
}

void TranssamplerAudioProcessor::EqBand::update(double sampleRate, float centreFrequency, float gainDb)
{
    if (sampleRate <= 0.0 || std::abs(gainDb) <= 0.001f)
    {
        b0 = 1.0f;
        b1 = 0.0f;
        b2 = 0.0f;
        a1 = 0.0f;
        a2 = 0.0f;
        return;
    }

    const float nyquist = static_cast<float>(sampleRate * 0.5);
    const float frequency = juce::jlimit(20.0f, nyquist * 0.9f, centreFrequency);
    const float amplitude = std::sqrt(juce::Decibels::decibelsToGain(gainDb));
    const float omega = juce::MathConstants<float>::twoPi * frequency / static_cast<float>(sampleRate);
    const float sinOmega = std::sin(omega);
    const float cosOmega = std::cos(omega);
    const float alpha = sinOmega / (2.0f * kEqQ);

    const float rawB0 = 1.0f + alpha * amplitude;
    const float rawB1 = -2.0f * cosOmega;
    const float rawB2 = 1.0f - alpha * amplitude;
    const float rawA0 = 1.0f + alpha / amplitude;
    const float rawA1 = -2.0f * cosOmega;
    const float rawA2 = 1.0f - alpha / amplitude;

    b0 = rawB0 / rawA0;
    b1 = rawB1 / rawA0;
    b2 = rawB2 / rawA0;
    a1 = rawA1 / rawA0;
    a2 = rawA2 / rawA0;
}

float TranssamplerAudioProcessor::EqBand::processSample(int channel, float input) noexcept
{
    auto& state = channels[static_cast<size_t>(channel)];
    const float output = b0 * input + state.z1;
    state.z1 = b1 * input - a1 * output + state.z2;
    state.z2 = b2 * input - a2 * output;
    return output;
}

void TranssamplerAudioProcessor::VisualHistory::push(const VisPoint& point) noexcept
{
    const int index = writeCounter.fetch_add(1, std::memory_order_relaxed) & (capacity - 1);
    points[static_cast<size_t>(index)] = point;
    std::atomic_thread_fence(std::memory_order_release);
}

int TranssamplerAudioProcessor::VisualHistory::getWriteCounter() const noexcept
{
    std::atomic_thread_fence(std::memory_order_acquire);
    return writeCounter.load(std::memory_order_relaxed);
}

void TranssamplerAudioProcessor::SpectrogramHistory::push(const SpectrogramFrame& frame) noexcept
{
    const int index = writeCounter.fetch_add(1, std::memory_order_relaxed) % capacity;
    frames[static_cast<size_t>(index)] = frame;
    std::atomic_thread_fence(std::memory_order_release);
}

int TranssamplerAudioProcessor::SpectrogramHistory::getWriteCounter() const noexcept
{
    std::atomic_thread_fence(std::memory_order_acquire);
    return writeCounter.load(std::memory_order_relaxed);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TranssamplerAudioProcessor();
}
