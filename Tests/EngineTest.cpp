// Runs the reverse-reverb engine without any plugin or UI and checks the basics.
#include "../Source/dsp/ReverseReverbEngine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <iostream>

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (! ok) ++failures;
}

int main()
{
    const double sr = 48000.0;

    // 1 s plucked sine, mono, preceded by 100 ms of silence
    juce::AudioBuffer<float> in (1, (int) (sr * 1.1));
    in.clear();
    for (int i = (int) (0.1 * sr); i < in.getNumSamples(); ++i)
    {
        const double t = (double) (i - (int) (0.1 * sr)) / sr;
        in.setSample (0, i, (float) (0.6 * std::exp (-4.0 * t) * std::sin (6.283185307 * 440.0 * t)));
    }

    brv::RenderSettings s;
    s.sampleRate = sr;
    s.bpm = 100.0;
    s.length = brv::LengthChoice::HalfBar;

    const int expectedLead = (int) std::llround (sr * 60.0 / 100.0 * 4.0 * 0.5);   // 1/2 bar @ 100 bpm 4/4
    auto res = brv::ReverseReverbEngine::render (in, s);

    check (res != nullptr, "render returns a result");
    if (res == nullptr) return 1;

    check (res->audio.getNumChannels() == 2, "output is stereo");
    check (res->leadInSamples == expectedLead, "lead-in is exactly 1/2 bar");

    float maxJump = 0.0f, peak = 0.0f;
    bool finite = true;
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* d = res->audio.getReadPointer (ch);
        for (int i = 0; i < res->audio.getNumSamples(); ++i)
        {
            finite = finite && std::isfinite (d[i]);
            peak = juce::jmax (peak, std::abs (d[i]));
            if (i > 0) maxJump = juce::jmax (maxJump, std::abs (d[i] - d[i - 1]));
        }
    }
    check (finite, "no NaN / inf");
    check (peak < 1.0f, "no clipping");
    check (maxJump < 0.5f, "no clicks (largest sample step < 0.5)");

    // The swell must rise toward the sound start: energy just before L > energy at the start
    auto rms = [&] (int from, int len)
    {
        double e = 0.0;
        for (int i = from; i < from + len; ++i) { const float v = res->audio.getSample (0, i); e += v * v; }
        return std::sqrt (e / len);
    };
    const int win = (int) (0.05 * sr);
    check (rms (res->leadInSamples - win, win) > 4.0 * rms (win, win), "swell builds up toward the sound start");

    // Tremolo locks length to 1/2 bar
    s.length = brv::LengthChoice::OneBar;
    s.tremolo = brv::TremoloDivision::Sixteenth;
    check (brv::ReverseReverbEngine::leadInSamples (s) == expectedLead, "tremolo locks length to 1/2 bar");

    // Write a WAV for listening
    juce::File f = juce::File::getCurrentWorkingDirectory().getChildFile ("engine_test.wav");
    f.deleteFile();
    auto fos = std::make_unique<juce::FileOutputStream> (f);
    if (fos->openedOk())
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (fos.get(), sr, 2, 24, juce::StringPairArray(), 0));
        if (w != nullptr)
        {
            fos.release();
            w->writeFromAudioSampleBuffer (res->audio, 0, res->audio.getNumSamples());
            std::cout << "Wrote " << f.getFullPathName() << "\n";
        }
    }

    std::cout << (failures == 0 ? "ALL PASSED" : "SOME TESTS FAILED") << "\n";
    return failures;
}
