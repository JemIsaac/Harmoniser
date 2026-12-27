#pragma once

#include <JuceHeader.h>

// UPDATE CHECK
class UpdateCheck : private juce::Thread, private juce::AsyncUpdater
{
public:
    UpdateCheck() : juce::Thread ("Update check") { startThread (juce::Thread::Priority::background); }

    ~UpdateCheck() override
    {
        stream.cancel();
        stopThread (6000);
        cancelPendingUpdate();
    }

    static bool isNewer (const juce::String& candidate, const juce::String& current)
    {
        const auto parts = [] (const juce::String& v)
        { return juce::StringArray::fromTokens (v.trimCharactersAtStart ("vV"), ".", ""); };
        const auto a = parts (candidate), b = parts (current);
        for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
            if (a[i].getIntValue() != b[i].getIntValue())
                return a[i].getIntValue() > b[i].getIntValue();
        return false;
    }

private:
    void run() override
    {
        stream.withConnectionTimeout (5000).withExtraHeaders ("User-Agent: Harmoniser");
        if (! stream.connect (nullptr) || stream.getStatusCode() != 200)
            return;
        const auto tag = juce::JSON::parse (stream.readEntireStreamAsString())["tag_name"].toString();
        if (threadShouldExit() || ! isNewer (tag, ProjectInfo::versionString))
            return;
        version = tag.trimCharactersAtStart ("vV").retainCharacters ("0123456789.");
        triggerAsyncUpdate();
    }

    void handleAsyncUpdate() override
    {
        const auto options = juce::MessageBoxOptions()
                                 .withTitle ("Update available")
                                 .withMessage ("Version " + version + " is ready. You have " + ProjectInfo::versionString + ".")
                                 .withButton ("Download")
                                 .withButton ("Later");
        juce::NativeMessageBox::showAsync (options,
                                           [] (int button)
                                           {
                                               if (button == 0)
                                                   juce::URL (downloadUrl).launchInDefaultBrowser();
                                           });
    }

    static constexpr auto latestUrl = "https://api.github.com/repos/JemIsaac/Harmoniser/releases/latest";
    static constexpr auto downloadUrl = "https://github.com/JemIsaac/Harmoniser/releases/latest/download/Harmoniser.dmg";
    juce::WebInputStream stream{juce::URL (latestUrl), false};
    juce::String version;
};
