#pragma once
#include <JuceHeader.h>
#include "PitchController.h"
#include <array>
#include <atomic>
#include <algorithm>

// JEM HARMONISER - YIN PITCH DETECTOR

// AUDIO THREAD

// FIFO

// BACKGROUND THREAD

// FIFO
class PitchDetector : private juce::Thread
{
public:
    struct Result
    {
        float frequency = 0.0f;
        float confidence = 0.0f;
        int midiNote = -1;
        float cents = 0.0f;
        bool valid = false;
    };

    PitchDetector();
    ~PitchDetector() override;

    // SETUP
    void prepare (double sampleRate);
    void reset();

    // REAL-TIME INPUT
    void pushSamples (const float* samples, int numSamples);

    // RESULT
    Result getLatestResult() const;

private:
    // THREAD
    void run() override;
    void processAvailableSamples();

    // ANALYSIS
    void pushSampleIntoAnalysisBuffer (float sample);
    void analyse();
    float refinePeriod (int period, int minimumPeriod, int maximumPeriod) const;
    void publishControlledResult (float frequency, float confidence, bool valid);

    // SAMPLE RATE
    std::atomic<double> currentSampleRate{48000.0};

    // YIN SETTINGS
    static constexpr int analysisSize = 2048;
    static constexpr int hopSize = 256;
    static constexpr int maximumPeriod = analysisSize / 2;
    static constexpr float yinThreshold = 0.15f;

    // AUDIO GATE
    static constexpr float minimumRms = 0.0006f;

    // PITCH RANGE
    static constexpr float minimumFrequency = 55.0f;
    static constexpr float maximumFrequency = 1100.0f;

    // FIFO
    static constexpr int fifoSize = 16384;
    std::array<float, fifoSize> fifoBuffer{};
    juce::AbstractFifo sampleFifo{fifoSize};

    // ANALYSIS RING BUFFER
    std::array<float, analysisSize> analysisBuffer{};
    int analysisWritePosition = 0;
    int samplesSinceAnalysis = 0;
    int samplesCollected = 0;

    // WORKING WINDOW
    std::array<float, analysisSize> workingWindow{};

    // YIN WORKING DATA
    std::array<float, maximumPeriod + 1> differenceFunction{};
    std::array<float, maximumPeriod + 1> cumulativeDifference{};

    // MUSICAL CONTROL
    PitchController pitchController;

    // PUBLISHED RESULT
    std::atomic<float> latestFrequency{0.0f};
    std::atomic<float> latestConfidence{0.0f};
    std::atomic<int> latestMidiNote{-1};
    std::atomic<float> latestCents{0.0f};
    std::atomic<bool> latestValid{false};
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchDetector)
};
