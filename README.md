# Harmoniser

Real-time vocal harmoniser for macOS. Sing into a mic, play up to four notes, and hear your voice at exactly those pitches.

## Install
Download `Harmoniser.dmg` from [Releases](https://github.com/JemIsaac/Harmoniser/releases/latest) and drag the app to Applications.

## Build
```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
ctest --test-dir build --output-on-failure
```
JUCE 9.0.1 is downloaded automatically.

## Release
1. Raise `VERSION` in `CMakeLists.txt`.
2. Run `Installer/make_installer.sh`.
3. Publish a GitHub release tagged `v` + the version, with `dist/Harmoniser.dmg` attached.

The app checks the latest release at launch and offers the download if its version is newer.
