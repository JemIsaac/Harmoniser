#include <JuceHeader.h>
#include "Audio/PitchDetector.h"
#include "Audio/JemVocalEngine.h"
#include "Audio/HarmonyFreeze.h"
#include "UpdateCheck.h"
#include <array>
#include <atomic>
#include <set>
#include <vector>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

// TYPING KEYBOARD
class TypingKeyboard : public juce::Component, public juce::KeyListener, private juce::MidiKeyboardState::Listener
{
public:
    std::function<void (const juce::MidiMessage&)> onMidi;

    TypingKeyboard() : keyboard (state, juce::MidiKeyboardComponent::horizontalKeyboard)
    {
        state.addListener (this);
        keyboard.clearKeyMappings();
        keyboard.setWantsKeyboardFocus (false);
        keyboard.setAvailableRange (21, 108);
        addAndMakeVisible (keyboard);
        sustainButton.setClickingTogglesState (true);
        sustainButton.setWantsKeyboardFocus (false);
        sustainButton.setColour (juce::TextButton::buttonColourId, juce::Colour (45, 47, 54));
        sustainButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (70, 170, 120));
        sustainButton.onClick = [this] { sendSustain (sustainButton.getToggleState()); };
        addAndMakeVisible (sustainButton);
        hint.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
        addAndMakeVisible (hint);
        setOctave (4);
        setWantsKeyboardFocus (true);
        setSize (760, 190);
    }

    ~TypingKeyboard() override { state.removeListener (this); }

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
        if (c == 'z' || c == 'x')
        {
            releaseTypedNotes();
            setOctave (octave + (c == 'x' ? 1 : -1));
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::tabKey)
        {
            sustainButton.setToggleState (! sustainButton.getToggleState(), juce::sendNotification);
            return true;
        }
        return layout.indexOfChar (c) >= 0;
    }

    bool keyStateChanged (bool, juce::Component*) override
    {
        bool used = false;
        for (int i = 0; i < layout.length(); ++i)
        {
            const bool down = juce::KeyPress::isKeyCurrentlyDown (layout[i]);
            const int note = octave * 12 + i;
            if (down != typedDown[(size_t)i])
            {
                typedDown[(size_t)i] = down;
                typedNote[(size_t)i] = down ? note : typedNote[(size_t)i];
                if (down)
                    state.noteOn (1, note, 0.8f);
                else
                    state.noteOff (1, typedNote[(size_t)i], 0.0f);
                used = true;
            }
        }
        return used;
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (24, 25, 29)); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        auto top = area.removeFromTop (30);
        sustainButton.setBounds (top.removeFromLeft (110));
        top.removeFromLeft (12);
        hint.setBounds (top);
        area.removeFromTop (8);
        keyboard.setBounds (area);
    }

private:
    void handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity) override
    {
        if (onMidi)
            onMidi (juce::MidiMessage::noteOn (channel, note, velocity));
    }

    void handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float) override
    {
        if (onMidi)
            onMidi (juce::MidiMessage::noteOff (channel, note));
    }

    void sendSustain (bool down)
    {
        if (onMidi)
            onMidi (juce::MidiMessage::controllerEvent (1, 64, down ? 127 : 0));
    }

    void releaseTypedNotes()
    {
        for (size_t i = 0; i < typedDown.size(); ++i)
            if (typedDown[i])
            {
                state.noteOff (1, typedNote[i], 0.0f);
                typedDown[i] = false;
            }
    }

    void setOctave (int o)
    {
        octave = std::clamp (o, 1, 7);
        keyboard.setLowestVisibleKey (std::clamp (octave * 12 - 12, 21, 72));
        hint.setText ("A = C" + juce::String (octave - 1) + "   A-' white, W E T Y U O P black   Z / X octave   Tab sustain",
                      juce::dontSendNotification);
    }

    const juce::String layout{"awsedftgyhujkolp;'"};
    std::array<bool, 18> typedDown{};
    std::array<int, 18> typedNote{};
    juce::MidiKeyboardState state;
    juce::MidiKeyboardComponent keyboard;
    juce::TextButton sustainButton{"Sustain"};
    juce::Label hint;
    int octave = 4;
};

class KeyboardWindow : public juce::DocumentWindow
{
public:
    explicit KeyboardWindow (std::function<void (const juce::MidiMessage&)> sendMidi)
        : juce::DocumentWindow ("Keyboard", juce::Colour (24, 25, 29), juce::DocumentWindow::closeButton)
    {
        keys = new TypingKeyboard();
        keys->onMidi = std::move (sendMidi);
        setContentOwned (keys, true);
        addKeyListener (keys);
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight());
    }

    ~KeyboardWindow() override { removeKeyListener (keys); }

    TypingKeyboard* getKeys() const { return keys; }

    void show()
    {
        setVisible (true);
        toFront (true);
        keys->grabKeyboardFocus();
    }

    void closeButtonPressed() override { setVisible (false); }

private:
    TypingKeyboard* keys = nullptr;
};

// MAIN COMPONENT
class MainComponent : public juce::AudioAppComponent,
                      public juce::MidiInputCallback,
                      private juce::Timer,
                      private juce::ChangeListener
{
public:
    MainComponent()
    {
        setSize (460, 300);
        for (auto& target : harmonyVoiceTargets)
        {
            target.store (-1);
        }
        loadSavedSettings();

        // AUDIO
        setAudioChannels (2, 2, savedAudioState.get());
        deviceManager.addChangeListener (this);
        enforceFixedAudioConfiguration();

        // MIDI
        refreshMidiInputs();
        midiConnection = juce::MidiDeviceListConnection::make ([this] { refreshMidiInputs(); });

        // I/O
        audioSettingsButton.setButtonText ("I/O");
        audioSettingsButton.onClick = [this] { showAudioSettings(); };
        addAndMakeVisible (audioSettingsButton);
        keyboardWindow =
            std::make_unique<KeyboardWindow> ([this] (const juce::MidiMessage& m) { handleIncomingMidiMessage (nullptr, m); });
        addKeyListener (keyboardWindow->getKeys());
        setWantsKeyboardFocus (true);
        keyboardButton.setButtonText ("Keys");
        keyboardButton.onClick = [this] { toggleKeyboard(); };
        addAndMakeVisible (keyboardButton);
        saveDefaultsButton.setButtonText ("Save");
        saveDefaultsButton.onClick = [this] { saveDefaults(); };
        addAndMakeVisible (saveDefaultsButton);
        monitorMuteButton.setButtonText ("Mute");
        monitorMuteButton.setClickingTogglesState (true);
        monitorMuteButton.onClick = [this] { monitorMuted.store (monitorMuteButton.getToggleState()); };
        addAndMakeVisible (monitorMuteButton);

        // LEVELS
        configureLevelSlider (dryLevelSlider, savedDryLevel);
        dryLevelDb.store ((float)savedDryLevel);
        dryLevelSlider.onValueChange = [this] { dryLevelDb.store ((float)dryLevelSlider.getValue()); };
        addAndMakeVisible (dryLevelSlider);
        configureLevelSlider (harmonyLevelSlider, savedHarmonyLevel);
        harmonyLevelDb.store ((float)savedHarmonyLevel);
        harmonyLevelSlider.onValueChange = [this] { harmonyLevelDb.store ((float)harmonyLevelSlider.getValue()); };
        addAndMakeVisible (harmonyLevelSlider);

        // COLOURS
        const auto buttonColour = juce::Colour (45, 47, 54);
        audioSettingsButton.setColour (juce::TextButton::buttonColourId, buttonColour);
        saveDefaultsButton.setColour (juce::TextButton::buttonColourId, buttonColour);
        monitorMuteButton.setColour (juce::TextButton::buttonColourId, buttonColour);
        keyboardButton.setColour (juce::TextButton::buttonColourId, buttonColour);
        startTimerHz (30);
    }

    ~MainComponent() override
    {
        midiConnection.reset();
        midiInputs.clear();
        removeKeyListener (keyboardWindow->getKeys());
        keyboardWindow.reset();
        stopTimer();
        deviceManager.removeChangeListener (this);
        shutdownAudio();
    }

    // PREPARE
    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override
    {
        currentSampleRate.store (sampleRate);
        fixedSampleRateActive.store (isSupportedRate (sampleRate));
        currentBufferSize.store (samplesPerBlockExpected);
        const int harmonyBufferSize = juce::jmax (samplesPerBlockExpected, 64);
        harmonyBuffer.assign (harmonyBufferSize, 0.0f);
        alignedDryBuffer.assign (harmonyBufferSize, 0.0f);
        pitchDetector.prepare (sampleRate);
        for (auto& v : extraVoices)
            v.prepare (sampleRate, samplesPerBlockExpected);
        voiceScratch.assign (harmonyBufferSize, 0.0f);
        dryScratch.assign (harmonyBufferSize, 0.0f);
        voiceScale.reset (sampleRate, 0.08);
        voiceScale.setCurrentAndTargetValue (1.0f);
        jemVocalEngine.prepare (sampleRate, samplesPerBlockExpected);
        harmonyFreeze.prepare (sampleRate, samplesPerBlockExpected);
        smoothedDryGain.reset (sampleRate, 0.015);
        smoothedDryGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (dryLevelDb.load()));
        smoothedHarmonyGain.reset (sampleRate, 0.015);
        smoothedHarmonyGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (harmonyLevelDb.load()));
    }

    // AUDIO CALLBACK
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& bufferToFill) override
    {
        auto* buffer = bufferToFill.buffer;
        if (buffer == nullptr)
        {
            return;
        }
        const int startSample = bufferToFill.startSample;
        const int numSamples = bufferToFill.numSamples;
        const int numChannels = buffer->getNumChannels();
        if (numChannels < 1)
        {
            return;
        }
        const juce::ScopedNoDenormals noDenormals;
        if (numSamples > (int)harmonyBuffer.size())
        {
            bufferToFill.clearActiveBufferRegion();
            return;
        }
        const float* input = buffer->getReadPointer (0, startSample);

        // INPUT METER
        const float peak = buffer->getMagnitude (0, startSample, numSamples);
        inputLevel.store (peak);

        // PITCH DETECTOR
        pitchDetector.pushSamples (input, numSamples);
        const auto pitch = pitchDetector.getLatestResult();

        // JEM VOICE ENGINE
        const int targetMidi = harmonyTargetMidi.load();
        jemVocalEngine.setDetectedPitch (pitch.frequency, pitch.confidence, pitch.valid);
        const int firstTarget = harmonyVoiceTargets[0].load();
        jemVocalEngine.setTargetMidi (firstTarget);
        jemVocalEngine.setEnabled (firstTarget >= 0);
        int activeVoices = firstTarget >= 0 ? 1 : 0;
        for (size_t v = 0; v < extraVoices.size(); ++v)
        {
            const int t = harmonyVoiceTargets[v + 1].load();
            extraVoices[v].setDetectedPitch (pitch.frequency, pitch.confidence, pitch.valid);
            extraVoices[v].setTargetMidi (t);
            extraVoices[v].setEnabled (t >= 0);
            activeVoices += t >= 0 ? 1 : 0;
        }
        if (numSamples <= (int)harmonyBuffer.size() && numSamples <= (int)alignedDryBuffer.size())
        {
            jemVocalEngine.processBlock (input, harmonyBuffer.data(), alignedDryBuffer.data(), numSamples);
            for (auto& v : extraVoices)
            {
                v.processBlock (input, voiceScratch.data(), dryScratch.data(), numSamples);
                for (int i = 0; i < numSamples; ++i)
                    harmonyBuffer[(size_t)i] += voiceScratch[(size_t)i];
            }
            voiceScale.setTargetValue (1.0f / std::sqrt ((float)std::max (1, activeVoices)));
            for (int i = 0; i < numSamples; ++i)
                harmonyBuffer[(size_t)i] *= voiceScale.getNextValue();
        }
        else
        {
            std::fill (harmonyBuffer.begin(), harmonyBuffer.end(), 0.0f);
            std::fill (alignedDryBuffer.begin(), alignedDryBuffer.end(), 0.0f);
        }

        // HARMONY FREEZE / SUSTAIN
        harmonyFreeze.processBlock (harmonyBuffer.data(), harmonyBuffer.data(), numSamples, targetMidi >= 0, targetMidi,
                                    sustainActive);
        smoothedDryGain.setTargetValue (monitorMuted.load() ? 0.0f : juce::Decibels::decibelsToGain (dryLevelDb.load()));
        smoothedHarmonyGain.setTargetValue (monitorMuted.load() ? 0.0f : juce::Decibels::decibelsToGain (harmonyLevelDb.load()));

        // OUTPUT
        for (int i = 0; i < numSamples; ++i)
        {
            const float dryGain = smoothedDryGain.getNextValue();
            const float harmonyGain = smoothedHarmonyGain.getNextValue();
            const float dry = alignedDryBuffer[(size_t)i] * dryGain;
            const float harmony = harmonyBuffer[(size_t)i] * harmonyGain;
            const float outputLeft = dry + harmony;
            const float outputRight = dry + harmony;
            buffer->setSample (0, startSample + i, outputLeft);
            if (numChannels >= 2)
            {
                buffer->setSample (1, startSample + i, outputRight);
            }
        }
    }

    void releaseResources() override
    {
        pitchDetector.reset();
        jemVocalEngine.reset();
        for (auto& v : extraVoices)
            v.reset();
        harmonyFreeze.reset();
    }

    // MIDI
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message) override
    {
        const juce::ScopedLock lock (midiLock);
        if (message.isNoteOn() && message.getVelocity() > 0.0f)
        {
            const int note = message.getNoteNumber();
            heldNotes.insert (note);
            if (sustainActive)
            {
                sustainedNotes.insert (note);
            }
            lastMidiNote = note;
            updateHarmonyTargets();
        }
        else if (message.isNoteOff())
        {
            const int note = message.getNoteNumber();
            heldNotes.erase (note);
            if (! sustainActive)
            {
                sustainedNotes.clear();
            }
            if (heldNotes.empty())
            {
                lastMidiNote = -1;
            }
            else
            {
                lastMidiNote = *heldNotes.rbegin();
            }
            updateHarmonyTargets();
        }
        else if (message.isController() && message.getControllerNumber() == 64)
        {
            const bool newState = message.getControllerValue() >= 64;
            if (newState && ! sustainActive)
            {
                sustainActive = true;
                sustainedNotes.clear();
                sustainedNotes.insert (heldNotes.begin(), heldNotes.end());
            }
            else if (! newState && sustainActive)
            {
                sustainActive = false;
                sustainedNotes.clear();
            }
            updateHarmonyTargets();
        }
    }

    // MIDI DEVICES
    void refreshMidiInputs()
    {
        const auto devices = juce::MidiInput::getAvailableDevices();
        const auto listed = [&] (const juce::String& id)
        { return std::any_of (devices.begin(), devices.end(), [&] (const auto& d) { return d.identifier == id; }); };
        for (int i = midiInputs.size(); --i >= 0;)
        {
            if (! listed (midiInputs[i]->getIdentifier()))
            {
                midiInputs.remove (i);
                const juce::ScopedLock lock (midiLock);
                heldNotes.clear();
                sustainedNotes.clear();
                sustainActive = false;
                updateHarmonyTargets();
            }
        }
        for (const auto& device : devices)
        {
            if (std::any_of (midiInputs.begin(), midiInputs.end(),
                             [&] (const auto* m) { return m->getIdentifier() == device.identifier; }))
                continue;
            if (auto input = juce::MidiInput::openDevice (device.identifier, this))
            {
                input->start();
                midiInputs.add (input.release());
            }
        }
    }

    // HARMONY TARGETS
    void updateHarmonyTargets()
    {
        const std::set<int>& activeNotes = sustainActive ? sustainedNotes : heldNotes;
        std::array<int, maximumHarmonyVoices> next;
        for (size_t v = 0; v < next.size(); ++v)
        {
            const int current = harmonyVoiceTargets[v].load();
            next[v] = activeNotes.count (current) > 0 ? current : -1;
        }
        for (const int note : activeNotes)
        {
            if (std::find (next.begin(), next.end(), note) != next.end())
                continue;
            const auto freeVoice = std::find (next.begin(), next.end(), -1);
            if (freeVoice == next.end())
                break;
            *freeVoice = note;
        }
        for (size_t v = 0; v < next.size(); ++v)
            harmonyVoiceTargets[v].store (next[v]);
        if (activeNotes.empty())
        {
            harmonyTargetMidi.store (-1);
            return;
        }
        harmonyTargetMidi.store (*activeNotes.rbegin());
    }

    // SLIDER CONFIG
    void configureLevelSlider (juce::Slider& slider, double initialValue)
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
        slider.setRange (-60.0, 12.0, 0.1);
        slider.setTextValueSuffix (" dB");
        slider.setValue (initialValue, juce::dontSendNotification);
        slider.setColour (juce::Slider::trackColourId, juce::Colour (90, 180, 255));
        slider.setColour (juce::Slider::thumbColourId, juce::Colours::white);
    }

    // LAYOUT
    void resized() override
    {
        const int margin = 16;
        const int width = getWidth() - margin * 2;
        meterBounds = juce::Rectangle<int> (margin, 16, width, 18);
        statusBounds = juce::Rectangle<int> (margin, 44, width, 22);
        dryLevelSlider.setBounds (margin + 64, 88, width - 64, 26);
        harmonyLevelSlider.setBounds (margin + 64, 122, width - 64, 26);
        const int buttonY = 168;
        const int buttonHeight = 32;
        const int buttonGap = 10;
        const int buttonWidth = (width - buttonGap * 3) / 4;
        monitorMuteButton.setBounds (margin, buttonY, buttonWidth, buttonHeight);
        audioSettingsButton.setBounds (margin + buttonWidth + buttonGap, buttonY, buttonWidth, buttonHeight);
        keyboardButton.setBounds (margin + (buttonWidth + buttonGap) * 2, buttonY, buttonWidth, buttonHeight);
        saveDefaultsButton.setBounds (margin + (buttonWidth + buttonGap) * 3, buttonY, buttonWidth, buttonHeight);
    }

    void toggleKeyboard()
    {
        if (keyboardWindow->isVisible())
            keyboardWindow->setVisible (false);
        else
            keyboardWindow->show();
    }

    // PAINT
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (17, 18, 21));

        // INPUT METER
        g.setColour (juce::Colour (45, 47, 53));
        g.fillRoundedRectangle (meterBounds.toFloat(), 4.0f);
        const float visualLevel = juce::jlimit (0.0f, 1.0f, displayedInputLevel);
        juce::Colour meterColour = juce::Colour (70, 205, 120);
        if (visualLevel > 0.80f)
        {
            meterColour = juce::Colours::orange;
        }
        if (visualLevel > 0.95f)
        {
            meterColour = juce::Colours::red;
        }
        g.setColour (meterColour);
        g.fillRoundedRectangle (meterBounds.getX(), (float)meterBounds.getY(), meterBounds.getWidth() * visualLevel,
                                (float)meterBounds.getHeight(), 4.0f);

        // STATUS LINE
        int currentTarget;
        bool sustainIsOn;
        {
            const juce::ScopedLock lock (midiLock);
            sustainIsOn = sustainActive;
        }
        currentTarget = harmonyTargetMidi.load();
        juce::String statusText;
        statusText += "IN  ";
        statusText += displayedPitchValid ? getNoteName (displayedMidiNote) : juce::String ("--");
        statusText += "     OUT  ";
        statusText += currentTarget >= 0 ? getNoteName (currentTarget) : juce::String ("--");
        statusText += "     LAT  ";
        statusText += juce::String (jemVocalEngine.getLatencyMilliseconds(), 0) + " ms";
        g.setColour (juce::Colours::white);
        g.setFont (16.0f);
        g.drawText (statusText, statusBounds, juce::Justification::centredLeft);
        const float dotDiameter = 10.0f;
        juce::Rectangle<float> dot ((float)statusBounds.getRight() - dotDiameter,
                                    (float)statusBounds.getCentreY() - dotDiameter / 2.0f, dotDiameter, dotDiameter);
        g.setColour (sustainIsOn ? juce::Colour (90, 220, 135) : juce::Colour (60, 63, 70));
        g.fillEllipse (dot);

        // AUDIO FORMAT WARNING
        if (currentSampleRate.load() > 0.0 && ! fixedSampleRateActive.load())
        {
            g.setColour (juce::Colours::red);
            g.setFont (13.0f);
            g.drawText ("Set the audio device to 16-48 kHz in I/O", meterBounds.getX(), meterBounds.getBottom() + 2,
                        meterBounds.getWidth(), 16, juce::Justification::left);
        }

        // LABELS
        g.setColour (juce::Colour (145, 150, 160));
        g.setFont (13.0f);
        g.drawText ("DRY", 16, 88, 48, 26, juce::Justification::centredLeft);
        g.drawText ("VOICE", 16, 122, 48, 26, juce::Justification::centredLeft);
        if (saveMessageCounter > 0)
        {
            g.setColour (juce::Colour (100, 220, 140));
            g.setFont (12.0f);
            g.drawText ("Saved", 0, getHeight() - 20, getWidth() - 16, 16, juce::Justification::right);
        }
    }

private:
    // NOTE NAMES
    juce::String getNoteName (int midiNote) { return ::juce::MidiMessage::getMidiNoteName (midiNote, true, true, 4); }

    // FIXED AUDIO FORMAT
    static constexpr double minimumSampleRate = 16000.0;
    static constexpr double maximumSampleRate = 48000.0;

    void changeListenerCallback (juce::ChangeBroadcaster* source) override
    {
        if (source == &deviceManager)
        {
            enforceFixedAudioConfiguration();
        }
    }

    void enforceFixedAudioConfiguration()
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        fixedSampleRateActive.store (device != nullptr && isSupportedRate (device->getCurrentSampleRate()));
    }

    static bool isSupportedRate (double rate) { return rate >= minimumSampleRate - 1.0 && rate <= maximumSampleRate + 1.0; }

    // AUDIO DEVICE
    void showAudioSettings()
    {
        auto* selector = new juce::AudioDeviceSelectorComponent (deviceManager, 0, 2, 0, 2, false, false, true, false);
        selector->setSize (540, 480);
        juce::DialogWindow ::LaunchOptions options;
        options.content.setOwned (selector);
        options.dialogTitle = "Audio I/O (16-48 kHz)";
        options.dialogBackgroundColour = juce::Colour (27, 29, 34);
        options.escapeKeyTriggersCloseButton = true;
        options.useNativeTitleBar = true;
        options.resizable = true;
        options.launchAsync();
    }

    // SETTINGS
    juce::PropertiesFile::Options createSettingsOptions()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "JemHarmoniser";
        options.filenameSuffix = "settings";
        options.osxLibrarySubFolder = "Application Support";
        return options;
    }

    void loadSavedSettings()
    {
        juce::PropertiesFile settings (createSettingsOptions());
        savedDryLevel = settings.getDoubleValue ("dryLevelDb", 0.0);
        savedHarmonyLevel = settings.getDoubleValue ("harmonyLevelDb", -9.0);
        savedAudioState = settings.getXmlValue ("audioDevice");
    }

    void saveDefaults()
    {
        juce::PropertiesFile settings (createSettingsOptions());
        settings.setValue ("dryLevelDb", dryLevelSlider.getValue());
        settings.setValue ("harmonyLevelDb", harmonyLevelSlider.getValue());
        if (const auto state = deviceManager.createStateXml())
            settings.setValue ("audioDevice", state.get());
        settings.saveIfNeeded();
        saveMessageCounter = 60;
    }

    // DISPLAY TIMER
    void timerCallback() override
    {
        if (isShowing() && juce::Component::getCurrentlyFocusedComponent() == nullptr)
            grabKeyboardFocus();
        const float rawLevel = inputLevel.load();
        if (rawLevel > displayedInputLevel)
        {
            displayedInputLevel += (rawLevel - displayedInputLevel) * 0.25f;
        }
        else
        {
            displayedInputLevel += (rawLevel - displayedInputLevel) * 0.06f;
        }
        ++pitchDisplayUpdateCounter;
        if (pitchDisplayUpdateCounter >= 6)
        {
            pitchDisplayUpdateCounter = 0;
            const auto rawPitch = pitchDetector.getLatestResult();
            if (rawPitch.valid)
            {
                displayedMidiNote = rawPitch.midiNote;
                displayedPitchValid = true;
                pitchInvalidCounter = 0;
            }
            else
            {
                ++pitchInvalidCounter;
                if (pitchInvalidCounter >= 3)
                {
                    displayedPitchValid = false;
                    displayedMidiNote = -1;
                }
            }
        }
        if (saveMessageCounter > 0)
        {
            --saveMessageCounter;
        }
        repaint();
    }

    // DSP
    PitchDetector pitchDetector;
    static constexpr int maximumHarmonyVoices = 4;
    JemVocalEngine jemVocalEngine;
    std::array<JemVocalEngine, maximumHarmonyVoices - 1> extraVoices;
    std::vector<float> voiceScratch, dryScratch;
    juce::SmoothedValue<float> voiceScale;
    HarmonyFreeze harmonyFreeze;
    std::vector<float> harmonyBuffer;
    std::vector<float> alignedDryBuffer;
    juce::SmoothedValue<float> smoothedDryGain;
    juce::SmoothedValue<float> smoothedHarmonyGain;
    juce::TextButton audioSettingsButton;
    juce::TextButton saveDefaultsButton;
    juce::TextButton monitorMuteButton;
    juce::TextButton keyboardButton;
    std::unique_ptr<KeyboardWindow> keyboardWindow;
    juce::Slider dryLevelSlider;
    juce::Slider harmonyLevelSlider;
    juce::Rectangle<int> meterBounds;
    juce::Rectangle<int> statusBounds;

    // MIDI
    juce::OwnedArray<juce::MidiInput> midiInputs;
    juce::MidiDeviceListConnection midiConnection;
    juce::CriticalSection midiLock;
    std::set<int> heldNotes;
    std::set<int> sustainedNotes;
    std::atomic<bool> sustainActive{false};
    int lastMidiNote = -1;
    std::array<std::atomic<int>, maximumHarmonyVoices> harmonyVoiceTargets;
    std::atomic<int> harmonyTargetMidi{-1};

    // AUDIO STATE
    std::atomic<float> inputLevel{0.0f};
    std::atomic<float> dryLevelDb{0.0f};
    std::atomic<float> harmonyLevelDb{-9.0f};
    std::atomic<bool> monitorMuted{false};
    std::atomic<double> currentSampleRate{0.0};
    std::atomic<int> currentBufferSize{0};
    std::atomic<bool> fixedSampleRateActive{false};

    // DISPLAY
    float displayedInputLevel = 0.0f;
    bool displayedPitchValid = false;
    int displayedMidiNote = -1;
    int pitchDisplayUpdateCounter = 0;
    int pitchInvalidCounter = 0;

    // SETTINGS
    std::unique_ptr<juce::XmlElement> savedAudioState;
    double savedDryLevel = 0.0;
    double savedHarmonyLevel = -9.0;
    int saveMessageCounter = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

// WINDOW
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow() : DocumentWindow ("Harmoniser", juce::Colours::black, DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent(), true);
        centreWithSize (460, 300);
        setResizable (false, false);
        setVisible (true);
    }

    void closeButtonPressed() override { juce::JUCEApplication ::getInstance()->systemRequestedQuit(); }
};

// APPLICATION
class HarmoniserApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Harmoniser"; }

    const juce::String getApplicationVersion() override { return ProjectInfo::versionString; }

    void initialise (const juce::String&) override
    {
        mainWindow = std::make_unique<MainWindow>();
        updateCheck = std::make_unique<UpdateCheck>();
    }

    void shutdown() override
    {
        updateCheck.reset();
        mainWindow.reset();
    }

private:
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<UpdateCheck> updateCheck;
};
START_JUCE_APPLICATION (HarmoniserApplication)
