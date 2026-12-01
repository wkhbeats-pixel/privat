# Reversa – reverse reverb generator (VST3, JUCE 7)

Original plugin inspired by the reverse-reverb workflow. Captures audio from the DAW,
renders a reverse reverb that peaks on the sound's start, previews it and exports a 24-bit WAV.

## Build
Needs CMake 3.22+, a C++17 compiler, internet (JUCE 7.0.12 is fetched automatically).

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --target Reversa_VST3
    cmake --build build --config Release --target ReversaEngineTest   # engine only, no UI
    ./build/ReversaEngineTest_artefacts/Release/ReversaEngineTest      # checks + writes engine_test.wav

The VST3 is copied to your system VST3 folder after the build.

## Use
1. Put Reversa on a track. It reads BPM and time signature from the DAW.
2. Press CAPTURE, play the vocal / chord / melody, press STOP.
3. Set LENGTH, SIZE, TONE, WIDTH, TREMOLO, DEPTH, OUTPUT. The result re-renders live.
4. PLAY CAPTURE = original, PREVIEW = reverse reverb. The track input is muted while these play.
5. DRAG TO DAW = drag the WAV onto a track (click = export and show the file).

**Placement:** the file = swell (exactly 1/4, 1/2 or 1 bar) + your sound. Put the sound's start
on its grid position; the file then starts exactly one swell-length earlier, also on the grid.
Silence at the start/end of the capture is trimmed, so the sound start is the real onset.

## Signal chain (Source/dsp/ReverseReverbEngine.cpp)
capture -> trim -> reverse -> reverb (100 % wet, padded with LENGTH of silence) -> reverse back
-> shift by the measured reverb pre-delay (so the peak sits exactly on the onset)
-> HP (vocal 150 Hz / instrument 50 Hz) + TONE filter -> tremolo (grid-locked) -> M/S width
-> fades -> level vs. dry -> add dry at sample LENGTH.

## Modules
| File | Job |
|---|---|
| dsp/ReverseReverbEngine | Offline render. No JUCE plugin code, testable alone |
| dsp/PlaybackEngine | Click-free playback + crossfade when a new render arrives |
| PluginProcessor | Parameters, host tempo, capture, render thread, WAV export |
| ui/* , PluginEditor | Look and feel, knobs, buttons, waveform, drag button |
| Tests/EngineTest | Engine checks without plugin or UI |

## Realtime notes
- Audio thread: no allocation, no locks (try-locks only), buffers are freed on the message thread.
- Rendering runs on its own thread; new renders crossfade in (15 ms). OUTPUT is smoothed (30 ms).
- Zero latency: the plugin passes input through unchanged.
- A capture made at another sample rate is discarded when the DAW changes the rate.

## Not done yet
- Not compiled or tested in the sandbox where this was written. Expect small compile fixes.
- Drag and drop depends on the DAW accepting external file drags (works in most).
- Freeverb-style reverb (juce::Reverb). A custom FDN reverb would sound smoother; the engine is built so it can be swapped.
- No automated plugin validation yet (run pluginval).
