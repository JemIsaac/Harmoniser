#include "PitchShifter.h"

#include <algorithm>
#include <cmath>

// ============================================================================
// PREPARE
// ============================================================================

void PitchShifter::prepare (
    double sampleRate,
    int maximumBlockSize
)
{
    currentSampleRate =
        sampleRate;


    maximumBlock =
        juce::jmax (
            maximumBlockSize,
            64
        );


    inputBuffer.assign (
        maximumBlock,
        0.0f
    );


    outputBuffer.assign (
        maximumBlock,
        0.0f
    );


    // ============================================================================
    // SIGNALSMITH REAL-TIME CONFIGURATION
    // ============================================================================
    //
    // Use the known-stable 2048 / 256 configuration with split computation.
    //
    // The previous build used presetDefault(). With very small CoreAudio
    // buffers that can concentrate more work into individual callbacks and
    // cause audible distortion/dropouts when a callback misses its deadline.
    //
    // splitComputation = true spreads the expensive work across intervals.

    analysisBlockSamples =
        (int) std::round (
            currentSampleRate
            * (
                2048.0
                / 48000.0
            )
        );


    intervalSamples =
        (int) std::round (
            currentSampleRate
            * (
                256.0
                / 48000.0
            )
        );


    analysisBlockSamples =
        juce::jlimit (
            1024,
            4096,
            analysisBlockSamples
        );


    intervalSamples =
        juce::jlimit (
            128,
            1024,
            intervalSamples
        );


    stretch.configure (
        1,
        analysisBlockSamples,
        intervalSamples,
        true
    );


    stretch.reset();


    stretch.setTransposeSemitones (
        0.0f
    );


    // ========================================================================
    // FORMANTS
    // ========================================================================
    //
    // Permanently OFF.
    //
    // Listening tests have consistently sounded more musical without
    // Signalsmith formant compensation. There is no longer a UI choice.

    stretch.setFormantFactor (
        1.0f,
        false
    );


    // ========================================================================
    // INPUT CLEANUP
    // ========================================================================
    //
    // 30 Hz before the shifter removes subsonic rumble without deleting
    // genuine F1 (~43.7 Hz) energy.

    inputHighPass1.reset();
    inputHighPass2.reset();


    const auto inputHighPassCoefficients =
        juce::IIRCoefficients::makeHighPass (
            currentSampleRate,
            30.0
        );


    inputHighPass1.setCoefficients (
        inputHighPassCoefficients
    );


    inputHighPass2.setCoefficients (
        inputHighPassCoefficients
    );


    // ========================================================================
    // OUTPUT EQ
    // ========================================================================

    outputHighPass1.reset();
    outputHighPass2.reset();
    outputLowShelf.reset();


    currentEqTargetHz =
        -1.0f;


    updateOutputEq (
        220.0f
    );


    requestedSemitones.store (
        0.0f
    );


    requestedShiftIsSupported.store (
        true
    );


    enabled.store (
        false
    );


    detectedFundamentalHz.store (
        180.0f
    );
}


// ============================================================================
// RESET
// ============================================================================

void PitchShifter::reset()
{
    stretch.reset();


    inputHighPass1.reset();
    inputHighPass2.reset();


    outputHighPass1.reset();
    outputHighPass2.reset();
    outputLowShelf.reset();


    std::fill (
        inputBuffer.begin(),
        inputBuffer.end(),
        0.0f
    );


    std::fill (
        outputBuffer.begin(),
        outputBuffer.end(),
        0.0f
    );
}


// ============================================================================
// PITCH
// ============================================================================

void PitchShifter::setPitchSemitones (
    float semitones
)
{
    const bool finite =
        std::isfinite (
            semitones
        );


    const bool supported =
        finite
        && std::abs (
            semitones
        )
        <= maximumAbsoluteShiftSemitones;


    requestedShiftIsSupported.store (
        supported
    );


    if (
        finite
    )
    {
        // IMPORTANT:
        //
        // Store the requested interval exactly.
        //
        // We do not clamp -28 st to -24 st, -61 st to -60 st, etc.
        // Unsupported requests become silence instead.

        requestedSemitones.store (
            semitones
        );
    }
}


// ============================================================================
// ENABLE
// ============================================================================

void PitchShifter::setEnabled (
    bool shouldBeEnabled
)
{
    enabled.store (
        shouldBeEnabled
    );
}


// ============================================================================
// DETECTED FUNDAMENTAL
// ============================================================================

void PitchShifter::setDetectedFundamental (
    float frequencyHz
)
{
    if (
        std::isfinite (
            frequencyHz
        )
        && frequencyHz >= 40.0f
        && frequencyHz <= 1400.0f
    )
    {
        detectedFundamentalHz.store (
            frequencyHz
        );
    }
}


// ============================================================================
// OUTPUT EQ
// ============================================================================

void PitchShifter::updateOutputEq (
    float targetFrequencyHz
)
{
    if (
        ! std::isfinite (
            targetFrequencyHz
        )
        || targetFrequencyHz <= 0.0f
        || currentSampleRate <= 0.0
    )
    {
        return;
    }


    if (
        currentEqTargetHz > 0.0f
    )
    {
        const float ratio =
            targetFrequencyHz
            / currentEqTargetHz;


        const float semitoneDifference =
            std::abs (
                12.0f
                * std::log2 (
                    ratio
                )
            );


        if (
            semitoneDifference < 0.40f
        )
        {
            return;
        }
    }


    currentEqTargetHz =
        targetFrequencyHz;


    float highPassHz =
        80.0f;

    float lowShelfHz =
        95.0f;

    float lowShelfGainDb =
        0.0f;


    if (
        targetFrequencyHz >= 110.0f
    )
    {
        highPassHz =
            80.0f;

        lowShelfGainDb =
            0.0f;
    }

    else if (
        targetFrequencyHz >= 65.0f
    )
    {
        highPassHz =
            45.0f;

        lowShelfHz =
            95.0f;

        lowShelfGainDb =
            2.5f;
    }

    else
    {
        highPassHz =
            28.0f;

        lowShelfHz =
            85.0f;

        lowShelfGainDb =
            4.0f;
    }


    const float safeMaximumFrequency =
        (float) currentSampleRate
        * 0.45f;


    highPassHz =
        juce::jlimit (
            20.0f,
            safeMaximumFrequency,
            highPassHz
        );


    lowShelfHz =
        juce::jlimit (
            30.0f,
            safeMaximumFrequency,
            lowShelfHz
        );


    const auto highPassCoefficients =
        juce::IIRCoefficients::makeHighPass (
            currentSampleRate,
            highPassHz
        );


    outputHighPass1.setCoefficients (
        highPassCoefficients
    );


    outputHighPass2.setCoefficients (
        highPassCoefficients
    );


    outputLowShelf.setCoefficients (
        juce::IIRCoefficients::makeLowShelf (
            currentSampleRate,
            lowShelfHz,
            0.7071,
            juce::Decibels::decibelsToGain (
                lowShelfGainDb
            )
        )
    );
}


// ============================================================================
// PROCESS
// ============================================================================

void PitchShifter::processBlock (
    const float* input,
    float* output,
    int numSamples
)
{
    if (
        input == nullptr
        || output == nullptr
        || numSamples <= 0
    )
    {
        return;
    }


    if (
        numSamples > maximumBlock
    )
    {
        std::fill_n (
            output,
            numSamples,
            0.0f
        );

        return;
    }


    if (
        ! enabled.load()
        || ! requestedShiftIsSupported.load()
    )
    {
        std::fill_n (
            output,
            numSamples,
            0.0f
        );

        return;
    }


    std::copy_n (
        input,
        numSamples,
        inputBuffer.begin()
    );


    // ========================================================================
    // SUBSONIC INPUT CLEANUP
    // ========================================================================

    for (
        int i = 0;
        i < numSamples;
        ++i
    )
    {
        float sample =
            inputBuffer[i];


        sample =
            inputHighPass1
                .processSingleSampleRaw (
                    sample
                );


        sample =
            inputHighPass2
                .processSingleSampleRaw (
                    sample
                );


        inputBuffer[i] =
            sample;
    }


    // ========================================================================
    // EXACT FIXED-MIDI TRANSPOSE
    // ========================================================================
    //
    // The old internal semitone smoother has been removed.
    //
    // It was deliberately creating a glide between requested intervals.
    // For this instrument the MIDI target should be the target now, rather
    // than an artificial pitch ramp introduced by PitchShifter.

    const float targetSemitones =
        requestedSemitones.load();


    const float sourceFundamental =
        detectedFundamentalHz.load();


    const float targetFrequencyHz =
        sourceFundamental
        * std::pow (
            2.0f,
            targetSemitones
            / 12.0f
        );


    updateOutputEq (
        targetFrequencyHz
    );


    const float tonalityLimit =
        8000.0f
        / (float) currentSampleRate;


    stretch.setTransposeSemitones (
        targetSemitones,
        tonalityLimit
    );


    float* inputChannels[1] =
    {
        inputBuffer.data()
    };


    float* outputChannels[1] =
    {
        outputBuffer.data()
    };


    stretch.process (
        inputChannels,
        numSamples,
        outputChannels,
        numSamples
    );


    // ========================================================================
    // POST-SHIFT EQ
    // ========================================================================

    for (
        int i = 0;
        i < numSamples;
        ++i
    )
    {
        float sample =
            outputBuffer[i];


        sample =
            outputHighPass1
                .processSingleSampleRaw (
                    sample
                );


        sample =
            outputHighPass2
                .processSingleSampleRaw (
                    sample
                );


        sample =
            outputLowShelf
                .processSingleSampleRaw (
                    sample
                );


        output[i] =
            sample;
    }
}


// ============================================================================
// LATENCY
// ============================================================================

int PitchShifter::getInputLatencySamples() const
{
    return stretch.inputLatency();
}


int PitchShifter::getOutputLatencySamples() const
{
    return stretch.outputLatency();
}


int PitchShifter::getTotalLatencySamples() const
{
    return getInputLatencySamples()
        + getOutputLatencySamples();
}


double PitchShifter::getTotalLatencyMilliseconds() const
{
    if (
        currentSampleRate <= 0.0
    )
    {
        return 0.0;
    }


    return (
        (double)
        getTotalLatencySamples()
        / currentSampleRate
    )
    * 1000.0;
}


int PitchShifter::getAnalysisBlockSamples() const
{
    return analysisBlockSamples;
}


int PitchShifter::getIntervalSamples() const
{
    return intervalSamples;
}
