#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// ============================================================================
// JEM HARMONISER - HARMONY FREEZE V2
// ============================================================================
//
// This version is deliberately transparent while the singer is live.
//
// LIVE PATH:
//
//     PitchShifter output -------------------------------> output
//               |
//               +----> rolling capture history
//
// SUSTAIN PEDAL PRESSED:
//
//     latch a CLEAN snapshot from the already-stable history
//
// SOURCE VOCAL DISAPPEARS:
//
//     short confirmation
//          |
//          v
//     crossfade from live/tail into the already-latched snapshot
//          |
//          v
//     frozen harmony continues indefinitely
//
// SUSTAIN RELEASED:
//
//     frozen harmony fades out
//
// IMPORTANT:
//
// - We do NOT build the freeze from the dying tail after the singer stops.
// - We do NOT alter the live harmony while the singer is still present.
// - A frozen snapshot belongs to one MIDI target only.
// - Changing the MIDI target without new source material produces silence,
//   never a fake re-labelled note.
//
// This is a freeze/hold effect. It is not the new vocal pitch-shifting engine.
//
// ============================================================================

class HarmonyFreeze
{
public:

    HarmonyFreeze() = default;


    // ========================================================================
    // PREPARE
    // ========================================================================

    void prepare (
        double sampleRate,
        int maximumBlockSize
    )
    {
        currentSampleRate =
            sampleRate;


        maximumBlock =
            std::max (
                maximumBlockSize,
                64
            );


        // Keep around 1 second of recent generated harmony.
        //
        // This is much longer than the frozen loop itself, which gives us room
        // to choose a stable section from BEFORE the pedal press.

        const int historySize =
            std::max (
                (int) std::round (
                    currentSampleRate
                    * 1.0
                ),
                maximumBlock * 16
            );


        history.assign (
            historySize,
            0.0f
        );


        // Maximum frozen material we will copy is 300 ms.

        const int frozenCapacity =
            std::max (
                1024,
                (int) std::round (
                    currentSampleRate
                    * 0.300
                )
            );


        frozenLoop.assign (
            frozenCapacity,
            0.0f
        );


        reset();
    }


    // ========================================================================
    // RESET
    // ========================================================================

    void reset()
    {
        std::fill (
            history.begin(),
            history.end(),
            0.0f
        );


        std::fill (
            frozenLoop.begin(),
            frozenLoop.end(),
            0.0f
        );


        historyWrite =
            0;


        historySamples =
            0;


        historyTargetMidi =
            -1;


        latchedTargetMidi =
            -1;


        loopLength =
            0;


        loopPosition =
            0;


        crossfadeLength =
            0;


        pedalWasDown =
            false;


        snapshotLatched =
            false;


        frozen =
            false;


        lowLevelSamples =
            0;


        releaseFadeRemaining =
            0;


        releaseFadeTotal =
            0;


        lastFrozenSample =
            0.0f;


        lastLiveRms =
            0.0f;
    }


    // ========================================================================
    // PROCESS
    // ========================================================================
    //
    // liveHarmony and output are allowed to point to the same buffer.
    //
    // Returns true if the output buffer contains live harmony, frozen harmony,
    // or the release fade of a frozen harmony.

    bool processBlock (
        const float* liveHarmony,
        float* output,
        int numSamples,
        bool liveHarmonyValid,
        int targetMidi,
        bool sustainPedalDown
    )
    {
        if (
            liveHarmony == nullptr
            || output == nullptr
            || numSamples <= 0
            || numSamples > maximumBlock
        )
        {
            return false;
        }


        // ====================================================================
        // LEVEL MEASUREMENT
        // ====================================================================

        float sumSquares =
            0.0f;


        for (
            int i = 0;
            i < numSamples;
            ++i
        )
        {
            const float sample =
                liveHarmony[i];


            sumSquares +=
                sample
                * sample;
        }


        const float liveRms =
            std::sqrt (
                sumSquares
                / (float) numSamples
            );


        lastLiveRms =
            liveRms;


        // Very permissive capture threshold.
        //
        // This is NOT a live-audio gate. It only decides whether a block is
        // useful enough to add to the freeze history.

        constexpr float captureRmsThreshold =
            0.00010f;


        const bool usefulForCapture =
            liveHarmonyValid
            && std::isfinite (
                liveRms
            )
            && liveRms
                >= captureRmsThreshold;


        // ====================================================================
        // TARGET CHANGES
        // ====================================================================
        //
        // Captured material may never cross from one target note to another.

        if (
            targetMidi != historyTargetMidi
        )
        {
            historyTargetMidi =
                targetMidi;


            historySamples =
                0;


            historyWrite =
                0;


            // If the keyboard moved to another note, the old frozen waveform
            // is invalid for the new musical target.

            if (
                targetMidi != latchedTargetMidi
            )
            {
                snapshotLatched =
                    false;


                frozen =
                    false;


                loopLength =
                    0;


                loopPosition =
                    0;


                lowLevelSamples =
                    0;
            }
        }


        // ====================================================================
        // CAPTURE LIVE HARMONY
        // ====================================================================

        if (
            usefulForCapture
            && targetMidi >= 0
        )
        {
            for (
                int i = 0;
                i < numSamples;
                ++i
            )
            {
                history[
                    historyWrite
                ] = liveHarmony[i];


                historyWrite =
                    (
                        historyWrite + 1
                    )
                    % (int) history.size();


                historySamples =
                    std::min (
                        historySamples + 1,
                        (int) history.size()
                    );
            }
        }


        // ====================================================================
        // PEDAL EDGE
        // ====================================================================

        const bool pedalPressedNow =
            sustainPedalDown
            && ! pedalWasDown;


        const bool pedalReleasedNow =
            ! sustainPedalDown
            && pedalWasDown;


        pedalWasDown =
            sustainPedalDown;


        if (
            pedalPressedNow
        )
        {
            // Latch what was already sounding BEFORE / at the pedal press.
            //
            // We never wait for the vocal to die and then decide what to loop.

            snapshotLatched =
                makeSnapshot (
                    targetMidi
                );


            frozen =
                false;


            lowLevelSamples =
                0;
        }


        if (
            pedalReleasedNow
        )
        {
            if (
                frozen
            )
            {
                // About 30 ms release so the frozen pad does not click off.

                releaseFadeTotal =
                    std::max (
                        1,
                        (int) std::round (
                            currentSampleRate
                            * 0.030
                        )
                    );


                releaseFadeRemaining =
                    releaseFadeTotal;
            }


            frozen =
                false;


            snapshotLatched =
                false;


            lowLevelSamples =
                0;
        }


        // ====================================================================
        // IF PEDAL WAS PRESSED TOO EARLY
        // ====================================================================
        //
        // If there was not yet enough history at the exact pedal press, allow
        // a snapshot to be latched later while the singer is STILL live.
        //
        // We still never build it from a dead/dying tail.

        if (
            sustainPedalDown
            && ! snapshotLatched
            && usefulForCapture
        )
        {
            snapshotLatched =
                makeSnapshot (
                    targetMidi
                );
        }


        // ====================================================================
        // SOURCE-LOSS CONFIRMATION
        // ====================================================================
        //
        // The live output remains completely untouched while it is present.
        //
        // Only after the generated harmony has been very quiet / invalid for
        // roughly 35 ms do we allow the frozen snapshot to take over.

        constexpr double sourceLossMilliseconds =
            35.0;


        const int sourceLossSamples =
            std::max (
                1,
                (int) std::round (
                    currentSampleRate
                    * sourceLossMilliseconds
                    / 1000.0
                )
            );


        constexpr float sourceLossRmsThreshold =
            0.00008f;


        const bool liveHasMeaningfulEnergy =
            liveHarmonyValid
            && liveRms
                >= sourceLossRmsThreshold;


        if (
            sustainPedalDown
            && snapshotLatched
            && latchedTargetMidi
                == targetMidi
        )
        {
            if (
                liveHasMeaningfulEnergy
            )
            {
                lowLevelSamples =
                    0;


                frozen =
                    false;
            }
            else
            {
                lowLevelSamples +=
                    numSamples;


                if (
                    lowLevelSamples
                    >= sourceLossSamples
                )
                {
                    frozen =
                        true;
                }
            }
        }
        else
        {
            lowLevelSamples =
                0;


            frozen =
                false;
        }


        // ====================================================================
        // LIVE AUDIO ALWAYS WINS
        // ====================================================================
        //
        // This is the biggest behavioural change from Freeze V1.
        //
        // If there is useful live harmony, we copy it straight through.
        // Freeze processing does not modify, loop, gate or crossfade it.

        if (
            liveHasMeaningfulEnergy
        )
        {
            if (
                liveHarmony != output
            )
            {
                std::copy_n (
                    liveHarmony,
                    numSamples,
                    output
                );
            }


            return true;
        }


        // ====================================================================
        // FROZEN AUDIO
        // ====================================================================

        if (
            frozen
            && snapshotLatched
            && loopLength > 0
        )
        {
            renderFrozen (
                output,
                numSamples
            );


            return true;
        }


        // ====================================================================
        // RELEASE FADE
        // ====================================================================

        if (
            releaseFadeRemaining > 0
            && loopLength > 0
        )
        {
            renderReleaseFade (
                output,
                numSamples
            );


            return true;
        }


        // ====================================================================
        // QUIET LIVE TAIL
        // ====================================================================
        //
        // While waiting for source-loss confirmation, pass the original buffer
        // untouched. This avoids the freeze system inventing a new sound.

        if (
            liveHarmonyValid
        )
        {
            if (
                liveHarmony != output
            )
            {
                std::copy_n (
                    liveHarmony,
                    numSamples,
                    output
                );
            }


            return true;
        }


        std::fill_n (
            output,
            numSamples,
            0.0f
        );


        return false;
    }


    bool isFrozen() const
    {
        return frozen;
    }


    float getLastLiveRms() const
    {
        return lastLiveRms;
    }


private:

    // ========================================================================
    // HISTORY READER
    // ========================================================================

    float historySampleFromNewest (
        int samplesBack
    ) const
    {
        if (
            history.empty()
            || historySamples <= 0
        )
        {
            return 0.0f;
        }


        samplesBack =
            std::max (
                1,
                samplesBack
            );


        samplesBack =
            std::min (
                samplesBack,
                historySamples
            );


        int index =
            historyWrite
            - samplesBack;


        while (
            index < 0
        )
        {
            index +=
                (int) history.size();
        }


        index %=
            (int) history.size();


        return history[
            index
        ];
    }


    // ========================================================================
    // MAKE CLEAN SNAPSHOT
    // ========================================================================

    bool makeSnapshot (
        int targetMidi
    )
    {
        if (
            targetMidi < 0
            || targetMidi != historyTargetMidi
            || history.empty()
            || frozenLoop.empty()
            || currentSampleRate <= 0.0
        )
        {
            return false;
        }


        // Need at least 120 ms of stable history before freezing.

        const int minimumHistory =
            (int) std::round (
                currentSampleRate
                * 0.120
            );


        if (
            historySamples < minimumHistory
        )
        {
            return false;
        }


        // Ignore the newest ~20 ms. This keeps the snapshot slightly behind
        // the pedal edge and away from a possible attack/keyboard transition.

        const int newestSkip =
            std::max (
                1,
                (int) std::round (
                    currentSampleRate
                    * 0.020
                )
            );


        // Aim for a loop around 150 ms.
        //
        // We no longer assume that Signalsmith's waveform boundary must match
        // an exact MIDI pitch period.

        const int desiredLoop =
            std::min (
                (int) frozenLoop.size(),
                (int) std::round (
                    currentSampleRate
                    * 0.150
                )
            );


        // Seam comparison window, about 8 ms.

        const int seamWindow =
            std::max (
                32,
                (int) std::round (
                    currentSampleRate
                    * 0.008
                )
            );


        // Search the possible start point over about 80 ms of history.
        //
        // We choose the start whose waveform most closely resembles the final
        // seam window, reducing the audible discontinuity before crossfade.

        const int searchRange =
            std::max (
                32,
                (int) std::round (
                    currentSampleRate
                    * 0.080
                )
            );


        const int endBack =
            newestSkip;


        const int nominalStartBack =
            endBack
            + desiredLoop;


        int bestStartBack =
            nominalStartBack;


        double bestError =
            std::numeric_limits<double>
                ::max();


        const int searchStep =
            4;


        const int minimumStartBack =
            std::max (
                endBack
                + seamWindow
                + 64,
                nominalStartBack
                - searchRange / 2
            );


        const int maximumStartBack =
            std::min (
                historySamples
                - seamWindow
                - 1,
                nominalStartBack
                + searchRange / 2
            );


        if (
            minimumStartBack
            >= maximumStartBack
        )
        {
            return false;
        }


        for (
            int candidateStartBack =
                minimumStartBack;
            candidateStartBack
                <= maximumStartBack;
            candidateStartBack +=
                searchStep
        )
        {
            double error =
                0.0;


            for (
                int i = 0;
                i < seamWindow;
                ++i
            )
            {
                const float startSample =
                    historySampleFromNewest (
                        candidateStartBack
                        - i
                    );


                const float endSample =
                    historySampleFromNewest (
                        endBack
                        + seamWindow
                        - i
                    );


                const double delta =
                    (double) startSample
                    - (double) endSample;


                error +=
                    delta
                    * delta;
            }


            if (
                error < bestError
            )
            {
                bestError =
                    error;


                bestStartBack =
                    candidateStartBack;
            }
        }


        const int selectedLoopLength =
            bestStartBack
            - endBack;


        if (
            selectedLoopLength < 512
            || selectedLoopLength
                > (int) frozenLoop.size()
        )
        {
            return false;
        }


        // Copy oldest -> newest into a normal contiguous buffer.

        for (
            int i = 0;
            i < selectedLoopLength;
            ++i
        )
        {
            frozenLoop[i] =
                historySampleFromNewest (
                    bestStartBack
                    - i
                );
        }


        loopLength =
            selectedLoopLength;


        // Crossfade around 25 ms, bounded so it never consumes too much of the
        // loop.

        crossfadeLength =
            std::min (
                loopLength / 4,
                (int) std::round (
                    currentSampleRate
                    * 0.025
                )
            );


        crossfadeLength =
            std::max (
                64,
                crossfadeLength
            );


        if (
            crossfadeLength
            >= loopLength / 2
        )
        {
            return false;
        }


        latchedTargetMidi =
            targetMidi;


        loopPosition =
            0;


        return true;
    }


    // ========================================================================
    // LOOP SAMPLE
    // ========================================================================

    float frozenSampleAt (
        int index
    ) const
    {
        if (
            loopLength <= 0
        )
        {
            return 0.0f;
        }


        index %=
            loopLength;


        if (
            index < 0
        )
        {
            index +=
                loopLength;
        }


        return frozenLoop[
            index
        ];
    }


    // ========================================================================
    // RENDER FREEZE
    // ========================================================================

    void renderFrozen (
        float* output,
        int numSamples
    )
    {
        const int fadeStart =
            loopLength
            - crossfadeLength;


        for (
            int i = 0;
            i < numSamples;
            ++i
        )
        {
            float sample =
                0.0f;


            if (
                loopPosition < fadeStart
            )
            {
                sample =
                    frozenSampleAt (
                        loopPosition
                    );
            }
            else
            {
                const int fadePosition =
                    loopPosition
                    - fadeStart;


                const float t =
                    crossfadeLength > 1
                        ? (
                            (float) fadePosition
                            / (float) (
                                crossfadeLength - 1
                            )
                          )
                        : 1.0f;


                // Equal-power style gains give a smoother pad-like seam than a
                // hard cut.

                constexpr float halfPi =
                    1.57079632679f;


                const float tailGain =
                    std::cos (
                        t * halfPi
                    );


                const float headGain =
                    std::sin (
                        t * halfPi
                    );


                const float tail =
                    frozenSampleAt (
                        loopPosition
                    );


                const float head =
                    frozenSampleAt (
                        fadePosition
                    );


                sample =
                    tail
                        * tailGain
                    + head
                        * headGain;
            }


            output[i] =
                sample;


            lastFrozenSample =
                sample;


            ++loopPosition;


            if (
                loopPosition >= loopLength
            )
            {
                // The boundary already crossfaded into the beginning of the
                // loop, so continue after that head crossfade region.

                loopPosition =
                    crossfadeLength;


                if (
                    loopPosition >= loopLength
                )
                {
                    loopPosition =
                        0;
                }
            }
        }
    }


    // ========================================================================
    // RELEASE FADE
    // ========================================================================

    void renderReleaseFade (
        float* output,
        int numSamples
    )
    {
        for (
            int i = 0;
            i < numSamples;
            ++i
        )
        {
            if (
                releaseFadeRemaining <= 0
            )
            {
                output[i] =
                    0.0f;


                continue;
            }


            const float gain =
                (float) releaseFadeRemaining
                / (float) std::max (
                    1,
                    releaseFadeTotal
                );


            const float sample =
                frozenSampleAt (
                    loopPosition
                )
                * gain;


            output[i] =
                sample;


            lastFrozenSample =
                sample;


            ++loopPosition;


            if (
                loopPosition >= loopLength
            )
            {
                loopPosition =
                    0;
            }


            --releaseFadeRemaining;
        }
    }


    // ========================================================================
    // STATE
    // ========================================================================

    double currentSampleRate =
        48000.0;


    int maximumBlock =
        64;


    std::vector<float>
        history;


    int historyWrite =
        0;


    int historySamples =
        0;


    int historyTargetMidi =
        -1;


    std::vector<float>
        frozenLoop;


    int latchedTargetMidi =
        -1;


    int loopLength =
        0;


    int loopPosition =
        0;


    int crossfadeLength =
        0;


    bool pedalWasDown =
        false;


    bool snapshotLatched =
        false;


    bool frozen =
        false;


    int lowLevelSamples =
        0;


    int releaseFadeRemaining =
        0;


    int releaseFadeTotal =
        0;


    float lastFrozenSample =
        0.0f;


    float lastLiveRms =
        0.0f;
};
