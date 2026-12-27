#pragma once
#include <array>
#include <cstdint>
#include <vector>

class JemVocalEngine
{
public:
    JemVocalEngine() = default;
    void prepare (double sampleRate, int maximumBlockSize);
    void reset();
    void setTargetMidi (int midiNote);
    void setDetectedPitch (float frequencyHz, float confidence, bool valid);
    void setEnabled (bool shouldBeEnabled);
    void processBlock (const float* input, float* harmonyOutput, float* alignedDryOutput, int numSamples);
    int getLatencySamples() const;
    double getLatencyMilliseconds() const;

private:
    struct Epoch
    {
        std::int64_t sample = -1;
        float period = 0.0f;
    };

    static constexpr int epochCapacity = 256;

    struct Svf
    {
        struct Out
        {
            float low, band, high;
        };

        float g = 0.0f, k = 1.41421356f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, s1 = 0.0f, s2 = 0.0f;

        void clear() { s1 = s2 = 0.0f; }

        Out process (float x)
        {
            const float v3 = x - s2;
            const float v1 = a1 * s1 + a2 * v3;
            const float v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            return {v2, v1, x - k * v1 - v2};
        }
    };

    Svf inputHighPass, outputLowPass;
    static constexpr float lowModelStart = 48.0f, lowModelSpan = 14.0f;
    static constexpr int vocoderBands = 14;
    std::array<float, vocoderBands> bandHz{};
    float lowSoften = 0.0f, lowSoftenCoef = 0.0f, lowFrequency = 0.0f, glideCoef = 0.0f;
    std::array<Svf, vocoderBands> modulatorBands, carrierBands;
    std::array<float, vocoderBands> modulatorLevel{}, carrierLevel{};
    float vocoderAttack = 0.0f, vocoderRelease = 0.0f, carrierPhase = 0.0f, subLevel = 0.0f;
    float processLowModel (float modulator, float frequency);
    static constexpr float highModelStart = 64.0f, highModelSpan = 8.0f;
    static constexpr int highBands = 20;
    static constexpr float highBottomHz = 150.0f, highTopHz = 9000.0f;
    std::array<Svf, highBands> highBandFilters;
    std::array<float, highBands> highLevel{};
    float highAttack = 0.0f, highRelease = 0.0f, highPhase = 0.0f, highFrequency = 0.0f, highMix = 0.0f;
    float processHighModel (float modulator, float frequency);
    int wetHoldSamples = 0, wetHoldLeft = 0;
    Epoch holdEpoch;
    int holdSamples = 0, holdLeft = 0;
    float coverageSmoothed = 0.0f, coverageAttack = 0.0f, coverageRelease = 0.0f;
    int releaseSamples = 0, releaseLeft = 0, releaseMidi = -1, synthesisMidi = -1;
    static constexpr float neighbourGain = 0.7f;
    float voicedPower = 0.0f, inputPower = 0.0f, outputPower = 0.0f, bassMix = 0.0f;
    float matchGain = 1.0f, matchTarget = 1.0f, peakEnvelope = 0.0f, peakRelease = 0.0f;
    float levelCoef = 0.0f, matchSmooth = 0.0f, mixSmooth = 0.0f;
    int wrapIndex (std::int64_t absoluteSample) const;
    float readInput (std::int64_t absoluteSample) const;
    void clearPendingSynthesis (int numberOfSamples);
    void restartEpochTracking (float newPeriod, bool clearPendingAudio);
    void updateSourcePeriod();
    void updateLocalPeriodicity();
    void analyseAvailableEpochs();
    std::int64_t findClosureEpoch (std::int64_t predictedSample, int searchRadius);
    void pushEpoch (std::int64_t sample, float period);
    int getEpochCount() const;
    const Epoch& getEpochChronological (int index) const;
    bool findEpochBracket (double sourceTime, int& leftIndex, int& rightIndex, float& fraction) const;
    void scheduleTargetEpochs();
    void scheduleHoldGrains();
    void addMorphGrain (const Epoch& leftEpoch, const Epoch& rightEpoch, float fraction, std::int64_t outputCentre,
                        float targetPeriod);
    void addEpochGrain (const Epoch& epoch, float gain, std::int64_t outputCentre, float targetPeriod);
    float getEpochPeriodBefore (std::int64_t epochSample) const;
    float getEpochPeriodAfter (std::int64_t epochSample) const;
    static float midiToFrequency (int midiNote);
    static float smoothStep (float value);
    double currentSampleRate = 48000.0;
    int maximumExpectedBlockSize = 512;
    int latencySamples = 6144;
    int ringSize = 0;
    std::vector<float> inputRing;
    std::vector<float> outputRing;
    std::vector<float> weightRing;
    std::int64_t absoluteWriteSample = 0;
    float detectedFrequency = 0.0f;
    float detectedConfidence = 0.0f;
    bool detectedPitchValid = false;
    bool enabled = false;
    float lastGuideFrequency = 0.0f;
    float wetGain = 0.0f;
    float wetAttackStep = 0.001f;
    float wetReleaseStep = 0.004f;
    float consonantLowpassState = 0.0f;
    float consonantLowpassCoefficient = 0.8f;
    float broadbandEnvelope = 0.0f;
    float consonantEnvelope = 0.0f;
    float residualGate = 0.0f;
    float residualEnvelopeCoefficient = 0.99f;
    float inputFastEnvelope = 0.0f;
    float inputSlowEnvelope = 0.0f;
    float inputFastEnvelopeCoefficient = 0.95f;
    float inputSlowEnvelopeCoefficient = 0.999f;
    float voicedQualification = 0.0f;
    float voicedQualificationAttackStep = 0.001f;
    float voicedQualificationReleaseStep = 0.005f;
    int transientHoldSamples = 0;
    bool inputVoiceQualified = false;
    float localPeriodicity = 0.0f;
    float periodicitySmoothed = 0.0f;
    int periodicityCountdown = 0;
    int periodicityIntervalSamples = 96;
    float vocalPhraseGate = 0.0f;
    float vocalPhraseAttackStep = 0.001f;
    float vocalPhraseReleaseStep = 0.0002f;
    int targetMidi = -1;
    int previousTargetMidi = -1;
    float sourcePeriod = 480.0f;
    bool haveSourcePeriod = false;
    double predictedEpochSample = -1.0;
    std::int64_t lastDetectedEpoch = -1;
    int closurePolarity = 0;
    std::array<Epoch, epochCapacity> epochs{};
    int epochWritePosition = 0;
    int epochCount = 0;
    double nextTargetSourceSample = -1.0;
};
