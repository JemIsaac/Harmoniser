#pragma once

#include <JuceHeader.h>

#include "PitchController.h"

#include <array>
#include <atomic>
#include <algorithm>

// ============================================================================
// JEM HARMONISER - YIN PITCH DETECTOR
// ============================================================================
//
// Real-time architecture:
//
// AUDIO THREAD
//
//     microphone
//         ↓
//       FIFO
//
// BACKGROUND THREAD
//
//       FIFO
//        ↓
//   2048-sample window
//        ↓
//   YIN difference function
//        ↓
//   cumulative mean normalised difference
//        ↓
//   period candidate
//        ↓
//   parabolic refinement
//        ↓
//   PitchController
//        ↓
//   published F0
//
// The expensive YIN work NEVER runs on the CoreAudio thread.
//
// ============================================================================

class PitchDetector : private juce::Thread
{
public:

    struct Result
    {
        float frequency =
            0.0f;

        float confidence =
            0.0f;

        int midiNote =
            -1;

        float cents =
            0.0f;

        bool valid =
            false;
    };


    PitchDetector();

    ~PitchDetector() override;


    // ========================================================================
    // SETUP
    // ========================================================================

    void prepare (
        double sampleRate
    );

    void reset();


    // ========================================================================
    // REAL-TIME INPUT
    // ========================================================================

    void pushSamples (
        const float* samples,
        int numSamples
    );


    // ========================================================================
    // RESULT
    // ========================================================================

    Result getLatestResult() const;


private:

    // ========================================================================
    // THREAD
    // ========================================================================

    void run() override;


    void processAvailableSamples();


    // ========================================================================
    // ANALYSIS
    // ========================================================================

    void pushSampleIntoAnalysisBuffer (
        float sample
    );


    void analyse();


    float refinePeriod (
        int period,
        int minimumPeriod,
        int maximumPeriod
    ) const;


    void publishControlledResult (
        float frequency,
        float confidence,
        bool valid
    );


    // ========================================================================
    // SAMPLE RATE
    // ========================================================================

    std::atomic<double>
        currentSampleRate {
            48000.0
        };


    // ========================================================================
    // YIN SETTINGS
    // ========================================================================
    //
    // 2048 @ 48 kHz = 42.67 ms.
    //
    // This remains matched to the Signalsmith analysis block we configured.
    //
    // We analyse every 256 samples:
    //
    // 256 / 48000 = 5.33 ms.

    static constexpr int analysisSize =
        2048;


    static constexpr int hopSize =
        256;


    static constexpr int maximumPeriod =
        analysisSize / 2;


    // YIN threshold.
    //
    // Lower = stricter.
    //
    // Typical YIN values are around 0.10-0.20.
    //
    // 0.15 is our starting point.

    static constexpr float yinThreshold =
        0.15f;


    // ========================================================================
    // AUDIO GATE
    // ========================================================================

    static constexpr float minimumRms =
        0.0006f;


    // ========================================================================
    // PITCH RANGE
    // ========================================================================

    static constexpr float minimumFrequency =
        55.0f;


    static constexpr float maximumFrequency =
        1100.0f;


    // ========================================================================
    // FIFO
    // ========================================================================

    static constexpr int fifoSize =
        16384;


    std::array<float, fifoSize>
        fifoBuffer {};


    juce::AbstractFifo
        sampleFifo {
            fifoSize
        };


    // ========================================================================
    // ANALYSIS RING BUFFER
    // ========================================================================

    std::array<float, analysisSize>
        analysisBuffer {};


    int analysisWritePosition =
        0;


    int samplesSinceAnalysis =
        0;


    int samplesCollected =
        0;


    // ========================================================================
    // WORKING WINDOW
    // ========================================================================

    std::array<float, analysisSize>
        workingWindow {};


    // ========================================================================
    // YIN WORKING DATA
    // ========================================================================
    //
    // index = candidate pitch period in samples

    std::array<float, maximumPeriod + 1>
        differenceFunction {};


    std::array<float, maximumPeriod + 1>
        cumulativeDifference {};


    // ========================================================================
    // MUSICAL CONTROL
    // ========================================================================

    PitchController
        pitchController;


    // ========================================================================
    // PUBLISHED RESULT
    // ========================================================================

    std::atomic<float>
        latestFrequency {
            0.0f
        };


    std::atomic<float>
        latestConfidence {
            0.0f
        };


    std::atomic<int>
        latestMidiNote {
            -1
        };


    std::atomic<float>
        latestCents {
            0.0f
        };


    std::atomic<bool>
        latestValid {
            false
        };


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (
        PitchDetector
    )
};
