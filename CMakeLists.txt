cmake_minimum_required(VERSION 3.22)

project(Harmoniser VERSION 0.51.0)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.1 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_gui_app(Harmoniser
    PRODUCT_NAME "Harmoniser"
    COMPANY_NAME "Jem"
    BUNDLE_ID "com.jem.harmoniser"

    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT
        "Harmoniser needs microphone access to process live vocal input."
)

target_sources(Harmoniser
    PRIVATE
        Source/Main.cpp

        Source/Audio/PitchController.h
        Source/Audio/PitchController.cpp

        Source/Audio/PitchDetector.h
        Source/Audio/PitchDetector.cpp

        Source/Audio/JemVocalEngine.h
        Source/Audio/JemVocalEngine.cpp

        Source/Audio/HarmonyFreeze.h

        Source/UpdateCheck.h
)

target_compile_features(
    Harmoniser
    PRIVATE
        cxx_std_17
)

target_link_libraries(
    Harmoniser
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_basics
        juce::juce_gui_extra
)

juce_generate_juce_header(
    Harmoniser
)

enable_testing()
juce_add_console_app(HarmoniserTests VERSION ${PROJECT_VERSION})
target_sources(HarmoniserTests PRIVATE Tests/Tests.cpp Source/Audio/PitchController.cpp Source/Audio/PitchDetector.cpp Source/Audio/JemVocalEngine.cpp)
target_compile_features(HarmoniserTests PRIVATE cxx_std_17)
target_link_libraries(HarmoniserTests PRIVATE juce::juce_audio_basics juce::juce_gui_basics)
juce_generate_juce_header(HarmoniserTests)
add_test(NAME HarmoniserTests COMMAND ${CMAKE_SOURCE_DIR}/Tests/run.sh $<TARGET_FILE:HarmoniserTests>)
