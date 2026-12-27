#include "../Source/Audio/PitchDetector.h"
#include "../Source/Audio/JemVocalEngine.h"
#include "../Source/Audio/HarmonyFreeze.h"
#include "../Source/UpdateCheck.h"

#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

using V = std::vector<float>;

static int failures = 0;

static void check (bool ok, const char* name, double value)
{
    std::printf ("%s  %-44s %.2f\n", ok ? "pass" : "FAIL", name, value);
    failures += ok ? 0 : 1;
}

// SIGNALS

static V sing (double sr, double hz, double db, double seconds, double vibratoCents = 0.0)
{
    std::mt19937 rng (3);
    std::normal_distribution<float> n;
    const double formants[3][2] = { { 700, 90 }, { 1200, 110 }, { 2600, 160 } };
    double phase = 0, y[3][2] = {};
    V x ((size_t) (seconds * sr));
    double sum = 1e-12;
    for (size_t i = 0; i < x.size(); ++i)
    {
        phase += hz * std::pow (2.0, vibratoCents / 1200.0 * std::sin (6.2832 * 5.5 * (double) i / sr)) / sr;
        double in = 0.002 * n (rng);
        if (phase >= 1.0) { phase -= 1.0; in += 1.0; }
        double out = 0;
        for (int k = 0; k < 3; ++k)
        {
            const double r = std::exp (-3.14159 * formants[k][1] / sr), w = 6.28318 * formants[k][0] / sr;
            const double v = in + 2 * r * std::cos (w) * y[k][0] - r * r * y[k][1];
            y[k][1] = y[k][0]; y[k][0] = v; out += v;
        }
        x[i] = (float) out;
        sum += out * out;
    }
    const float g = (float) (std::pow (10.0, db / 20.0) / std::sqrt (sum / (double) x.size()));
    for (auto& v : x) v *= g;
    return x;
}

static V noise (double sr, double db, double seconds)
{
    std::mt19937 rng (7);
    std::normal_distribution<float> n (0.0f, (float) std::pow (10.0, db / 20.0));
    V x ((size_t) (seconds * sr));
    for (auto& v : x) v = n (rng);
    return x;
}

static double rmsDb (const V& x, double sr, double a, double b)
{
    double s = 0; int n = 0;
    for (size_t i = (size_t) (a * sr); i < (size_t) (b * sr) && i < x.size(); ++i, ++n) s += (double) x[i] * x[i];
    return 10 * std::log10 (s / std::max (n, 1) + 1e-14);
}

static double toneShare (const V& x, double sr, double a, double seconds, double hz, int harmonics = 24)
{
    const size_t s = (size_t) (a * sr), n = (size_t) (seconds * sr);
    double total = 1e-14, tones = 0;
    V w (n);
    for (size_t i = 0; i < n; ++i)
    {
        w[i] = (float) ((0.5 - 0.5 * std::cos (6.283185307 * (double) i / (double) n)) * x[s + i]);
        total += (double) w[i] * w[i];
    }
    for (int k = 1; k <= harmonics && k * hz < 0.45 * sr; ++k)
        for (int d = -2; d <= 2; ++d)
        {
            const double step = 6.283185307 * (k * hz + d / seconds) / sr;
            double re = 0, im = 0;
            for (size_t i = 0; i < n; ++i) { re += w[i] * std::cos (step * (double) i); im += w[i] * std::sin (step * (double) i); }
            tones += 2.0 * (re * re + im * im) / (double) n;
        }
    return 100.0 * tones / total;
}

static double midiHz (int m) { return 440.0 * std::pow (2.0, (m - 69) / 12.0); }

// RIG: mirrors the four-voice mix in Main.cpp

struct Rig
{
    std::array<JemVocalEngine, 4> voices;
    std::array<V, 2> scratch;
    Rig (double sr, int block)
    {
        for (auto& v : voices) v.prepare (sr, block);
        for (auto& s : scratch) s.assign ((size_t) block, 0.0f);
    }
    void process (const float* in, float* out, int n, const std::vector<int>& notes, float hz)
    {
        std::fill (out, out + n, 0.0f);
        for (size_t v = 0; v < voices.size(); ++v)
        {
            const int note = v < notes.size() ? notes[v] : -1;
            voices[v].setDetectedPitch (hz, hz > 0 ? 0.95f : 0.0f, hz > 0);
            voices[v].setTargetMidi (note);
            voices[v].setEnabled (note >= 0);
            voices[v].processBlock (in, scratch[0].data(), scratch[1].data(), n);
            for (int i = 0; i < n; ++i) out[i] += scratch[0][(size_t) i];
        }
        const float scale = 1.0f / std::sqrt ((float) std::max<size_t> (1, notes.size()));
        for (int i = 0; i < n; ++i) out[i] *= scale;
    }
};

template <typename Notes>
static V render (const V& x, double sr, int block, float hz, Notes notesAt)
{
    Rig rig (sr, block);
    V out (x.size());
    for (size_t p = 0; p + (size_t) block <= x.size(); p += (size_t) block)
        rig.process (x.data() + p, out.data() + p, block, notesAt ((double) p / sr), hz);
    return out;
}

static bool finite (const V& x) { return std::all_of (x.begin(), x.end(), [] (float v) { return std::isfinite (v); }); }
static double peak (const V& x) { float m = 0; for (float v : x) m = std::max (m, std::abs (v)); return m; }

// TESTS

static void testDetector (double sr)
{
        for (double hz : { 82.0, 110.0, 165.0, 220.0, 330.0, 440.0, 660.0, 880.0 })
        {
            PitchDetector d;
            d.prepare (sr);
            const V x = sing (sr, hz, -24, 1.0, 20);
            int good = 0, total = 0;
            for (size_t p = 0; p + 256 <= x.size(); p += 256)
            {
                d.pushSamples (x.data() + p, 256);
                juce::Thread::sleep (3);
                const auto r = d.getLatestResult();
                if (p > x.size() / 3) { ++total; good += r.valid && std::abs (1200 * std::log2 (r.frequency / hz)) < 60 ? 1 : 0; }
            }
            char name[64]; std::snprintf (name, sizeof name, "detector %.0f Hz at %.0f kHz, %% correct", hz, sr / 1000);
            check (100.0 * good / total > 90, name, 100.0 * good / total);
        }
}

static void testNotes()
{
    for (double hz : { 110.0, 220.0, 440.0 })
    {
        double low = 0, high = -200;
        for (int midi : { 28, 33, 40, 45, 48, 52, 57, 60, 64, 69, 72, 76, 81, 88, 96 })
        {
            const V out = render (sing (48000, hz, -24, 1.6), 48000, 256, (float) hz, [=] (double) { return std::vector<int> { midi }; });
            const double level = rmsDb (out, 48000, 0.8, 1.5), share = toneShare (out, 48000, 0.9, 0.4, midiHz (midi));
            char name[64]; std::snprintf (name, sizeof name, "sing %.0f play %d: %% on pitch (%.1f dB)", hz, midi, level);
            check (share > 80, name, share);
            low = std::min (low, level); high = std::max (high, level);
        }
        char name[64]; std::snprintf (name, sizeof name, "sing %.0f: level spread over all notes, dB", hz);
        check (high - low < 6, name, high - low);
    }
}

static void testRates()
{
    for (double sr : { 16000.0, 24000.0, 44100.0, 48000.0 })
        for (int block : { 32, 480, 1024 })
        {
            const V out = render (sing (sr, 220, -24, 1.5), sr, block, 220, [] (double) { return std::vector<int> { 60 }; });
            char name[64]; std::snprintf (name, sizeof name, "%.0f Hz, block %d: %% on pitch", sr, block);
            const double share = toneShare (out, sr, 0.8, 0.4, midiHz (60));
            check (finite (out) && share > 80, name, share);
        }
}

static void testChordsAndRelease()
{
    const V x = sing (48000, 220, -24, 2.5);
    const std::vector<int> chord { 48, 60, 64, 67 };
    const V out = render (x, 48000, 256, 220, [&] (double t) { return t < 1.5 ? chord : std::vector<int> {}; });
    for (int m : chord)
    {
        char name[64]; std::snprintf (name, sizeof name, "chord note %d present, %% of energy", m);
        const double share = toneShare (out, 48000, 0.8, 0.5, midiHz (m), 6);
        check (share > 5, name, share);
    }
    check (rmsDb (out, 48000, 1.9, 2.4) < -70, "silent after note off, dB", rmsDb (out, 48000, 1.9, 2.4));
    const V loud = render (sing (48000, 220, -6, 2.0), 48000, 256, 220, [&] (double) { return chord; });
    check (finite (loud) && peak (loud) < 1.8, "loud chord peak before mixer", peak (loud));
    const V moves = render (x, 48000, 256, 220, [] (double t) { return std::vector<int> { 55 + (int) (t / 0.15) % 12 }; });
    double worst = 0;
    for (double t = 0.6; t < 2.4; t += 0.005) worst = std::min (worst, rmsDb (moves, 48000, t, t + 0.01) - rmsDb (moves, 48000, 0.6, 2.4));
    check (worst > -15, "deepest dip in quick note changes, dB", worst);
}

static void testQuietAndNoise()
{
    for (double db : { -24.0, -40.0, -50.0 })
    {
        const V out = render (sing (48000, 220, db, 1.5), 48000, 256, 220, [] (double) { return std::vector<int> { 60 }; });
        char name[64]; std::snprintf (name, sizeof name, "singing at %.0f dB heard, dB", db);
        check (rmsDb (out, 48000, 0.8, 1.4) > db - 10, name, rmsDb (out, 48000, 0.8, 1.4));
    }
    for (double db : { -60.0, -40.0, -25.0 })
    {
        const V x = noise (48000, db, 1.5);
        PitchDetector d; d.prepare (48000);
        Rig rig (48000, 256);
        V out (x.size());
        for (size_t p = 0; p + 256 <= x.size(); p += 256)
        {
            d.pushSamples (x.data() + p, 256);
            juce::Thread::sleep (3);
            const auto r = d.getLatestResult();
            rig.process (x.data() + p, out.data() + p, 256, { 60 }, r.valid ? r.frequency : 0.0f);
        }
        char name[64]; std::snprintf (name, sizeof name, "room noise at %.0f dB stays silent, dB", db);
        check (rmsDb (out, 48000, 0.3, 1.4) < -70, name, rmsDb (out, 48000, 0.3, 1.4));
    }
}

static void testFreeze()
{
    HarmonyFreeze freeze;
    freeze.prepare (48000, 256);
    V x (48000 * 3), out (x.size());
    for (size_t i = 0; i < 48000; ++i) x[i] = 0.2f * (float) std::sin (6.283185307 * 220 * (double) i / 48000);
    for (size_t p = 0; p + 256 <= x.size(); p += 256)
        freeze.processBlock (x.data() + p, out.data() + p, 256, true, 57, p >= 24000 && p < 96000);
    check (rmsDb (out, 48000, 1.2, 1.9) > -20, "pedal holds after singer stops, dB", rmsDb (out, 48000, 1.2, 1.9));
    check (rmsDb (out, 48000, 2.2, 2.9) < -90, "pedal up releases, dB", rmsDb (out, 48000, 2.2, 2.9));
    double gap = 0;
    for (double t = 0.95; t < 1.2; t += 0.005) gap = std::min (gap, rmsDb (out, 48000, t, t + 0.005) + 17);
    std::printf ("known fault  gap when hold takes over, dB        %.2f\n", gap);
}

static void testSpeed()
{
    const V x = sing (48000, 220, -24, 10.0);
    Rig rig (48000, 128);
    V out (128);
    double worst = 0;
    const auto start = std::chrono::steady_clock::now();
    for (size_t p = 0; p + 128 <= x.size(); p += 128)
    {
        const auto t = std::chrono::steady_clock::now();
        rig.process (x.data() + p, out.data(), 128, { 40, 60, 72, 84 }, 220);
        worst = std::max (worst, std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count());
    }
    const double load = 10.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    check (load < 30, "four voices, % of one core", load);
    check (worst < 2.0, "slowest 128 block, ms (limit 2.67)", worst);
}

static void testUpdate()
{
    check (UpdateCheck::isNewer ("v0.52.0", "0.51.0"), "newer version prompts", 1);
    check (UpdateCheck::isNewer ("v0.51.10", "0.51.9"), "0.51.10 beats 0.51.9", 1);
    check (UpdateCheck::isNewer ("v1.0", "0.99.9"), "1.0 beats 0.99.9", 1);
    check (! UpdateCheck::isNewer ("v0.51.0", "0.51.0"), "same version stays quiet", 1);
    check (! UpdateCheck::isNewer ("v0.50.9", "0.51.0"), "older version stays quiet", 1);
    check (! UpdateCheck::isNewer ("", "0.51.0"), "bad reply stays quiet", 1);
}

int main (int argc, char** argv)
{
    const juce::String only (argc > 1 ? argv[1] : "");
    const auto run = [&] (const char* name, auto test) { if (only.isEmpty() || only == name) test(); };
    run ("detector16", [] { testDetector (16000); });
    run ("detector44", [] { testDetector (44100); });
    run ("detector48", [] { testDetector (48000); });
    run ("notes", testNotes);
    run ("rates", testRates);
    run ("chords", testChordsAndRelease);
    run ("noise", testQuietAndNoise);
    run ("freeze", testFreeze);
    run ("update", testUpdate);
    run ("speed", testSpeed);
    return failures == 0 ? 0 : 1;
}
