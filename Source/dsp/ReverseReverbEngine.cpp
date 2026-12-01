#include "ReverseReverbEngine.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <vector>

namespace brv
{
namespace
{
    constexpr float kSilenceThreshold = 0.0003f;   // about -70 dBFS
    constexpr float kWetToDryPeak = 0.7f;          // swell peak relative to the sound's peak

    // Mono/stereo -> stereo, silence trimmed at both ends (no pre-roll: keeps the onset exact).
    juce::AudioBuffer<float> prepareDry (const juce::AudioBuffer<float>& in)
    {
        const int total = in.getNumSamples();
        const int numCh = in.getNumChannels();
        int first = total, last = -1;

        for (int ch = 0; ch < numCh; ++ch)
        {
            const float* d = in.getReadPointer (ch);
            for (int i = 0; i < total; ++i)
                if (std::abs (d[i]) > kSilenceThreshold) { first = juce::jmin (first, i); break; }
            for (int i = total - 1; i >= 0; --i)
                if (std::abs (d[i]) > kSilenceThreshold) { last = juce::jmax (last, i); break; }
        }

        if (last < first)
            return {};

        const int n = last - first + 1;
        juce::AudioBuffer<float> out (2, n);
        out.copyFrom (0, 0, in, 0, first, n);
        out.copyFrom (1, 0, in, juce::jmin (1, numCh - 1), first, n);
        return out;
    }

    void applyFadeOut (juce::AudioBuffer<float>& b, int len)
    {
        const int n = b.getNumSamples();
        len = juce::jmin (len, n);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            float* d = b.getWritePointer (ch);
            for (int i = 0; i < len; ++i)
            {
                const float t = (float) i / (float) juce::jmax (1, len - 1);
                d[n - len + i] *= 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * t));
            }
        }
    }

    juce::Reverb::Parameters makeReverbParameters (const RenderSettings& s)
    {
        juce::Reverb::Parameters p;
        p.roomSize = juce::jmap (juce::jlimit (0.0f, 1.0f, s.size), 0.40f, 0.96f);
        p.damping  = s.mode == SourceMode::Vocal ? 0.55f : 0.35f;
        p.wetLevel = 1.0f;
        p.dryLevel = 0.0f;
        p.width    = 1.0f;
        p.freezeMode = 0.0f;
        return p;
    }

    // The reverb has a built-in pre-delay (about 25 ms). Reversed, that would leave a gap
    // before the sound. We measure it and shift the swell later by exactly this amount.
    int measureOnsetDelay (double sr, const juce::Reverb::Parameters& p)
    {
        juce::Reverb rv;
        rv.setSampleRate (sr);
        rv.setParameters (p);
        const int n = (int) (sr * 0.25);
        std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
        l[0] = r[0] = 1.0f;
        rv.processStereo (l.data(), r.data(), n);

        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
            peak = juce::jmax (peak, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]));
        for (int i = 0; i < n; ++i)
            if (juce::jmax (std::abs (l[(size_t) i]), std::abs (r[(size_t) i])) > 0.05f * peak)
                return i;
        return 0;
    }

    using Filter = juce::dsp::IIR::Filter<float>;
}

double ReverseReverbEngine::barLengthSamples (const RenderSettings& s)
{
    const double bpm = juce::jlimit (20.0, 400.0, s.bpm);
    const int num = juce::jmax (1, s.timeSigNumerator);
    const int den = juce::jmax (1, s.timeSigDenominator);
    return s.sampleRate * 60.0 / bpm * (double) num * 4.0 / (double) den;
}

LengthChoice ReverseReverbEngine::effectiveLength (const RenderSettings& s)
{
    return s.tremolo != TremoloDivision::Off ? LengthChoice::HalfBar : s.length;
}

int ReverseReverbEngine::leadInSamples (const RenderSettings& s)
{
    double fraction = 0.5;
    switch (effectiveLength (s))
    {
        case LengthChoice::QuarterBar: fraction = 0.25; break;
        case LengthChoice::HalfBar:    fraction = 0.5;  break;
        case LengthChoice::OneBar:     fraction = 1.0;  break;
    }
    return (int) std::llround (barLengthSamples (s) * fraction);
}

std::unique_ptr<RenderResult> ReverseReverbEngine::render (const juce::AudioBuffer<float>& captured,
                                                           const RenderSettings& s,
                                                           const std::function<bool()>& shouldAbort)
{
    auto aborted = [&] { return shouldAbort && shouldAbort(); };
    const double sr = s.sampleRate;
    if (sr < 8000.0)
        return nullptr;

    // 1. Capture (trim silence, stereo, short fade-out so the reversed input starts clean)
    juce::AudioBuffer<float> dry = prepareDry (captured);
    const int N = dry.getNumSamples();
    if (N < 32)
        return nullptr;
    applyFadeOut (dry, (int) (0.010 * sr));

    const int L = leadInSamples (s);
    const int total = L + N;
    const auto rp = makeReverbParameters (s);
    const int delay = measureOnsetDelay (sr, rp);

    // 2. Reverse (padded with L samples of silence so the reverb tail can ring out)
    juce::AudioBuffer<float> rev (2, N + L);
    rev.clear();
    for (int ch = 0; ch < 2; ++ch)
    {
        rev.copyFrom (ch, 0, dry, ch, 0, N);
        rev.reverse (ch, 0, N);
    }
    if (aborted()) return nullptr;

    // 3. Algorithmic reverb (100 % wet)
    {
        juce::Reverb reverb;
        reverb.setSampleRate (sr);
        reverb.setParameters (rp);
        reverb.reset();
        float* l = rev.getWritePointer (0);
        float* r = rev.getWritePointer (1);
        constexpr int block = 1024;
        for (int pos = 0; pos < N + L; pos += block)
        {
            if (aborted()) return nullptr;
            reverb.processStereo (l + pos, r + pos, juce::jmin (block, N + L - pos));
        }
    }

    // 4. Reverse the wet signal back: the tail becomes a swell that ends at the sound's start
    for (int ch = 0; ch < 2; ++ch)
        rev.reverse (ch, 0, N + L);

    // 5. Align. Swell ends exactly at sample L, the original sound starts at sample L.
    //    The swell stays for a short fade (30 ms) under the attack, then is cut smoothly.
    const int fadeOutLen = juce::jmin (N, (int) (0.030 * sr));
    const int wetEnd = L + fadeOutLen;               // exclusive
    const int wetStart = juce::jmin (delay, L);

    juce::AudioBuffer<float> out (2, total);
    out.clear();
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* src = rev.getReadPointer (ch);
        float* dst = out.getWritePointer (ch);
        for (int p = wetStart; p < wetEnd; ++p)
        {
            const int m = p - delay;
            if (m >= 0 && m < N + L)
                dst[p] = src[m];
        }
    }
    if (aborted()) return nullptr;

    // 6. Shape the wet signal: tone, tremolo (grid-locked), stereo width, fades
    {
        const double nyq = 0.45 * sr;
        Filter hp[2], tone[2];
        const float hpFreq = s.mode == SourceMode::Vocal ? 150.0f : 50.0f;
        for (auto& f : hp)
            f.coefficients = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, hpFreq, 0.707f);

        const float t = juce::jlimit (0.0f, 1.0f, s.tone);
        const bool toneActive = std::abs (t - 0.5f) > 0.01f;
        if (toneActive)
        {
            for (auto& f : tone)
            {
                if (t < 0.5f)
                {
                    const float amt = (0.5f - t) * 2.0f;   // 0..1
                    const double fc = juce::jmin (nyq, 18000.0 * std::pow (0.04, (double) amt));
                    f.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowPass (sr, fc, 0.707f);
                }
                else
                {
                    const float amt = (t - 0.5f) * 2.0f;
                    const double fc = juce::jmin (nyq, 20.0 * std::pow (100.0, (double) amt));
                    f.coefficients = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, fc, 0.707f);
                }
            }
        }
        for (int i = 0; i < 2; ++i) { hp[i].reset(); tone[i].reset(); }

        // Tremolo: phase 0 (full level) lands exactly on the sound's start (sample L).
        const bool trem = s.tremolo != TremoloDivision::Off;
        const double beat = sr * 60.0 / juce::jlimit (20.0, 400.0, s.bpm);
        double divFraction = 0.5;
        if (s.tremolo == TremoloDivision::Sixteenth)         divFraction = 0.25;
        else if (s.tremolo == TremoloDivision::ThirtySecond) divFraction = 0.125;
        const double samplesPerCycle = beat * divFraction;
        const float depth = juce::jlimit (0.0f, 1.0f, s.depth);
        const float shapeK = 1.0f + 6.0f * depth;              // low depth = soft sine, high depth = hard chop
        const float shapeNorm = 1.0f / std::tanh (shapeK);

        const float sideGain = juce::jlimit (0.0f, 1.0f, s.width) * 2.0f;
        const int fadeInLen = juce::jmax (1, (int) juce::jmax (0.005 * sr, 0.15 * (double) (L - wetStart)));

        float* wl = out.getWritePointer (0);
        float* wr = out.getWritePointer (1);

        for (int p = wetStart; p < wetEnd; ++p)
        {
            float l = hp[0].processSample (wl[p]);
            float r = hp[1].processSample (wr[p]);
            if (toneActive) { l = tone[0].processSample (l); r = tone[1].processSample (r); }

            if (trem)
            {
                double ph = (double) (p - L) / samplesPerCycle;
                ph -= std::floor (ph);
                const float c = (float) std::cos (juce::MathConstants<double>::twoPi * ph);
                const float lfo = 0.5f + 0.5f * std::tanh (shapeK * c) * shapeNorm;   // 0..1
                const float g = 1.0f - depth * (1.0f - lfo);
                l *= g; r *= g;
            }

            const float mid = 0.5f * (l + r);
            const float side = 0.5f * (l - r) * sideGain;
            l = mid + side;
            r = mid - side;

            float fade = 1.0f;
            if (p < wetStart + fadeInLen)
            {
                const float x = (float) (p - wetStart) / (float) fadeInLen;
                fade = x * x * (3.0f - 2.0f * x);                     // smoothstep in
            }
            if (p >= L && fadeOutLen > 0)
            {
                const float x = (float) (p - L) / (float) fadeOutLen;
                fade *= 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * x));
            }
            wl[p] = l * fade;
            wr[p] = r * fade;
        }
    }

    // 7. Level the swell against the sound, then add the sound at sample L
    float wetPeak = 0.0f, dryPeak = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
    {
        wetPeak = juce::jmax (wetPeak, out.getMagnitude (ch, 0, total));
        dryPeak = juce::jmax (dryPeak, dry.getMagnitude (ch, 0, N));
    }
    if (wetPeak > 1.0e-9f && dryPeak > 1.0e-9f)
        out.applyGain (kWetToDryPeak * dryPeak / wetPeak);

    for (int ch = 0; ch < 2; ++ch)
        out.addFrom (ch, L, dry, ch, 0, N);

    auto result = std::make_unique<RenderResult>();
    result->audio = std::move (out);
    result->leadInSamples = L;
    result->sampleRate = sr;
    result->bpm = s.bpm;
    return result;
}
} // namespace brv
