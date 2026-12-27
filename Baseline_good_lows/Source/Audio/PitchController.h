#pragma once

#include <algorithm>
#include <cmath>

// ============================================================================
// JEM HARMONISER - PITCH CONTROLLER
// ============================================================================
//
// Cleans the raw F0 coming from PitchDetector.
//
// Responsibilities:
//
// - short detector-dropout hold
// - octave-error rejection
// - genuine octave-change confirmation
// - stable control pitch for Fixed MIDI harmony
//
// This does NOT alter the dry vocal.
//
// ============================================================================

class PitchController
{
public:

    struct Result
    {
        float frequency =
            0.0f;

        float confidence =
            0.0f;

        bool valid =
            false;
    };


    PitchController() = default;


    // ========================================================================
    // SETUP
    // ========================================================================

    void prepare (
        double sampleRate,
        int analysisHopSize
    );


    void reset();


    // ========================================================================
    // PROCESS
    // ========================================================================

    Result process (
        float detectedFrequency,
        float confidence,
        bool detectorValid
    );


private:

    // ========================================================================
    // HELPERS
    // ========================================================================

    bool isPossibleOctaveJump (
        float oldFrequency,
        float newFrequency
    ) const;


    bool candidateMatches (
        float frequency
    ) const;


    // ========================================================================
    // TIMING
    // ========================================================================

    double currentSampleRate =
        48000.0;


    int hopSize =
        256;


    double dropoutHoldMilliseconds =
        75.0;


    int dropoutHoldFrames =
        14;


    // ========================================================================
    // CURRENT GOOD PITCH
    // ========================================================================

    float lastGoodFrequency =
        0.0f;


    float lastGoodConfidence =
        0.0f;


    bool haveGoodPitch =
        false;


    int invalidFrameCount =
        0;


    // ========================================================================
    // LARGE-JUMP CONFIRMATION
    // ========================================================================
    //
    // Sudden octave-ish changes must persist for several pitch analyses
    // before being accepted.
    //
    // This helps distinguish:
    //
    // genuine sung octave jump
    //
    // from
    //
    // autocorrelation locking onto the wrong harmonic.

    float jumpCandidateFrequency =
        0.0f;


    float jumpCandidateConfidence =
        0.0f;


    int jumpCandidateFrames =
        0;


    int requiredJumpFrames =
        3;
};
