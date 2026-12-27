cmake_minimum_required(VERSION 3.22)

project(JemHarmoniser VERSION 0.50.0)

add_subdirectory(JUCE)

juce_add_gui_app(JemHarmoniser
    PRODUCT_NAME "Jem Harmoniser"
    COMPANY_NAME "Jem"
    BUNDLE_ID "com.jem.harmoniser"

    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT
        "Jem Harmoniser needs microphone access to process live vocal input."
)

target_sources(JemHarmoniser
    PRIVATE
        Source/Main.cpp

        Source/Audio/PitchController.h
        Source/Audio/PitchController.cpp

        Source/Audio/PitchDetector.h
        Source/Audio/PitchDetector.cpp

        Source/Audio/JemVocalEngine.h
        Source/Audio/JemVocalEngine.cpp

        Source/Audio/HarmonyFreeze.h
)

target_compile_features(
    JemHarmoniser
    PRIVATE
        cxx_std_17
)

target_link_libraries(
    JemHarmoniser
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_basics
        juce::juce_gui_extra
)

juce_generate_juce_header(
    JemHarmoniser
)

enable_testing()
juce_add_console_app(HarmoniserTests)
target_sources(HarmoniserTests PRIVATE Tests/Tests.cpp Source/Audio/PitchController.cpp Source/Audio/PitchDetector.cpp Source/Audio/JemVocalEngine.cpp)
target_compile_features(HarmoniserTests PRIVATE cxx_std_17)
target_link_libraries(HarmoniserTests PRIVATE juce::juce_audio_basics)
juce_generate_juce_header(HarmoniserTests)
add_test(NAME HarmoniserTests COMMAND HarmoniserTests)
