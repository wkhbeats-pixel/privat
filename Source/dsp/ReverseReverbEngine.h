#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>
#include <memory>

// Pure DSP: no plugin, no UI, no threads. Can be unit-tested on its own.
namespace brv
{
enum class SourceMode      { Vocal = 0, Instrument = 1 };
enum class LengthChoice    { QuarterBar = 0, HalfBar = 1, OneBar = 2 };
enum class TremoloDivision { Off = 0, Eighth = 1, Sixteenth = 2, ThirtySecond = 3 };

struct RenderSettings
{
    double sampleRate = 44100.0;
    double bpm = 120.0;
    int timeSigNumerator = 4;
    int timeSigDenominator = 4;

    SourceMode mode = SourceMode::Vocal;
    LengthChoice length = LengthChoice::HalfBar;
    TremoloDivision tremolo = TremoloDivision::Off;
    float size = 0.5f;   // 0..1  reverb decay / room size
    float tone = 0.5f;   // 0..1  0 = dark (low-pass), 0.5 = flat, 1 = bright (high-pass)
    float width = 0.5f;  // 0..1  0 = mono, 0.5 = natural, 1 = extra wide
    float depth = 0.5f;  // 0..1  tremolo depth

    bool operator== (const RenderSettings& o) const noexcept
    {
        return sampleRate == o.sampleRate && bpm == o.bpm
            && timeSigNumerator == o.timeSigNumerator && timeSigDenominator == o.timeSigDenominator
            && mode == o.mode && length == o.length && tremolo == o.tremolo
            && size == o.size && tone == o.tone && width == o.width && depth == o.depth;
    }
    bool operator!= (const RenderSettings& o) const noexcept { return ! (*this == o); }
};

struct RenderResult
{
    juce::AudioBuffer<float> audio;  // stereo. [0, leadIn) = reverse swell, [leadIn, end) = original sound
    int leadInSamples = 0;           // exactly 1/4, 1/2 or 1 bar -> the sound starts on the grid
    double sampleRate = 44100.0;
    double bpm = 120.0;
};

class ReverseReverbEngine
{
public:
    static double barLengthSamples (const RenderSettings&);
    static LengthChoice effectiveLength (const RenderSettings&);   // tremolo on -> 1/2 bar
    static int leadInSamples (const RenderSettings&);

    // captured: 1 or 2 channels. Returns nullptr if aborted or if the capture is silent.
    static std::unique_ptr<RenderResult> render (const juce::AudioBuffer<float>& captured,
                                                 const RenderSettings& settings,
                                                 const std::function<bool()>& shouldAbort = {});
};
} // namespace brv
