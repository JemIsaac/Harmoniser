#include "PitchController.h"

// ============================================================================
// PREPARE
// ============================================================================

void PitchController::prepare (
    double sampleRate,
    int analysisHopSize
)
{
    currentSampleRate =
        sampleRate;


    hopSize =
        std::max (
            analysisHopSize,
            1
        );


    const double millisecondsPerHop =
        (
            (double) hopSize
            / currentSampleRate
        )
        * 1000.0;


    dropoutHoldFrames =
        std::max (
            1,
            (int) std::round (
                dropoutHoldMilliseconds
                / millisecondsPerHop
            )
        );


    reset();
}


// ============================================================================
// RESET
// ============================================================================

void PitchController::reset()
{
    lastGoodFrequency =
        0.0f;


    lastGoodConfidence =
        0.0f;


    haveGoodPitch =
        false;


    invalidFrameCount =
        0;


    jumpCandidateFrequency =
        0.0f;


    jumpCandidateConfidence =
        0.0f;


    jumpCandidateFrames =
        0;
}


// ============================================================================
// POSSIBLE OCTAVE JUMP
// ============================================================================

bool PitchController::isPossibleOctaveJump (
    float oldFrequency,
    float newFrequency
) const
{
    if (
        oldFrequency <= 0.0f
        || newFrequency <= 0.0f
    )
    {
        return false;
    }


    const float ratio =
        newFrequency
        / oldFrequency;


    // Roughly one octave upwards.

    if (
        ratio >= 1.75f
        && ratio <= 2.25f
    )
    {
        return true;
    }


    // Roughly one octave downwards.

    if (
        ratio >= 0.44f
        && ratio <= 0.57f
    )
    {
        return true;
    }


    return false;
}


// ============================================================================
// CANDIDATE MATCH
// ============================================================================

bool PitchController::candidateMatches (
    float frequency
) const
{
    if (
        jumpCandidateFrequency <= 0.0f
        || frequency <= 0.0f
    )
    {
        return false;
    }


    // Compare in semitones.
    //
    // Candidate analyses only need to be reasonably close to each other.

    const float semitoneDistance =
        std::abs (
            12.0f
            * std::log2 (
                frequency
                / jumpCandidateFrequency
            )
        );


    return semitoneDistance
        < 1.0f;
}


// ============================================================================
// PROCESS
// ============================================================================

PitchController::Result
PitchController::process (
    float detectedFrequency,
    float confidence,
    bool detectorValid
)
{
    Result result;


    // ========================================================================
    // VALID RAW DETECTOR RESULT
    // ========================================================================

    if (
        detectorValid
        && std::isfinite (
            detectedFrequency
        )
        && detectedFrequency >= 60.0f
        && detectedFrequency <= 1200.0f
    )
    {
        invalidFrameCount =
            0;


        // ====================================================================
        // FIRST RELIABLE PITCH
        // ====================================================================

        if (
            ! haveGoodPitch
        )
        {
            lastGoodFrequency =
                detectedFrequency;


            lastGoodConfidence =
                confidence;


            haveGoodPitch =
                true;


            jumpCandidateFrequency =
                0.0f;


            jumpCandidateFrames =
                0;


            result.frequency =
                lastGoodFrequency;


            result.confidence =
                lastGoodConfidence;


            result.valid =
                true;


            return result;
        }


        // ====================================================================
        // POSSIBLE OCTAVE ERROR / GENUINE OCTAVE CHANGE
        // ====================================================================

        if (
            isPossibleOctaveJump (
                lastGoodFrequency,
                detectedFrequency
            )
        )
        {
            // ---------------------------------------------------------------
            // CONTINUING THE SAME POSSIBLE JUMP
            // ---------------------------------------------------------------

            if (
                candidateMatches (
                    detectedFrequency
                )
            )
            {
                ++jumpCandidateFrames;


                // Slowly update the candidate itself.

                jumpCandidateFrequency =
                    jumpCandidateFrequency
                        * 0.60f
                    + detectedFrequency
                        * 0.40f;


                jumpCandidateConfidence =
                    confidence;
            }

            // ---------------------------------------------------------------
            // NEW POSSIBLE JUMP
            // ---------------------------------------------------------------

            else
            {
                jumpCandidateFrequency =
                    detectedFrequency;


                jumpCandidateConfidence =
                    confidence;


                jumpCandidateFrames =
                    1;
            }


            // ---------------------------------------------------------------
            // CONFIRMED GENUINE CHANGE
            // ---------------------------------------------------------------

            if (
                jumpCandidateFrames
                >= requiredJumpFrames
            )
            {
                lastGoodFrequency =
                    jumpCandidateFrequency;


                lastGoodConfidence =
                    jumpCandidateConfidence;


                jumpCandidateFrequency =
                    0.0f;


                jumpCandidateConfidence =
                    0.0f;


                jumpCandidateFrames =
                    0;


                result.frequency =
                    lastGoodFrequency;


                result.confidence =
                    lastGoodConfidence;


                result.valid =
                    true;


                return result;
            }


            // ---------------------------------------------------------------
            // NOT YET CONFIRMED
            // ---------------------------------------------------------------
            //
            // Treat it as a likely detector error for now.
            //
            // Keep sending the old trustworthy pitch to the harmony engine.

            result.frequency =
                lastGoodFrequency;


            result.confidence =
                lastGoodConfidence;


            result.valid =
                true;


            return result;
        }


        // ====================================================================
        // NORMAL PITCH MOVEMENT
        // ====================================================================
        //
        // This could be:
        //
        // vibrato
        // slide
        // normal note change
        //
        // Accept it immediately.

        jumpCandidateFrequency =
            0.0f;


        jumpCandidateConfidence =
            0.0f;


        jumpCandidateFrames =
            0;


        lastGoodFrequency =
            detectedFrequency;


        lastGoodConfidence =
            confidence;


        result.frequency =
            lastGoodFrequency;


        result.confidence =
            lastGoodConfidence;


        result.valid =
            true;


        return result;
    }


    // ========================================================================
    // DETECTOR DROPOUT
    // ========================================================================

    if (
        haveGoodPitch
    )
    {
        ++invalidFrameCount;


        if (
            invalidFrameCount
            <= dropoutHoldFrames
        )
        {
            const float remaining =
                1.0f
                - (
                    (float) invalidFrameCount
                    / (float) dropoutHoldFrames
                );


            result.frequency =
                lastGoodFrequency;


            result.confidence =
                lastGoodConfidence
                * std::max (
                    0.0f,
                    remaining
                );


            result.valid =
                true;


            return result;
        }
    }


    // ========================================================================
    // ACTUAL LOSS OF VOCAL PITCH
    // ========================================================================

    lastGoodFrequency =
        0.0f;


    lastGoodConfidence =
        0.0f;


    haveGoodPitch =
        false;


    invalidFrameCount =
        0;


    jumpCandidateFrequency =
        0.0f;


    jumpCandidateConfidence =
        0.0f;


    jumpCandidateFrames =
        0;


    result.frequency =
        0.0f;


    result.confidence =
        0.0f;


    result.valid =
        false;


    return result;
}
