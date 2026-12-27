#include "PitchDetector.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    // Sum of squared differences between x[j] and x[j + lag], j in [0, length).
    // Eight independent accumulators break the serial add dependency so the
    // loop pipelines and auto-vectorises; a single running float sum cannot.
    inline float squaredDifferenceSum (
        const float* x,
        int length,
        int lag
    ) noexcept
    {
        const float* a = x;
        const float* b = x + lag;

        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
        float s4 = 0.0f, s5 = 0.0f, s6 = 0.0f, s7 = 0.0f;

        int i = 0;

        for (; i + 8 <= length; i += 8)
        {
            const float d0 = a[i + 0] - b[i + 0];
            const float d1 = a[i + 1] - b[i + 1];
            const float d2 = a[i + 2] - b[i + 2];
            const float d3 = a[i + 3] - b[i + 3];
            const float d4 = a[i + 4] - b[i + 4];
            const float d5 = a[i + 5] - b[i + 5];
            const float d6 = a[i + 6] - b[i + 6];
            const float d7 = a[i + 7] - b[i + 7];

            s0 += d0 * d0;
            s1 += d1 * d1;
            s2 += d2 * d2;
            s3 += d3 * d3;
            s4 += d4 * d4;
            s5 += d5 * d5;
            s6 += d6 * d6;
            s7 += d7 * d7;
        }

        float tail = 0.0f;

        for (; i < length; ++i)
        {
            const float d = a[i] - b[i];
            tail += d * d;
        }

        return ((s0 + s1) + (s2 + s3)) + ((s4 + s5) + (s6 + s7)) + tail;
    }
}

// ============================================================================
// CONSTRUCTOR
// ============================================================================

PitchDetector::PitchDetector()
    : juce::Thread (
        "Jem YIN Pitch Detector"
    )
{
}


// ============================================================================
// DESTRUCTOR
// ============================================================================

PitchDetector::~PitchDetector()
{
    stopThread (
        2000
    );
}


// ============================================================================
// PREPARE
// ============================================================================

void PitchDetector::prepare (
    double sampleRate
)
{
    stopThread (
        2000
    );


    currentSampleRate.store (
        sampleRate
    );


    // ========================================================================
    // CLEAR FIFO
    // ========================================================================

    sampleFifo.reset();


    std::fill (
        fifoBuffer.begin(),
        fifoBuffer.end(),
        0.0f
    );


    // ========================================================================
    // CLEAR ANALYSIS STATE
    // ========================================================================

    std::fill (
        analysisBuffer.begin(),
        analysisBuffer.end(),
        0.0f
    );


    std::fill (
        workingWindow.begin(),
        workingWindow.end(),
        0.0f
    );


    std::fill (
        differenceFunction.begin(),
        differenceFunction.end(),
        0.0f
    );


    std::fill (
        cumulativeDifference.begin(),
        cumulativeDifference.end(),
        1.0f
    );


    analysisWritePosition =
        0;


    samplesSinceAnalysis =
        0;


    samplesCollected =
        0;


    // ========================================================================
    // PITCH CONTROLLER
    // ========================================================================

    pitchController.prepare (
        sampleRate,
        hopSize
    );


    // ========================================================================
    // CLEAR RESULT
    // ========================================================================

    latestFrequency.store (
        0.0f
    );


    latestConfidence.store (
        0.0f
    );


    latestMidiNote.store (
        -1
    );


    latestCents.store (
        0.0f
    );


    latestValid.store (
        false
    );


    // ========================================================================
    // START ANALYSIS THREAD
    // ========================================================================

    startThread (
        juce::Thread::Priority::high
    );
}


// ============================================================================
// RESET
// ============================================================================

void PitchDetector::reset()
{
    stopThread (
        2000
    );


    sampleFifo.reset();


    std::fill (
        analysisBuffer.begin(),
        analysisBuffer.end(),
        0.0f
    );


    std::fill (
        workingWindow.begin(),
        workingWindow.end(),
        0.0f
    );


    std::fill (
        differenceFunction.begin(),
        differenceFunction.end(),
        0.0f
    );


    std::fill (
        cumulativeDifference.begin(),
        cumulativeDifference.end(),
        1.0f
    );


    analysisWritePosition =
        0;


    samplesSinceAnalysis =
        0;


    samplesCollected =
        0;


    pitchController.reset();


    latestFrequency.store (
        0.0f
    );


    latestConfidence.store (
        0.0f
    );


    latestMidiNote.store (
        -1
    );


    latestCents.store (
        0.0f
    );


    latestValid.store (
        false
    );
}


// ============================================================================
// AUDIO THREAD INPUT
// ============================================================================

void PitchDetector::pushSamples (
    const float* samples,
    int numSamples
)
{
    if (
        samples == nullptr
        || numSamples <= 0
    )
    {
        return;
    }


    // ========================================================================
    // IMPORTANT REAL-TIME RULE
    // ========================================================================
    //
    // This function runs on the audio callback.
    //
    // No YIN.
    // No allocation.
    // No waiting.
    // No mutex.
    //
    // Only copy into the FIFO.

    const int availableSpace =
        sampleFifo.getFreeSpace();


    const int samplesToWrite =
        juce::jmin (
            numSamples,
            availableSpace
        );


    if (
        samplesToWrite <= 0
    )
    {
        return;
    }


    int start1 =
        0;

    int size1 =
        0;

    int start2 =
        0;

    int size2 =
        0;


    sampleFifo.prepareToWrite (
        samplesToWrite,
        start1,
        size1,
        start2,
        size2
    );


    if (
        size1 > 0
    )
    {
        std::copy_n (
            samples,
            size1,
            fifoBuffer.begin()
                + start1
        );
    }


    if (
        size2 > 0
    )
    {
        std::copy_n (
            samples + size1,
            size2,
            fifoBuffer.begin()
                + start2
        );
    }


    sampleFifo.finishedWrite (
        size1 + size2
    );


    notify();
}


// ============================================================================
// GET RESULT
// ============================================================================

PitchDetector::Result
PitchDetector::getLatestResult() const
{
    Result result;


    result.frequency =
        latestFrequency.load();


    result.confidence =
        latestConfidence.load();


    result.midiNote =
        latestMidiNote.load();


    result.cents =
        latestCents.load();


    result.valid =
        latestValid.load();


    return result;
}


// ============================================================================
// BACKGROUND THREAD
// ============================================================================

void PitchDetector::run()
{
    // Silence produces denormal floats in the difference loop; flush them.
    juce::ScopedNoDenormals noDenormals;

    while (
        ! threadShouldExit()
    )
    {
        processAvailableSamples();


        wait (
            2
        );
    }
}


// ============================================================================
// FIFO READER
// ============================================================================

void PitchDetector::processAvailableSamples()
{
    while (
        sampleFifo.getNumReady() > 0
        && ! threadShouldExit()
    )
    {
        const int ready =
            sampleFifo.getNumReady();


        const int amountToRead =
            juce::jmin (
                ready,
                1024
            );


        int start1 =
            0;

        int size1 =
            0;

        int start2 =
            0;

        int size2 =
            0;


        sampleFifo.prepareToRead (
            amountToRead,
            start1,
            size1,
            start2,
            size2
        );


        for (
            int i = 0;
            i < size1;
            ++i
        )
        {
            pushSampleIntoAnalysisBuffer (
                fifoBuffer[
                    start1 + i
                ]
            );
        }


        for (
            int i = 0;
            i < size2;
            ++i
        )
        {
            pushSampleIntoAnalysisBuffer (
                fifoBuffer[
                    start2 + i
                ]
            );
        }


        sampleFifo.finishedRead (
            size1 + size2
        );
    }
}


// ============================================================================
// ANALYSIS RING BUFFER
// ============================================================================

void PitchDetector::pushSampleIntoAnalysisBuffer (
    float sample
)
{
    analysisBuffer[
        analysisWritePosition
    ] = sample;


    analysisWritePosition =
        (
            analysisWritePosition
            + 1
        )
        % analysisSize;


    if (
        samplesCollected
        < analysisSize
    )
    {
        ++samplesCollected;
    }


    ++samplesSinceAnalysis;


    // Need one complete window before analysing.

    if (
        samplesCollected
        < analysisSize
    )
    {
        return;
    }


    if (
        samplesSinceAnalysis
        >= hopSize
    )
    {
        samplesSinceAnalysis =
            0;


        analyse();
    }
}


// ============================================================================
// PARABOLIC PERIOD REFINEMENT
// ============================================================================

float PitchDetector::refinePeriod (
    int period,
    int minimumPeriod,
    int maximumPeriodValue
) const
{
    if (
        period <= minimumPeriod
        || period >= maximumPeriodValue
    )
    {
        return (float) period;
    }


    const float left =
        cumulativeDifference[
            period - 1
        ];


    const float centre =
        cumulativeDifference[
            period
        ];


    const float right =
        cumulativeDifference[
            period + 1
        ];


    const float denominator =
        left
        - 2.0f
            * centre
        + right;


    if (
        std::abs (
            denominator
        )
        < 1.0e-8f
    )
    {
        return (float) period;
    }


    const float offset =
        0.5f
        * (
            left
            - right
        )
        / denominator;


    return
        (float) period
        + juce::jlimit (
            -1.0f,
            1.0f,
            offset
        );
}


// ============================================================================
// PUBLISH THROUGH PITCH CONTROLLER
// ============================================================================

void PitchDetector::publishControlledResult (
    float frequency,
    float confidence,
    bool valid
)
{
    const auto controlled =
        pitchController.process (
            frequency,
            confidence,
            valid
        );


    if (
        ! controlled.valid
        || controlled.frequency <= 0.0f
    )
    {
        latestFrequency.store (
            0.0f
        );


        latestConfidence.store (
            controlled.confidence
        );


        latestMidiNote.store (
            -1
        );


        latestCents.store (
            0.0f
        );


        latestValid.store (
            false
        );


        return;
    }


    // ========================================================================
    // MUSICAL NOTE INFORMATION
    // ========================================================================

    const float exactMidi =
        69.0f
        + 12.0f
        * std::log2 (
            controlled.frequency
            / 440.0f
        );


    const int midiNote =
        (int) std::round (
            exactMidi
        );


    const float cents =
        (
            exactMidi
            - (float) midiNote
        )
        * 100.0f;


    latestFrequency.store (
        controlled.frequency
    );


    latestConfidence.store (
        juce::jlimit (
            0.0f,
            1.0f,
            controlled.confidence
        )
    );


    latestMidiNote.store (
        midiNote
    );


    latestCents.store (
        cents
    );


    latestValid.store (
        true
    );
}


// ============================================================================
// YIN ANALYSIS
// ============================================================================

void PitchDetector::analyse()
{
    // ========================================================================
    // COPY RING BUFFER INTO TIME ORDER
    // ========================================================================

    {
        const int tail = analysisSize - analysisWritePosition;

        std::copy_n (
            analysisBuffer.data() + analysisWritePosition,
            tail,
            workingWindow.data()
        );

        std::copy_n (
            analysisBuffer.data(),
            analysisWritePosition,
            workingWindow.data() + tail
        );
    }



    // ========================================================================
    // REMOVE DC + RMS
    // ========================================================================

    float mean =
        0.0f;


    for (
        const float sample :
        workingWindow
    )
    {
        mean +=
            sample;
    }


    mean /=
        (float) analysisSize;


    float rms =
        0.0f;


    for (
        auto& sample :
        workingWindow
    )
    {
        sample -=
            mean;


        rms +=
            sample
            * sample;
    }


    rms =
        std::sqrt (
            rms
            / (float) analysisSize
        );


    // ========================================================================
    // VERY QUIET INPUT
    // ========================================================================

    if (
        rms < minimumRms
    )
    {
        publishControlledResult (
            0.0f,
            0.0f,
            false
        );


        return;
    }


    // ========================================================================
    // SEARCH RANGE
    // ========================================================================

    const double sampleRate =
        currentSampleRate.load();


    const int minimumPeriodSamples =
        juce::jmax (
            2,
            (int) std::floor (
                sampleRate
                / maximumFrequency
            )
        );


    const int maximumPeriodSamples =
        juce::jmin (
            maximumPeriod - 1,
            (int) std::ceil (
                sampleRate
                / minimumFrequency
            )
        );


    if (
        minimumPeriodSamples
        >= maximumPeriodSamples
    )
    {
        publishControlledResult (
            0.0f,
            0.0f,
            false
        );


        return;
    }


    // ========================================================================
    // STEPS 1-3: YIN DIFFERENCE, CUMULATIVE MEAN NORMALISATION, THRESHOLD
    // ========================================================================
    //
    // d(tau)  = sum_j (x[j] - x[j + tau])^2
    // d'(tau) = d(tau) * tau / sum_{k<=tau} d(k)
    //
    // Evaluated incrementally in ascending tau. The search takes the FIRST
    // dip below the YIN threshold and walks to the bottom of that valley, so
    // for voiced input nothing beyond the valley is needed and the remaining
    // lags are skipped. If no dip qualifies, the loop has already covered the
    // whole range and the best-available fallback runs as before.

    differenceFunction[0] = 0.0f;
    cumulativeDifference[0] = 1.0f;

    const float* const window = workingWindow.data();

    float runningSum = 0.0f;
    int computedUpTo = 0;
    int selectedPeriod = -1;

    const auto computeLag =
        [&] (int tau)
    {
        const float difference =
            squaredDifferenceSum (
                window,
                analysisSize - tau,
                tau
            );

        differenceFunction[(size_t) tau] = difference;
        runningSum += difference;

        cumulativeDifference[(size_t) tau] =
            runningSum <= 1.0e-12f
                ? 1.0f
                : difference * (float) tau / runningSum;

        computedUpTo = tau;
    };

    for (
        int tau = 1;
        tau <= maximumPeriodSamples;
        ++tau
    )
    {
        if (
            (tau & 31) == 0
            && threadShouldExit()
        )
        {
            return;
        }

        computeLag (tau);

        if (
            tau >= minimumPeriodSamples
            && cumulativeDifference[(size_t) tau] < yinThreshold
        )
        {
            // Walk to the bottom of this local valley.

            while (
                tau + 1 <= maximumPeriodSamples
            )
            {
                computeLag (tau + 1);

                if (
                    cumulativeDifference[(size_t) (tau + 1)]
                    < cumulativeDifference[(size_t) tau]
                )
                {
                    ++tau;
                }
                else
                {
                    break;
                }
            }

            selectedPeriod = tau;

            break;
        }
    }

    // Fallback: nothing crossed the strict threshold, so take the best
    // available minimum. The whole range has been computed on this path.

    if (
        selectedPeriod < 0
    )
    {
        float bestValue =
            std::numeric_limits<float>::max();

        int bestPeriod = -1;

        for (
            int tau = minimumPeriodSamples;
            tau <= computedUpTo;
            ++tau
        )
        {
            if (
                cumulativeDifference[(size_t) tau] < bestValue
            )
            {
                bestValue = cumulativeDifference[(size_t) tau];
                bestPeriod = tau;
            }
        }

        selectedPeriod = bestPeriod;
    }



    if (
        selectedPeriod <= 0
    )
    {
        publishControlledResult (
            0.0f,
            0.0f,
            false
        );


        return;
    }


    // ========================================================================
    // STEP 4: CONFIDENCE
    // ========================================================================
    //
    // Perfect periodicity:
    //
    // CMNDF ≈ 0
    // confidence ≈ 1
    //
    // Poor periodicity:
    //
    // CMNDF approaches 1
    // confidence approaches 0

    const float yinValue =
        cumulativeDifference[
            selectedPeriod
        ];


    const float confidence =
        juce::jlimit (
            0.0f,
            1.0f,
            1.0f - yinValue
        );


    // Slightly more permissive than our original autocorrelation detector.
    //
    // PitchController still handles momentary uncertainty.

    constexpr float minimumConfidence =
        0.55f;


    if (
        confidence
        < minimumConfidence
    )
    {
        publishControlledResult (
            0.0f,
            confidence,
            false
        );


        return;
    }


    // ========================================================================
    // STEP 5: SUB-SAMPLE PERIOD REFINEMENT
    // ========================================================================

    const float refinedPeriod =
        refinePeriod (
            selectedPeriod,
            minimumPeriodSamples,
            maximumPeriodSamples
        );


    if (
        refinedPeriod <= 0.0f
    )
    {
        publishControlledResult (
            0.0f,
            confidence,
            false
        );


        return;
    }


    // ========================================================================
    // FREQUENCY
    // ========================================================================

    const float frequency =
        (float) (
            sampleRate
            / refinedPeriod
        );


    if (
        ! std::isfinite (
            frequency
        )
        || frequency
            < minimumFrequency
        || frequency
            > maximumFrequency
    )
    {
        publishControlledResult (
            0.0f,
            confidence,
            false
        );


        return;
    }


    // ========================================================================
    // SEND INTO OUR MUSICAL PITCH CONTROLLER
    // ========================================================================

    publishControlledResult (
        frequency,
        confidence,
        true
    );
}
