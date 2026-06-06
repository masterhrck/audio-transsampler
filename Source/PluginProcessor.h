#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <vector>
#include <algorithm>
#include <memory>

class TranssamplerAudioProcessorEditor;

class TranssamplerAudioProcessor : public juce::AudioProcessor,
                                   private juce::AsyncUpdater,
                                   private juce::ValueTree::Listener,
                                   private juce::AudioProcessorValueTreeState::Listener
{
public:
    TranssamplerAudioProcessor();
    ~TranssamplerAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;

    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    struct VisPoint
    {
        float inMin = 0.0f;
        float inMax = 0.0f;
        float outMin = 0.0f;
        float outMax = 0.0f;
        float bufferSeconds = 0.0f;
        float blockSeconds = 0.0f;
        bool silent = false;
    };

    struct BufferPoint
    {
        float min = 0.0f;
        float max = 0.0f;
    };

    static constexpr int spectrogramBinCount = 1024;
    struct SpectrogramFrame
    {
        std::array<float, spectrogramBinCount> magnitudes{};
    };

    void getVisualizationSnapshot(std::vector<VisPoint>& dest, int maxPoints) const;
    void getBufferSnapshot(std::vector<BufferPoint>& dest, int maxPoints) const;
    void getSpectrogramSnapshot(std::vector<SpectrogramFrame>& dest, int maxFrames) const;
    void flushBuffer() noexcept;
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    int getMaxBufferSeconds() const noexcept { return maxBufferSeconds; }
    double getCurrentSampleRate() const noexcept { return snapshotSampleRate.load(std::memory_order_acquire); }
    float getDetectedInputPitch() const noexcept { return detectedInputPitch.load(std::memory_order_acquire); }
    float getDetectedOutputPitch() const noexcept { return detectedOutputPitch.load(std::memory_order_acquire); }
    static constexpr int eqBandCount = 24;
    static constexpr int defaultEqBandCount = 10;
    static constexpr float eqMinFrequencyHz = 20.0f;
    static constexpr float eqMaxFrequencyHz = 20000.0f;
    static constexpr float eqMinGainDb = -12.0f;
    static constexpr float eqMaxGainDb = 12.0f;
    static float getEqBandDefaultFrequency(int band) noexcept;
    static juce::String getEqBandDefaultLabel(int band);
    static juce::String getEqBandGainParameterID(int band);
    static juce::String getEqBandFrequencyParameterID(int band);
    static juce::String getEqBandEnabledParameterID(int band);
    static juce::String getEqBandParameterID(int band) { return getEqBandGainParameterID(band); }
    static juce::String formatFrequency(float frequencyHz);
    static constexpr bool supportsMediaSessionControl() noexcept
    {
       #if JUCE_WINDOWS || JUCE_MAC
        return true;
       #else
        return false;
       #endif
    }

private:
    void handleAsyncUpdate() override;
    void valueTreePropertyChanged(juce::ValueTree& treeWhosePropertyHasChanged,
        const juce::Identifier& property) override;
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void saveStateToFile();
    void loadStateFromFile();
    void logMessage(const juce::String& message) const;
    void setMediaPauseEnabled(bool enabled);
    void requestMediaPause();
    void requestMediaPlay();
    void setBufferPauseEnabled(bool enabled);
    juce::ValueTree migrateLoadedState(juce::ValueTree state);
    void initialiseTargetRateFromInputIfNeeded();
    void prepareEq(int numChannels, double sampleRate);
    void resetEqFilters() noexcept;
    void updateEqFilters();
    void processEq(juce::AudioBuffer<float>& buffer, int numChannels, int numSamples);
    void pushSpectrogramSamples(const juce::AudioBuffer<float>& buffer, int numChannels, int numSamples);

    struct RingBuffer
    {
        void prepare(int numChannels, int capacitySamples);
        void reset();
        void push(const juce::AudioBuffer<float>& input);
        float readInterpolated(int channel, double readPosition, double available) const;
        void advanceRead(double samples);
        double available() const;

        std::vector<std::vector<float>> data;
        int capacity = 0;
        int channels = 0;
        int64_t totalWritten = 0;
        double readPos = 0.0;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    struct MediaSessionWatcher;

    struct VisualHistory
    {
        static constexpr int capacity = 1024;
        std::array<VisPoint, capacity> points{};
        std::atomic<int> writeCounter{ 0 };

        void push(const VisPoint& point) noexcept;
        int getWriteCounter() const noexcept;
    };

    struct SpectrogramHistory
    {
        static constexpr int capacity = 160;
        std::array<SpectrogramFrame, capacity> frames{};
        std::atomic<int> writeCounter{ 0 };

        void push(const SpectrogramFrame& frame) noexcept;
        int getWriteCounter() const noexcept;
    };

    struct EqBand
    {
        struct ChannelState
        {
            float z1 = 0.0f;
            float z2 = 0.0f;
        };

        void prepare(int numChannels);
        void reset() noexcept;
        void update(double sampleRate, float centreFrequency, float gainDb);
        float processSample(int channel, float input) noexcept;

        std::vector<ChannelState> channels;
        float b0 = 1.0f;
        float b1 = 0.0f;
        float b2 = 0.0f;
        float a1 = 0.0f;
        float a2 = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;
    juce::File configFile;
    RingBuffer ring;
    VisualHistory history;
    SpectrogramHistory spectrogramHistory;
    std::array<EqBand, eqBandCount> eqBands;
    std::array<float, eqBandCount> lastEqGainsDb{};
    std::array<float, eqBandCount> lastEqFrequenciesHz{};
    juce::AudioBuffer<float> inputScratch;

    std::atomic<int64_t> snapshotTotalWritten{ 0 };
    std::atomic<double> snapshotReadPos{ 0.0 };
    std::atomic<int> snapshotCapacity{ 0 };
    std::atomic<int> snapshotChannels{ 0 };
    std::atomic<double> snapshotSampleRate{ 44100.0 };
    std::atomic<bool> pendingTargetUpdate{ false };
    std::atomic<float> pendingTargetRate{ 44100.0f };
    std::atomic<bool> pendingOutputPitchUpdate{ false };
    std::atomic<float> pendingOutputPitch{ 440.0f };
    std::atomic<bool> pendingBufferFlush{ false };
    std::atomic<bool> pendingSave{ false };
    std::atomic<bool> targetRateNeedsInputInitialisation{ true };
    bool hasHostState = false;
    bool loadedFromFile = false;
    bool suppressSave = true;
    bool hostStateHasValues = false;
    std::atomic<bool> mediaPauseEnabled{ true };
    std::atomic<bool> bufferPauseEnabled{ true };
    std::atomic<bool> mediaNewSong{ false };
    bool drainingForNewSong = false;
    bool mediaResumePending = false;
    double mediaResumeUntilSeconds = 0.0;
    bool bufferPauseActive = false;
    std::unique_ptr<MediaSessionWatcher> mediaWatcher;

    std::atomic<float> detectedInputPitch{ 440.0f };
    std::atomic<float> detectedOutputPitch{ 440.0f };
    float smoothedInputPitch = 440.0f;
    float smoothedOutputPitch = 440.0f;
    struct PitchSample
    {
        double timeSeconds = 0.0;
        float pitch = 0.0f;
    };
    std::array<PitchSample, 512> pitchHistory{};
    int pitchHistoryIndex = 0;
    std::array<PitchSample, 512> outputPitchHistory{};
    int outputPitchHistoryIndex = 0;
    double processedSamples = 0.0;

    juce::dsp::FFT pitchFft { 13 };
    juce::dsp::WindowingFunction<float> pitchWindow { 1 << 13, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> pitchFifo;
    std::vector<float> pitchFftData;
    int pitchFifoIndex = 0;
    std::vector<float> outputPitchFifo;
    std::vector<float> outputPitchFftData;
    int outputPitchFifoIndex = 0;

    static constexpr int spectrogramFftOrder = 12;
    static constexpr int spectrogramFftSize = 1 << spectrogramFftOrder;
    juce::dsp::FFT spectrogramFft { spectrogramFftOrder };
    juce::dsp::WindowingFunction<float> spectrogramWindow { spectrogramFftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> spectrogramFifo;
    std::vector<float> spectrogramFftData;
    std::array<float, spectrogramBinCount> smoothedSpectrogramBins{};
    int spectrogramFifoIndex = 0;

    double currentSampleRate = 44100.0;
    int maxBufferSeconds = 30;
    int eqPreparedChannels = 0;
    double eqCoefficientSampleRate = 0.0;
    bool eqActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TranssamplerAudioProcessor)
};
