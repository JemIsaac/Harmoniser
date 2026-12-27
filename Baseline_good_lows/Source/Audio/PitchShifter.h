#pragma once

#include <JuceHeader.h>
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <atomic>
#include <vector>

// ============================================================================
// JEM HARMONISER - PITCH SHIFTER
// ============================================================================
//
// QUALITY REFERENCE ENGINE
//
// This is still the Signalsmith reference path, but simplified:
//
// - Signalsmith's own default-quality preset
// - no user-facing formant mode
// - formant compensation permanently OFF
// - exact requested MIDI interval, no +/-24 semitone brick wall
// - no artificial pitch glide inside this class
// - subsonic cleanup before the shifter
// - target-dependent low-frequency EQ afterwards
//
// This gives us the cleanest fair reference before the dedicated Jem vocal
// resynthesis engine replaces it.
//
// ============================================================================

class PitchShifter
{
public:

    PitchShifter() = default;
    ~PitchShifter() = default;


    // ========================================================================
    // SETUP
    // ========================================================================

    void prepare (
        double sampleRate,
        int maximumBlockSize
    );

    void reset();


    // ========================================================================
    // CONTROL
    // ========================================================================

    void setPitchSemitones (
        float semitones
    );

    void setEnabled (
        bool shouldBeEnabled
    );

    void setDetectedFundamental (
        float frequencyHz
    );


    // ========================================================================
    // AUDIO
    // ========================================================================

    void processBlock (
        const float* input,
        float* output,
        int numSamples
    );


    // ========================================================================
    // INFORMATION
    // ========================================================================

    int getInputLatencySamples() const;
    int getOutputLatencySamples() const;
    int getTotalLatencySamples() const;
    double getTotalLatencyMilliseconds() const;
    int getAnalysisBlockSamples() const;
    int getIntervalSamples() const;


private:

    void updateOutputEq (
        float targetFrequencyHz
    );


    // ========================================================================
    // SIGNALSMITH
    // ========================================================================

    signalsmith::stretch::SignalsmithStretch<float>
        stretch;


    // ========================================================================
    // BUFFERS
    // ========================================================================

    std::vector<float>
        inputBuffer;

    std::vector<float>
        outputBuffer;


    // ========================================================================
    // INPUT CLEANUP
    // ========================================================================

    juce::IIRFilter
        inputHighPass1;

    juce::IIRFilter
        inputHighPass2;


    // ========================================================================
    // OUTPUT EQ
    // ========================================================================

    juce::IIRFilter
        outputHighPass1;

    juce::IIRFilter
        outputHighPass2;

    juce::IIRFilter
        outputLowShelf;

    float currentEqTargetHz =
        -1.0f;


    // ========================================================================
    // STATE
    // ========================================================================

    double currentSampleRate =
        48000.0;

    int maximumBlock =
        64;

    int analysisBlockSamples =
        0;

    int intervalSamples =
        0;


    static constexpr float maximumAbsoluteShiftSemitones =
        60.0f;


    std::atomic<float>
        requestedSemitones {
            0.0f
        };

    std::atomic<bool>
        requestedShiftIsSupported {
            true
        };

    std::atomic<bool>
        enabled {
            false
        };

    std::atomic<float>
        detectedFundamentalHz {
            180.0f
        };


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (
        PitchShifter
    )
};
