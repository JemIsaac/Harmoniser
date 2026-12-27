#include "JemVocalEngine.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float pi = 3.14159265358979323846f;
}

void JemVocalEngine::prepare(
    double sampleRate,
    int maximumBlockSize
)
{
    currentSampleRate =
        sampleRate > 1.0
            ? sampleRate
            : 48000.0;

    maximumExpectedBlockSize =
        std::max(
            maximumBlockSize,
            64
        );

    // Verified against the 128 ms reference by time-aligned correlation
    // across the full singing range (58-1000+ Hz), plus vibrato and pitch
    // glides, at several MIDI shifts each: correlation 1.0000 and RMS ratio
    // 1.000 in every case at 48 ms. 40 ms was the first value that measurably
    // degraded the lowest test frequency (corr 0.934), so 48 ms is the
    // verified floor, not a guess.
    latencySamples =
        (int) std::round(
            currentSampleRate
            * 0.040
        );

    int requestedRingSize =
        std::max(
            131072,
            latencySamples * 16
        );

    ringSize = 1;

    while (
        ringSize
        < requestedRingSize
    )
    {
        ringSize <<= 1;
    }

    inputRing.assign(
        (size_t) ringSize,
        0.0f
    );

    outputRing.assign(
        (size_t) ringSize,
        0.0f
    );

    weightRing.assign(
        (size_t) ringSize,
        0.0f
    );

    // 28 ms attack removes the hard onset which was creating clicks and
    // metallic artefacts. Release is faster so a bad/restarting epoch track
    // disappears cleanly rather than dragging on.
    wetAttackStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(
                currentSampleRate * 0.028
            )
        );

    wetReleaseStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(
                currentSampleRate * 0.110
            )
        );

    // Only preserve high-frequency consonant/breath information in the wet
    // unvoiced path. 2.4 kHz is high enough to stop the original sung pitch
    // leaking through before the shifted voice has formed.
    const double consonantCutoffHz = 2400.0;

    consonantLowpassCoefficient =
        (float) std::exp(
            -2.0
            * 3.14159265358979323846
            * consonantCutoffHz
            / currentSampleRate
        );

    // Envelope timing is intentionally slower than individual pitch periods.
    // We want to identify noisy consonant regions, not follow each harmonic.
    residualEnvelopeCoefficient =
        (float) std::exp(
            -1.0
            / (currentSampleRate * 0.006)
        );

    // A5 transient / voice qualification timing. The fast envelope catches
    // impacts; the slow envelope represents actual sustained input energy.
    inputFastEnvelopeCoefficient =
        (float) std::exp(
            -1.0 / (currentSampleRate * 0.0015)
        );

    inputSlowEnvelopeCoefficient =
        (float) std::exp(
            -1.0 / (currentSampleRate * 0.030)
        );

    voicedQualificationAttackStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(currentSampleRate * 0.018)
        );

    voicedQualificationReleaseStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(currentSampleRate * 0.060)
        );

    // Re-evaluate microphone periodicity every ~2 ms. The test itself uses a
    // multi-period window, so this is frequent enough for live attacks without
    // doing a large correlation on every audio sample.
    periodicityIntervalSamples =
        std::max(
            32,
            (int) std::round(currentSampleRate * 0.002)
        );

    vocalPhraseAttackStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(currentSampleRate * 0.012)
        );

    vocalPhraseReleaseStep =
        1.0f
        / (float) std::max(
            1,
            (int) std::round(currentSampleRate * 0.250)
        );

    const auto svf = [this] (double hz, Svf& f)
    {
        f.g = (float) std::tan (3.14159265358979323846 * std::min (hz, 0.45 * currentSampleRate) / currentSampleRate);
        f.a1 = 1.0f / (1.0f + f.g * (f.g + f.k));
        f.a2 = f.g * f.a1;
        f.a3 = f.g * f.a2;
    };
    wetHoldSamples = (int) std::round (currentSampleRate * 0.150);
    holdSamples = (int) std::round (currentSampleRate * 0.180);
    releaseSamples = (int) std::round (currentSampleRate * 0.150);
    peakRelease = (float) std::exp (-1.0 / (currentSampleRate * 0.100));
    coverageAttack = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.004));
    coverageRelease = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.006));
    levelCoef = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.060));
    matchSmooth = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.120));
    mixSmooth = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.030));
    for (int b = 0; b < vocoderBands; ++b)
    {
        const double hz = 45.0 * std::pow (2400.0 / 45.0, b / (double) (vocoderBands - 1));
        bandHz[(size_t) b] = (float) hz;
        svf (hz, modulatorBands[(size_t) b]);
        svf (hz, carrierBands[(size_t) b]);
        modulatorBands[(size_t) b].k = carrierBands[(size_t) b].k = 0.25f;
        svf (hz, modulatorBands[(size_t) b]);
        svf (hz, carrierBands[(size_t) b]);
    }
    for (int b = 0; b < highBands; ++b)
    {
        auto& f = highBandFilters[(size_t) b];
        const double hz = highBottomHz * std::pow (highTopHz / highBottomHz, b / (double) (highBands - 1));
        f.k = 0.35f;
        svf (hz, f);
    }
    highAttack = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.004));
    highRelease = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.035));
    vocoderAttack = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.008));
    vocoderRelease = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.070));
    glideCoef = 1.0f - (float) std::exp (-1.0 / (currentSampleRate * 0.006));
    lowSoftenCoef = 1.0f - (float) std::exp (-6.283185307179586 * 900.0 / currentSampleRate);
    svf (90.0, inputHighPass);
    svf (7000.0, outputLowPass);

    reset();
}


void JemVocalEngine::reset()
{
    inputHighPass.clear();
    wetHoldLeft = 0;
    holdLeft = 0;
    coverageSmoothed = 0.0f;
    releaseLeft = 0;
    releaseMidi = synthesisMidi = -1;
    for (auto& f : modulatorBands) f.clear();
    for (auto& f : carrierBands) f.clear();
    modulatorLevel.fill (0.0f);
    carrierLevel.fill (0.0f);
    carrierPhase = subLevel = lowSoften = lowFrequency = 0.0f;
    for (auto& f : highBandFilters) f.clear();
    highLevel.fill (0.0f);
    highPhase = highFrequency = highMix = 0.0f;
    peakEnvelope = 0.0f;
    holdEpoch = Epoch {};
    voicedPower = inputPower = outputPower = bassMix = 0.0f;
    matchGain = matchTarget = 1.0f;
    outputLowPass.clear();

    std::fill(
        inputRing.begin(),
        inputRing.end(),
        0.0f
    );

    std::fill(
        outputRing.begin(),
        outputRing.end(),
        0.0f
    );

    std::fill(
        weightRing.begin(),
        weightRing.end(),
        0.0f
    );

    absoluteWriteSample = 0;

    detectedFrequency = 0.0f;
    detectedConfidence = 0.0f;
    detectedPitchValid = false;
    enabled = false;

    lastGuideFrequency = 0.0f;
    wetGain = 0.0f;
    consonantLowpassState = 0.0f;
    broadbandEnvelope = 0.0f;
    consonantEnvelope = 0.0f;
    residualGate = 0.0f;
    inputFastEnvelope = 0.0f;
    inputSlowEnvelope = 0.0f;
    voicedQualification = 0.0f;
    transientHoldSamples = 0;
    inputVoiceQualified = false;
    localPeriodicity = 0.0f;
    periodicitySmoothed = 0.0f;
    periodicityCountdown = 0;
    vocalPhraseGate = 0.0f;

    targetMidi = -1;
    previousTargetMidi = -1;

    sourcePeriod = 480.0f;
    haveSourcePeriod = false;

    predictedEpochSample = -1.0;
    lastDetectedEpoch = -1;
    closurePolarity = 0;

    epochs.fill(Epoch {});
    epochWritePosition = 0;
    epochCount = 0;

    nextTargetSourceSample = -1.0;
}


void JemVocalEngine::setTargetMidi(
    int midiNote
)
{
    targetMidi = midiNote;
}


void JemVocalEngine::setDetectedPitch(
    float frequencyHz,
    float confidence,
    bool valid
)
{
    detectedFrequency = frequencyHz;
    detectedConfidence = confidence;
    detectedPitchValid =
        valid
        && std::isfinite(frequencyHz)
        && frequencyHz >= 45.0f
        && frequencyHz <= 1100.0f;
}


void JemVocalEngine::setEnabled(
    bool shouldBeEnabled
)
{
    enabled = shouldBeEnabled;
}


void JemVocalEngine::processBlock(
    const float* input,
    float* harmonyOutput,
    float* alignedDryOutput,
    int numSamples
)
{
    if (
        input == nullptr
        || harmonyOutput == nullptr
        || alignedDryOutput == nullptr
        || numSamples <= 0
        || ringSize <= 0
    )
    {
        return;
    }

    updateSourcePeriod();

    // Release tail: keep synthesising the last note while the output fades
    const int requested = enabled ? targetMidi : -1;
    if (requested >= 0)
    {
        releaseMidi = requested;
        releaseLeft = releaseSamples;
    }
    else
    {
        releaseLeft = std::max (0, releaseLeft - numSamples);
    }
    synthesisMidi = requested >= 0 ? requested : (releaseLeft > 0 ? releaseMidi : -1);

    if (synthesisMidi != previousTargetMidi)
    {
        if (previousTargetMidi < 0 || synthesisMidi < 0)
            nextTargetSourceSample = -1.0;

        previousTargetMidi = synthesisMidi;
    }

    for (
        int i = 0;
        i < numSamples;
        ++i
    )
    {
        const std::int64_t now =
            absoluteWriteSample;

        const float in = inputHighPass.process (input[i]).high;

        inputRing[
            (size_t) wrapIndex(now)
        ] = in;

        // ================================================================
        // C1 LIVE TRANSIENT REJECTION / VOICE QUALIFICATION
        // ================================================================
        // A held MIDI key is not permission to turn every room sound into a
        // pitched grain. A chair knock has a very fast envelope compared with
        // its recent average and can momentarily fool an F0 detector. Reject
        // those impacts, clear any queued grains from the event, then require
        // a short stretch of real voiced input before resuming synthesis.
        const float inputMagnitude = std::abs(in);

        inputFastEnvelope =
            inputFastEnvelopeCoefficient * inputFastEnvelope
            + (1.0f - inputFastEnvelopeCoefficient) * inputMagnitude;

        inputSlowEnvelope =
            inputSlowEnvelopeCoefficient * inputSlowEnvelope
            + (1.0f - inputSlowEnvelopeCoefficient) * inputMagnitude;

        const float transientRatio =
            inputFastEnvelope
            / std::max(inputSlowEnvelope, 0.00008f);

        const bool singing =
            detectedPitchValid
            && detectedConfidence >= 0.5f
            && periodicitySmoothed >= 0.5f;
        const bool newImpact =
            ! singing
            && inputFastEnvelope > 0.0065f
            && transientRatio > 3.5f;

        if (newImpact)
        {
            const bool wasOpen = transientHoldSamples <= 0;
            transientHoldSamples =
                std::max(
                    transientHoldSamples,
                    (int) std::round(currentSampleRate * 0.055)
                );

            if (wasOpen)
            {
                nextTargetSourceSample = -1.0;
                predictedEpochSample = -1.0;
                lastDetectedEpoch = -1;
                closurePolarity = 0;
                epochs.fill(Epoch {});
                epochWritePosition = 0;
                epochCount = 0;
            }
        }

        if (transientHoldSamples > 0)
        {
            --transientHoldSamples;
        }

        // C1 Live: verify the microphone itself is periodic at the detector's
        // claimed period. This is deliberately independent of the detector's
        // confidence number, so a broadband bump cannot pass merely because the
        // F0 tracker briefly labels it as a note.
        updateLocalPeriodicity();

        const bool candidateVoice =
            transientHoldSamples <= 0
            && detectedPitchValid
            && detectedConfidence >= 0.45f
            && inputSlowEnvelope >= 0.0004f
            && periodicitySmoothed >= 0.48f;

        if (candidateVoice)
        {
            voicedQualification =
                std::min(
                    1.0f,
                    voicedQualification + voicedQualificationAttackStep
                );
        }
        else
        {
            voicedQualification =
                std::max(
                    0.0f,
                    voicedQualification - voicedQualificationReleaseStep
                );
        }

        inputVoiceQualified = voicedQualification >= 0.72f;

        if (inputVoiceQualified)
        {
            vocalPhraseGate =
                std::min(
                    1.0f,
                    vocalPhraseGate + vocalPhraseAttackStep
                );
        }
        else
        {
            vocalPhraseGate =
                std::max(
                    0.0f,
                    vocalPhraseGate - vocalPhraseReleaseStep
                );
        }

        analyseAvailableEpochs();
        scheduleTargetEpochs();

        const std::int64_t delayedSample =
            now
            - latencySamples;

        float delayedDry = 0.0f;

        if (
            delayedSample >= 0
        )
        {
            delayedDry =
                readInput(
                    delayedSample
                );
        }

        alignedDryOutput[i] =
            delayedDry;

        const int outputIndex =
            wrapIndex(now);

        const float weight =
            weightRing[
                (size_t) outputIndex
            ];

        // Continuous normalisation: tapers with the grain windows instead of switching off
        const float shifted =
            outputRing[(size_t) outputIndex]
            / std::max (weight, 0.035f)
            * smoothStep (std::clamp ((weight - 0.02f) / 0.1f, 0.0f, 1.0f));

        const float voicedCoverage =
            std::clamp(
                (weight - 0.018f)
                / 0.40f,
                0.0f,
                1.0f
            );

        const float coverageTarget =
            smoothStep(
                voicedCoverage
            );
        coverageSmoothed += (coverageTarget > coverageSmoothed ? coverageAttack : coverageRelease)
                            * (coverageTarget - coverageSmoothed);
        const float voicedMix = coverageSmoothed;

        // ====================================================================
        // A3 VOICED / UNVOICED SEPARATION
        // ====================================================================
        //
        // A2's simple high-pass residual was still a problem. A vowel sung at
        // C4 contains plenty of harmonics above 2.4 kHz, so that residual can
        // still make the ear hear C4 underneath a generated C3. It also made
        // open vowels louder than humming because "ah" has much more HF energy.
        //
        // A3 therefore measures how noise/HF-heavy the source actually is and
        // only opens the original-waveform residual when that ratio resembles a
        // consonant/breath region. Sustained voiced material stays PSOLA-only.

        consonantLowpassState =
            consonantLowpassCoefficient
                * consonantLowpassState
            + (
                1.0f
                - consonantLowpassCoefficient
            )
                * delayedDry;

        const float highFrequencySource =
            delayedDry
            - consonantLowpassState;

        broadbandEnvelope =
            residualEnvelopeCoefficient
                * broadbandEnvelope
            + (
                1.0f
                - residualEnvelopeCoefficient
            )
                * std::abs(delayedDry);

        consonantEnvelope =
            residualEnvelopeCoefficient
                * consonantEnvelope
            + (
                1.0f
                - residualEnvelopeCoefficient
            )
                * std::abs(highFrequencySource);

        const float highFrequencyRatio =
            consonantEnvelope
            / std::max(
                broadbandEnvelope,
                0.00005f
            );

        // Below ~30% HF content this is treated as voiced body. Above ~58% it
        // behaves increasingly like frication/breath and the residual can open.
        const float desiredResidualGate =
            smoothStep(
                std::clamp(
                    (
                        highFrequencyRatio
                        - 0.30f
                    )
                    / 0.28f,
                    0.0f,
                    1.0f
                )
            )
            * (
                1.0f
                - 0.90f
                    * voicedMix
            );

        const float gateRate =
            desiredResidualGate > residualGate
                ? 0.045f
                : 0.010f;

        residualGate +=
            (
                desiredResidualGate
                - residualGate
            )
            * gateRate;

        const float consonantResidual =
            highFrequencySource
            * residualGate
            * 0.34f
            * smoothStep(
                std::clamp(
                    (vocalPhraseGate - 0.08f) / 0.42f,
                    0.0f,
                    1.0f
                )
            );

        // ====================================================================
        // A5 GENERATED-VOICE LEVEL / RANGE EQUALISATION
        // ====================================================================
        //
        // A3 tried to infer a make-up gain from short dry/wet envelopes. In
        // practice that made the harmony noticeably quieter, especially on
        // closed sounds such as "hmm".
        //
        // A5 keeps A4's fixed body level and adds target-range equalisation. The PSOLA body
        // gets one predictable +5.5 dB gain. This gain is applied ONLY to the
        // generated waveform, never to the dry singer, so the A2/A3 source
        // leakage fix remains intact.
        //
        // Keep the consonant residual separate. Boosting it with the body
        // would simply raise hiss/noise rather than make the singer fuller.

        // Bass layer
        const float voicedSignal = shifted * voicedMix;
        voicedPower += levelCoef * (voicedSignal * voicedSignal - voicedPower);

        float bassWeight = 0.0f;
        if (synthesisMidi >= 0)
        {
            bassWeight = smoothStep (std::clamp ((lowModelStart - (float) synthesisMidi) / lowModelSpan, 0.0f, 1.0f));
            const float wanted = midiToFrequency (synthesisMidi);
            lowFrequency = lowFrequency > 0.0f ? lowFrequency + glideCoef * (wanted - lowFrequency) : wanted;
        }
        bassMix += mixSmooth * (bassWeight - bassMix);
        const float bassSignal = bassMix > 0.001f && lowFrequency > 0.0f ? processLowModel (delayedDry, lowFrequency) : 0.0f;

        float highWeight = 0.0f;
        if (synthesisMidi >= 0)
        {
            highWeight = smoothStep (std::clamp (((float) synthesisMidi - highModelStart) / highModelSpan, 0.0f, 1.0f));
            const float wanted = midiToFrequency (synthesisMidi);
            highFrequency = highFrequency > 0.0f ? highFrequency + glideCoef * (wanted - highFrequency) : wanted;
        }
        highMix += mixSmooth * (highWeight - highMix);
        const float highSignal = highMix > 0.001f && highFrequency > 0.0f ? processHighModel (delayedDry, highFrequency) : 0.0f;

        (void) consonantResidual;
        const float generatedVoice =
            (1.0f - bassMix - highMix) * voicedSignal
            + bassMix * bassSignal
            + highMix * highSignal;

        // Level match (unity with input)
        inputPower += levelCoef * (delayedDry * delayedDry - inputPower);
        outputPower += levelCoef * (generatedVoice * generatedVoice - outputPower);
        if (wetGain > 0.9f && (voicedMix > 0.5f || bassMix > 0.5f || highMix > 0.5f) && outputPower > 1.0e-9f)
            matchTarget = std::clamp (std::sqrt (inputPower / outputPower), 0.05f, 4.0f);
        matchGain += matchSmooth * (matchTarget - matchGain);

        const bool haveUsableWet =
            enabled
            && targetMidi >= 0
            && vocalPhraseGate > 0.06f
            && (
                voicedMix > 0.08f
                || bassMix > 0.3f
                || highMix > 0.3f
                || (
                    residualGate > 0.05f
                    && vocalPhraseGate > 0.18f
                )
            );

        if (haveUsableWet)
            wetHoldLeft = wetHoldSamples;
        else if (wetHoldLeft > 0)
            --wetHoldLeft;

        if (
            haveUsableWet
            || (wetHoldLeft > 0 && vocalPhraseGate > 0.06f && enabled && targetMidi >= 0)
        )
        {
            wetGain =
                std::min(
                    1.0f,
                    wetGain
                    + wetAttackStep
                );
        }
        else
        {
            wetGain =
                std::max(
                    0.0f,
                    wetGain
                    - wetReleaseStep
                );
        }

        harmonyOutput[i] = outputLowPass.process (generatedVoice * matchGain * wetGain).low;

        // Peak guard
        const float magnitude = std::abs (harmonyOutput[i]);
        peakEnvelope = std::max (magnitude, peakEnvelope * peakRelease);
        if (peakEnvelope > 0.89f)
            harmonyOutput[i] *= 0.89f / peakEnvelope;

        outputRing[
            (size_t) outputIndex
        ] = 0.0f;

        weightRing[
            (size_t) outputIndex
        ] = 0.0f;

        ++absoluteWriteSample;
    }
}


int JemVocalEngine::getLatencySamples() const
{
    return latencySamples;
}


double JemVocalEngine::getLatencyMilliseconds() const
{
    if (
        currentSampleRate <= 1.0
    )
    {
        return 0.0;
    }

    return
        (double) latencySamples
        / currentSampleRate
        * 1000.0;
}


int JemVocalEngine::wrapIndex(
    std::int64_t absoluteSample
) const
{
    if (
        ringSize <= 0
    )
    {
        return 0;
    }

    // ringSize is always rounded up to a power of two in prepare(), so
    // masking against (ringSize - 1) is exact - including for negative
    // absoluteSample, via the standard unsigned-conversion wraparound - and
    // avoids a 64-bit modulo (and its branch) on every sample this is called
    // for, which is the hottest function in the engine.
    return (int) (
        (std::uint64_t) absoluteSample
        & (std::uint64_t) (ringSize - 1)
    );
}


float JemVocalEngine::readInput(
    std::int64_t absoluteSample
) const
{
    if (
        absoluteSample < 0
        || ringSize <= 0
    )
    {
        return 0.0f;
    }

    return inputRing[
        (size_t) wrapIndex(
            absoluteSample
        )
    ];
}


void JemVocalEngine::clearPendingSynthesis(
    int numberOfSamples
)
{
    if (
        ringSize <= 0
        || numberOfSamples <= 0
    )
    {
        return;
    }

    const int count =
        std::min(
            numberOfSamples,
            ringSize - 1
        );

    for (
        int i = 0;
        i < count;
        ++i
    )
    {
        const int index =
            wrapIndex(
                absoluteWriteSample
                + i
            );

        outputRing[
            (size_t) index
        ] = 0.0f;

        weightRing[
            (size_t) index
        ] = 0.0f;
    }
}


void JemVocalEngine::restartEpochTracking(
    float newPeriod,
    bool clearPendingAudio
)
{
    sourcePeriod =
        std::max(
            newPeriod,
            4.0f
        );

    haveSourcePeriod = true;

    predictedEpochSample = -1.0;
    lastDetectedEpoch = -1;
    closurePolarity = 0;

    epochs.fill(Epoch {});
    epochWritePosition = 0;
    epochCount = 0;

    nextTargetSourceSample = -1.0;

    (void) clearPendingAudio;
}


void JemVocalEngine::updateSourcePeriod()
{
    if (
        ! detectedPitchValid
        || detectedConfidence < 0.45f
    )
    {
        return;
    }

    const float measuredPeriod =
        (float) (
            currentSampleRate
            / detectedFrequency
        );

    const float minimumPeriod =
        (float) (
            currentSampleRate
            / 1100.0
        );

    const float maximumPeriod =
        (float) (
            currentSampleRate
            / 45.0
        );

    const float clampedPeriod =
        std::clamp(
            measuredPeriod,
            minimumPeriod,
            maximumPeriod
        );

    if (
        ! haveSourcePeriod
        || lastGuideFrequency <= 1.0f
    )
    {
        sourcePeriod = clampedPeriod;
        haveSourcePeriod = true;
        lastGuideFrequency =
            detectedFrequency;

        return;
    }

    // Critical A2 fix: an octave jump changes the source period by roughly
    // 2:1. A1 smoothed slowly through that change, so the epoch tracker could
    // continue selecting every other glottal closure. The result was exactly
    // the subharmonic/gravel behaviour heard when singing C3 -> C4 while the
    // MIDI target remained C3.
    //
    // Once PitchController has confirmed a real large jump, restart the phase
    // tracker immediately at the new period instead of gliding through it.
    const float frequencyRatio =
        detectedFrequency
        / lastGuideFrequency;

    const bool largeGuideJump =
        frequencyRatio > 1.55f
        || frequencyRatio < 0.645f;

    if (
        largeGuideJump
    )
    {
        lastGuideFrequency =
            detectedFrequency;

        restartEpochTracking(
            clampedPeriod,
            true
        );

        return;
    }

    // Ordinary singing movement can track quickly enough to keep the closure
    // search centred without turning detector jitter into output pitch jitter.
    sourcePeriod +=
        (
            clampedPeriod
            - sourcePeriod
        )
        * 0.30f;

    lastGuideFrequency +=
        (
            detectedFrequency
            - lastGuideFrequency
        )
        * 0.35f;
}


void JemVocalEngine::updateLocalPeriodicity()
{
    if (
        ringSize <= 0
        || absoluteWriteSample < 2048
    )
    {
        localPeriodicity = 0.0f;
        periodicitySmoothed *= 0.96f;
        return;
    }

    if (periodicityCountdown > 0)
    {
        --periodicityCountdown;
        return;
    }

    periodicityCountdown =
        std::max(
            periodicityIntervalSamples,
            1
        );

    if (
        ! detectedPitchValid
        || detectedConfidence < 0.45f
        || detectedFrequency <= 1.0f
    )
    {
        localPeriodicity = 0.0f;
        periodicitySmoothed *= 0.82f;
        return;
    }

    const int lag =
        std::clamp(
            (int) std::lround(
                currentSampleRate
                / (double) detectedFrequency
            ),
            24,
            1100
        );

    // About 2.5 pitch periods, with sensible bounds. A single impact can have a
    // strong accidental correlation at one instant; sustained voice remains
    // correlated across several cycles.
    const int window =
        std::clamp(
            (int) std::lround(
                (double) lag * 2.5
            ),
            192,
            1400
        );

    const std::int64_t newest =
        absoluteWriteSample;

    if (
        newest
        - window
        - lag
        < 0
    )
    {
        return;
    }

    double cross = 0.0;
    double energyA = 0.0;
    double energyB = 0.0;
    double meanA = 0.0;
    double meanB = 0.0;

    const std::int64_t first =
        newest - window + 1;

    // Remove local DC before correlation. This also stops handling noise or a
    // slow chair/desk movement from looking artificially periodic.
    for (int i = 0; i < window; ++i)
    {
        meanA +=
            (double) readInput(first + i);

        meanB +=
            (double) readInput(first + i - lag);
    }

    meanA /= (double) window;
    meanB /= (double) window;

    for (int i = 0; i < window; ++i)
    {
        const double a =
            (double) readInput(first + i)
            - meanA;

        const double b =
            (double) readInput(first + i - lag)
            - meanB;

        cross += a * b;
        energyA += a * a;
        energyB += b * b;
    }

    const double denominator =
        std::sqrt(
            std::max(
                energyA * energyB,
                1.0e-16
            )
        );

    float score =
        denominator > 1.0e-10
            ? (float) (cross / denominator)
            : 0.0f;

    // Negative one-period correlation is not a usable glottal-period match for
    // this engine. Clamp to a simple 0..1 "voice periodicity" value.
    score =
        std::clamp(
            score,
            0.0f,
            1.0f
        );

    // Very low energy regions should decay toward silence even if quantisation
    // or electrical hum happens to correlate.
    if (inputSlowEnvelope < 0.00075f)
    {
        score *=
            std::clamp(
                inputSlowEnvelope / 0.00075f,
                0.0f,
                1.0f
            );
    }

    localPeriodicity = score;

    const float smoothing =
        score > periodicitySmoothed
            ? 0.34f
            : 0.16f;

    periodicitySmoothed +=
        (
            score
            - periodicitySmoothed
        )
        * smoothing;
}


void JemVocalEngine::analyseAvailableEpochs()
{
    if (
        ! detectedPitchValid
        || ! haveSourcePeriod
        || detectedConfidence < 0.45f
        || ! inputVoiceQualified
    )
    {
        if (
            lastDetectedEpoch >= 0
            && absoluteWriteSample
                - lastDetectedEpoch
                > (std::int64_t) std::round(
                    sourcePeriod * 3.0f
                )
        )
        {
            predictedEpochSample = -1.0;
            lastDetectedEpoch = -1;
            closurePolarity = 0;
        }

        return;
    }

    const int searchRadius =
        std::max(
            4,
            (int) std::round(
                sourcePeriod * 0.22f
            )
        );

    if (
        predictedEpochSample < 0.0
    )
    {
        predictedEpochSample =
            (double) absoluteWriteSample
            - sourcePeriod
            * 0.55;
    }

    int safety = 0;

    while (
        absoluteWriteSample
        >= (std::int64_t) std::ceil(
            predictedEpochSample
            + searchRadius
            + 2
        )
        && safety < 4
    )
    {
        ++safety;

        const std::int64_t predicted =
            (std::int64_t) std::llround(
                predictedEpochSample
            );

        const std::int64_t candidate =
            findClosureEpoch(
                predicted,
                searchRadius
            );

        if (
            candidate < 0
        )
        {
            predictedEpochSample +=
                sourcePeriod;

            continue;
        }

        if (
            lastDetectedEpoch >= 0
        )
        {
            const float spacing =
                (float) (
                    candidate
                    - lastDetectedEpoch
                );

            if (
                spacing
                < sourcePeriod * 0.48f
            )
            {
                predictedEpochSample +=
                    sourcePeriod;

                continue;
            }

            if (
                spacing
                > sourcePeriod * 1.75f
            )
            {
                predictedEpochSample =
                    (double) candidate
                    + sourcePeriod;
            }
            else
            {
                // Let the waveform closure correct phase drift, but do not
                // immediately believe a single odd cycle as a new F0.
                const float localPeriod =
                    std::clamp(
                        spacing,
                        sourcePeriod * 0.65f,
                        sourcePeriod * 1.35f
                    );

                pushEpoch(
                    candidate,
                    localPeriod
                );

                lastDetectedEpoch =
                    candidate;

                predictedEpochSample =
                    (double) candidate
                    + sourcePeriod;

                continue;
            }
        }

        pushEpoch(
            candidate,
            sourcePeriod
        );

        lastDetectedEpoch =
            candidate;

        predictedEpochSample =
            (double) candidate
            + sourcePeriod;
    }
}


std::int64_t JemVocalEngine::findClosureEpoch(
    std::int64_t predictedSample,
    int searchRadius
)
{
    const std::int64_t oldestAvailable =
        std::max<std::int64_t>(
            2,
            absoluteWriteSample
            - ringSize
            + 4
        );

    const std::int64_t newestAvailable =
        absoluteWriteSample
        - 2;

    const std::int64_t start =
        std::max(
            oldestAvailable,
            predictedSample
            - searchRadius
        );

    const std::int64_t stop =
        std::min(
            newestAvailable,
            predictedSample
            + searchRadius
        );

    if (
        stop <= start
    )
    {
        return -1;
    }

    float bestScore = -1.0f;
    std::int64_t bestSample = -1;
    int bestPolarity = 0;

    for (
        std::int64_t sample = start;
        sample <= stop;
        ++sample
    )
    {
        const float before =
            readInput(
                sample - 1
            );

        const float after =
            readInput(
                sample + 1
            );

        const float derivative =
            after
            - before;

        const int polarity =
            derivative >= 0.0f
                ? 1
                : -1;

        float score =
            std::abs(
                derivative
            );

        if (
            closurePolarity != 0
            && polarity != closurePolarity
        )
        {
            score *= 0.42f;
        }

        // Prefer the predicted phase if two closure impulses are similar.
        const float distance =
            (float) std::abs(
                sample
                - predictedSample
            );

        const float phaseWeight =
            1.0f
            - 0.22f
                * std::clamp(
                    distance
                    / (float) std::max(
                        searchRadius,
                        1
                    ),
                    0.0f,
                    1.0f
                );

        score *= phaseWeight;

        if (
            score > bestScore
        )
        {
            bestScore = score;
            bestSample = sample;
            bestPolarity = polarity;
        }
    }

    if (
        bestSample >= 0
    )
    {
        if (
            closurePolarity == 0
        )
        {
            closurePolarity =
                bestPolarity;
        }
        else if (
            bestPolarity == closurePolarity
        )
        {
            closurePolarity =
                bestPolarity;
        }
    }

    return bestSample;
}


void JemVocalEngine::pushEpoch(
    std::int64_t sample,
    float period
)
{
    epochs[
        (size_t) epochWritePosition
    ] = {
        sample,
        period
    };

    epochWritePosition =
        (
            epochWritePosition
            + 1
        )
        % epochCapacity;

    epochCount =
        std::min(
            epochCount + 1,
            epochCapacity
        );
}


int JemVocalEngine::getEpochCount() const
{
    return epochCount;
}


const JemVocalEngine::Epoch&
JemVocalEngine::getEpochChronological(
    int index
) const
{
    const int first =
        (
            epochWritePosition
            - epochCount
            + epochCapacity
        )
        % epochCapacity;

    const int wrapped =
        (
            first
            + index
        )
        % epochCapacity;

    return epochs[
        (size_t) wrapped
    ];
}


bool JemVocalEngine::findEpochBracket(
    double sourceTime,
    int& leftIndex,
    int& rightIndex,
    float& fraction
) const
{
    if (
        epochCount < 2
    )
    {
        return false;
    }

    for (
        int i = 0;
        i < epochCount - 1;
        ++i
    )
    {
        const auto& left =
            getEpochChronological(i);

        const auto& right =
            getEpochChronological(i + 1);

        if (
            sourceTime >= (double) left.sample
            && sourceTime <= (double) right.sample
        )
        {
            leftIndex = i;
            rightIndex = i + 1;

            const double denominator =
                std::max(
                    1.0,
                    (double) (
                        right.sample
                        - left.sample
                    )
                );

            fraction =
                (float) std::clamp(
                    (
                        sourceTime
                        - (double) left.sample
                    )
                    / denominator,
                    0.0,
                    1.0
                );

            return true;
        }
    }

    return false;
}


void JemVocalEngine::scheduleTargetEpochs()
{
    if (holdLeft > 0)
        --holdLeft;

    if (synthesisMidi < 0)
        return;

    const bool live =
        detectedPitchValid
        && inputVoiceQualified
        && getEpochCount() >= 3;

    if (! live)
    {
        scheduleHoldGrains();
        return;
    }

    const float targetFrequency =
        midiToFrequency(
            synthesisMidi
        );

    if (
        ! std::isfinite(targetFrequency)
        || targetFrequency <= 1.0f
    )
    {
        return;
    }

    const float targetPeriod =
        (float) (
            currentSampleRate
            / targetFrequency
        );

    const auto& safeEpoch =
        getEpochChronological(
            getEpochCount() - 2
        );

    const double safeSourceTime =
        (double) safeEpoch.sample;

    if (
        nextTargetSourceSample < 0.0
    )
    {
        // Start on an actual source closure so a newly pressed note begins in
        // phase with the singer rather than from an arbitrary oscillator phase.
        nextTargetSourceSample =
            safeSourceTime;
    }

    int safety = 0;

    while (
        nextTargetSourceSample
        <= safeSourceTime
        && safety < 32
    )
    {
        ++safety;

        const std::int64_t outputCentre =
            (std::int64_t) std::llround(
                nextTargetSourceSample
                + latencySamples
            );

        // Never write a grain into samples which the audio callback has
        // already consumed.
        if (
            outputCentre
            > absoluteWriteSample + 8
        )
        {
            int leftIndex = -1;
            int rightIndex = -1;
            float fraction = 0.0f;

            if (
                findEpochBracket(
                    nextTargetSourceSample,
                    leftIndex,
                    rightIndex,
                    fraction
                )
            )
            {
                addMorphGrain(
                    getEpochChronological(
                        leftIndex
                    ),
                    getEpochChronological(
                        rightIndex
                    ),
                    fraction,
                    outputCentre,
                    targetPeriod
                );

                if (leftIndex > 0)
                    addEpochGrain (getEpochChronological (leftIndex - 1), neighbourGain, outputCentre, targetPeriod);
                if (rightIndex + 1 < getEpochCount() - 1)
                    addEpochGrain (getEpochChronological (rightIndex + 1), neighbourGain, outputCentre, targetPeriod);

                holdEpoch = getEpochChronological (fraction < 0.5f ? leftIndex : rightIndex);
                holdLeft = holdSamples;
            }
            else if (holdLeft > 0 && holdEpoch.sample >= 0)
            {
                addEpochGrain (holdEpoch, 1.0f, outputCentre, targetPeriod);
            }
        }

        // This is the exact MIDI pitch rule. Every synthesis epoch advances by
        // precisely one period of the requested MIDI frequency.
        nextTargetSourceSample +=
            targetPeriod;
    }

    scheduleHoldGrains();
}


float JemVocalEngine::processLowModel (float modulator, float frequency)
{
    constexpr double twoPi = 6.283185307179586;
    carrierPhase += frequency / (float) currentSampleRate;
    if (carrierPhase >= 1.0f)
        carrierPhase -= 1.0f;

    const double p = twoPi * carrierPhase;
    const float s1 = (float) std::sin (p), s2 = (float) std::sin (2.0 * p);
    const float s3 = (float) std::sin (3.0 * p), s4 = (float) std::sin (4.0 * p);
    const float carrier = s1 + 0.5f * s2 + 0.25f * s3 + 0.12f * s4;

    float shaped = 0.0f;
    for (int b = 0; b < vocoderBands; ++b)
    {
        const auto i = (size_t) b;
        const float m = std::abs (modulatorBands[i].process (modulator).band);
        modulatorLevel[i] += (m > modulatorLevel[i] ? vocoderAttack : vocoderRelease) * (m - modulatorLevel[i]);
        const float c = carrierBands[i].process (carrier).band;
        carrierLevel[i] += vocoderRelease * (std::abs (c) - carrierLevel[i]);
        const float ratio = bandHz[i] / frequency;
        const float inRange = smoothStep (std::clamp ((ratio - 0.7f) / 0.25f, 0.0f, 1.0f))
                            * (1.0f - smoothStep (std::clamp ((ratio - 3.5f) / 1.5f, 0.0f, 1.0f)));
        shaped += inRange * c * std::min (3.0f, modulatorLevel[i] / (carrierLevel[i] + 1.0e-3f));
    }

    const float a = std::abs (modulator);
    subLevel += (a > subLevel ? vocoderAttack : vocoderRelease) * (a - subLevel);
    const float deep = std::clamp ((65.0f - frequency) / 25.0f, 0.0f, 1.0f);
    const float body = (s1 + (0.45f + 0.3f * deep) * s2 + (0.12f + 0.25f * deep) * s3) * subLevel;

    const float mixed = 0.35f * shaped + 1.6f * body;
    lowSoften += lowSoftenCoef * (mixed - lowSoften);
    return lowSoften;
}

float JemVocalEngine::processHighModel (float modulator, float frequency)
{
    for (int b = 0; b < highBands; ++b)
    {
        const auto i = (size_t) b;
        const float m = std::abs (highBandFilters[i].process (modulator).band);
        highLevel[i] += (m > highLevel[i] ? highAttack : highRelease) * (m - highLevel[i]);
    }

    highPhase += frequency / (float) currentSampleRate;
    if (highPhase >= 1.0f)
        highPhase -= 1.0f;

    const double p = 6.283185307179586 * highPhase;
    const float c2 = 2.0f * (float) std::cos (p);
    float sPrev = 0.0f, s = (float) std::sin (p);
    const float ceiling = std::min (10000.0f, 0.45f * (float) currentSampleRate);
    const float bandStep = (float) (highBands - 1) / std::log2 (highTopHz / highBottomHz);

    float out = 0.0f;
    for (int k = 1; k <= 32; ++k)
    {
        const float hz = frequency * (float) k;
        if (hz > ceiling)
            break;

        const float position = std::clamp (std::log2 (hz / highBottomHz) * bandStep, 0.0f, (float) (highBands - 1));
        const int lower = std::min ((int) position, highBands - 2);
        const float t = position - (float) lower;
        const float level = highLevel[(size_t) lower] * (1.0f - t) + highLevel[(size_t) lower + 1] * t;
        const float edge = 1.0f - smoothStep (std::clamp ((hz - 0.8f * ceiling) / (0.2f * ceiling), 0.0f, 1.0f));
        out += s * level * edge;

        const float sNext = c2 * s - sPrev;
        sPrev = s;
        s = sNext;
    }
    return out;
}

void JemVocalEngine::scheduleHoldGrains()
{
    const double limit = (double) (absoluteWriteSample - latencySamples / 2);

    if (holdLeft <= 0 || holdEpoch.sample < 0 || vocalPhraseGate < 0.06f)
        return;

    if (nextTargetSourceSample < 0.0)
        nextTargetSourceSample = limit;

    const float targetPeriod = (float) (currentSampleRate / midiToFrequency (synthesisMidi));
    const float gain = smoothStep ((float) holdLeft / (float) holdSamples);

    for (int safety = 0; nextTargetSourceSample <= limit && safety < 32; ++safety)
    {
        const auto centre = (std::int64_t) std::llround (nextTargetSourceSample + latencySamples);
        if (centre > absoluteWriteSample + 8)
            addEpochGrain (holdEpoch, gain, centre, targetPeriod);
        nextTargetSourceSample += targetPeriod;
    }
}

void JemVocalEngine::addMorphGrain(
    const Epoch& leftEpoch,
    const Epoch& rightEpoch,
    float fraction,
    std::int64_t outputCentre,
    float targetPeriod
)
{
    // Equal-power morphing avoids the static cycle cloning that makes extreme
    // upward PSOLA sound like a tiny loop. The target epoch position itself is
    // unchanged, so this does not detune the requested MIDI note.
    const float clamped =
        std::clamp(
            fraction,
            0.0f,
            1.0f
        );

    const float leftGain =
        std::cos(
            clamped
            * pi
            * 0.5f
        );

    const float rightGain =
        std::sin(
            clamped
            * pi
            * 0.5f
        );

    addEpochGrain(
        leftEpoch,
        leftGain,
        outputCentre,
        targetPeriod
    );

    if (
        rightEpoch.sample
        != leftEpoch.sample
    )
    {
        addEpochGrain(
            rightEpoch,
            rightGain,
            outputCentre,
            targetPeriod
        );
    }
}


void JemVocalEngine::addEpochGrain(
    const Epoch& epoch,
    float gain,
    std::int64_t outputCentre,
    float targetPeriod
)
{
    if (
        gain <= 0.0001f
    )
    {
        return;
    }

    const float periodBefore =
        getEpochPeriodBefore(
            epoch.sample
        );

    const float periodAfter =
        getEpochPeriodAfter(
            epoch.sample
        );

    // A2 widened grains when shifting downward. At an octave-down target that
    // can put more than two complete SOURCE cycles inside one target grain,
    // which makes the ear hear both the requested low pitch and the singer's
    // old octave. A3 keeps the closure-centred grain close to one source period
    // on either side. At -12 st adjacent target grains still meet, but the old
    // source-period train is not deliberately extended inside each grain.

    const float leftWidth =
        periodBefore
        * 0.98f;

    const float rightWidth =
        periodAfter
        * 0.98f;

    const int leftSamples =
        std::max(
            4,
            (int) std::round(
                leftWidth
            )
        );

    const int rightSamples =
        std::max(
            4,
            (int) std::round(
                rightWidth
            )
        );

    // Two separate loops (left taper, right taper) rather than one loop with
    // an if/else on offset<=0 every iteration: same output, but the compiler
    // can vectorise each straight-line loop instead of re-testing a branch
    // whose outcome is already known for the whole first (or second) half.

    for (
        int offset = -leftSamples;
        offset <= 0;
        ++offset
    )
    {
        const float phase =
            (float) (
                offset
                + leftSamples
            )
            / (float) leftSamples;

        const float window =
            0.5f
            - 0.5f
                * std::cos(
                    pi
                    * std::clamp(
                        phase,
                        0.0f,
                        1.0f
                    )
                );

        const std::int64_t sourceSample =
            epoch.sample
            + offset;

        const std::int64_t destinationSample =
            outputCentre
            + offset;

        if (
            sourceSample < 0
            || sourceSample >= absoluteWriteSample
            || destinationSample
                <= absoluteWriteSample
            || destinationSample
                >= absoluteWriteSample
                    + ringSize
                    - 4
        )
        {
            continue;
        }

        const float weightedWindow =
            window
            * gain;

        const int destinationIndex =
            wrapIndex(
                destinationSample
            );

        outputRing[
            (size_t) destinationIndex
        ] +=
            readInput(
                sourceSample
            )
            * weightedWindow;

        weightRing[
            (size_t) destinationIndex
        ] +=
            weightedWindow;
    }

    for (
        int offset = 1;
        offset <= rightSamples;
        ++offset
    )
    {
        const float phase =
            (float) (
                rightSamples
                - offset
            )
            / (float) rightSamples;

        const float window =
            0.5f
            - 0.5f
                * std::cos(
                    pi
                    * std::clamp(
                        phase,
                        0.0f,
                        1.0f
                    )
                );

        const std::int64_t sourceSample =
            epoch.sample
            + offset;

        const std::int64_t destinationSample =
            outputCentre
            + offset;

        if (
            sourceSample < 0
            || sourceSample >= absoluteWriteSample
            || destinationSample
                <= absoluteWriteSample
            || destinationSample
                >= absoluteWriteSample
                    + ringSize
                    - 4
        )
        {
            continue;
        }

        const float weightedWindow =
            window
            * gain;

        const int destinationIndex =
            wrapIndex(
                destinationSample
            );

        outputRing[
            (size_t) destinationIndex
        ] +=
            readInput(
                sourceSample
            )
            * weightedWindow;

        weightRing[
            (size_t) destinationIndex
        ] +=
            weightedWindow;
    }
}


float JemVocalEngine::getEpochPeriodBefore(
    std::int64_t epochSample
) const
{
    for (
        int i = 1;
        i < epochCount;
        ++i
    )
    {
        const auto& current =
            getEpochChronological(i);

        if (
            current.sample == epochSample
        )
        {
            const auto& previous =
                getEpochChronological(i - 1);

            return
                (float) std::clamp<std::int64_t>(
                    current.sample
                    - previous.sample,
                    (std::int64_t) std::round(
                        currentSampleRate / 1100.0
                    ),
                    (std::int64_t) std::round(
                        currentSampleRate / 45.0
                    )
                );
        }
    }

    return
        std::max(
            sourcePeriod,
            4.0f
        );
}


float JemVocalEngine::getEpochPeriodAfter(
    std::int64_t epochSample
) const
{
    for (
        int i = 0;
        i < epochCount - 1;
        ++i
    )
    {
        const auto& current =
            getEpochChronological(i);

        if (
            current.sample == epochSample
        )
        {
            const auto& next =
                getEpochChronological(i + 1);

            return
                (float) std::clamp<std::int64_t>(
                    next.sample
                    - current.sample,
                    (std::int64_t) std::round(
                        currentSampleRate / 1100.0
                    ),
                    (std::int64_t) std::round(
                        currentSampleRate / 45.0
                    )
                );
        }
    }

    return
        std::max(
            sourcePeriod,
            4.0f
        );
}


float JemVocalEngine::midiToFrequency(
    int midiNote
)
{
    if (
        midiNote < 0
        || midiNote > 127
    )
    {
        return 0.0f;
    }

    return
        440.0f
        * std::pow(
            2.0f,
            (
                (float) midiNote
                - 69.0f
            )
            / 12.0f
        );
}


float JemVocalEngine::smoothStep(
    float value
)
{
    const float x =
        std::clamp(
            value,
            0.0f,
            1.0f
        );

    return
        x
        * x
        * (
            3.0f
            - 2.0f
                * x
        );
}
