JEM HARMONISER 0.50.0 - JEM VOICE ENGINE C1 LIVE

This branch returns to the usable A5 live engine and changes ONE subsystem:
voice qualification / background-noise rejection.

WHY

A5 was reasonably stable on held notes, but a chair bump or room noise could
still become ugly pitched audio while a MIDI key was held. The reason was that
A5 could trust an external F0-valid result plus amplitude, and its consonant
residual path could also open on high-frequency room noise.

C1 LIVE ADDS

1. Local waveform periodicity test
   The engine now measures normalized one-period autocorrelation directly from
   the microphone waveform at the detector's claimed F0. A sustained voiced
   sound should repeat strongly one period later. An impact/noise event usually
   should not.

2. Multi-cycle qualification
   Correlation is measured over roughly 2.5 source periods and smoothed before
   the epoch engine is allowed to synthesize.

3. Vocal phrase gate
   Consonant/breath residual is allowed only inside a recently qualified vocal
   phrase. A random chair/desk noise while the singer is silent cannot open the
   wet harmony path by itself.

4. A5 synthesis retained
   This is intentionally NOT a new timbre architecture. The epoch scheduling,
   octave reacquisition, generated-body gain and existing PSOLA-style voice are
   retained so we can judge the gating change independently.

INSTALL

unzip -o ~/Downloads/JemHarmoniser_0_50_JemVoiceEngine_C1_Live.zip -d ~/Desktop/JemHarmoniser

cd ~/Desktop/JemHarmoniser
rm -rf build
cmake -B build
cmake --build build
open "build/JemHarmoniser_artefacts/Jem Harmoniser.app"

UI CHECK

Pitch Engine: JEM VOICE ENGINE C1 LIVE

FIRST TEST

1. Hold one MIDI note and do not sing.
2. Bump the chair, tap the desk, move around, and make normal room noise.
3. The wet output should remain mostly silent rather than producing a pitched
   glitch.
4. Then sing a sustained "ah" and "hmm". The engine should open after a short
   qualification attack.
5. While singing one source note, move the MIDI target through several nearby
   notes and confirm the previous A5 stability is still present.

IMPORTANT

The periodicity gate is deliberately stricter than A5. If it rejects soft real
singing or takes too long to open, report that specifically. That is a threshold
problem we can tune without touching the synthesis engine.

This build does NOT claim to solve the timbre problem. Its purpose is to make
the live input gate trustworthy first. Once this is behaving, the next C-series
step changes the timbre subsystem while keeping this live qualification layer.
