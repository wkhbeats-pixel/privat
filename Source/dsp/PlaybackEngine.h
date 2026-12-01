#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>
#include <memory>

// Audio-thread-only player for the captured / processed buffers.
// Fades in and out (no clicks) and crossfades when a new render replaces the playing one.
namespace brv
{
class PlaybackEngine
{
public:
    using BufferPtr = std::shared_ptr<const juce::AudioBuffer<float>>;
    using RetireFn = std::function<void (std::shared_ptr<const void>)>;   // hand old buffers to a non-audio thread

    void prepare (double sr, RetireFn fn)
    {
        retire = std::move (fn);
        gainStep = 1.0f / (float) juce::jmax (1.0, 0.008 * sr);
        fadeLen = (int) juce::jmax (1.0, 0.015 * sr);
        reset();
    }

    bool isActive() const noexcept { return active; }
    int getPosition() const noexcept { return pos; }
    int getLength() const noexcept { return current != nullptr ? current->getNumSamples() : 0; }

    void start (BufferPtr b)
    {
        reset();
        current = std::move (b);
        pos = 0;
        gain = 0.0f;
        active = current != nullptr;
    }

    void stop() noexcept { if (active) stopping = true; }

    void reset()
    {
        release (previous);
        release (current);
        active = false; stopping = false; fadeLeft = 0; pos = 0; gain = 0.0f;
    }

    // New render arrived while playing: keep the position, crossfade old -> new.
    void replaceKeepingPosition (BufferPtr b)
    {
        if (! active || b == nullptr) return;
        release (previous);
        previous = std::move (current);
        current = std::move (b);
        fadeLeft = fadeLen;
    }

    // Adds to dest (2 channels). Caller clears dest first.
    void process (juce::AudioBuffer<float>& dest, int numSamples)
    {
        if (! active || current == nullptr) return;
        float* dl = dest.getWritePointer (0);
        float* dr = dest.getWritePointer (1);

        for (int i = 0; i < numSamples; ++i)
        {
            const bool prevAlive = previous != nullptr && fadeLeft > 0 && pos < previous->getNumSamples();
            if (pos >= current->getNumSamples() && ! prevAlive) { reset(); return; }

            float l = at (current, 0, pos), r = at (current, 1, pos);
            if (fadeLeft > 0)
            {
                const float w = (float) fadeLeft / (float) fadeLen;   // weight of the old buffer
                l = l * (1.0f - w) + at (previous, 0, pos) * w;
                r = r * (1.0f - w) + at (previous, 1, pos) * w;
                if (--fadeLeft == 0) release (previous);
            }

            if (stopping)
            {
                gain -= gainStep;
                if (gain <= 0.0f) { reset(); return; }
            }
            else if (gain < 1.0f)
                gain = juce::jmin (1.0f, gain + gainStep);

            dl[i] += l * gain;
            dr[i] += r * gain;
            ++pos;
        }
    }

private:
    static float at (const BufferPtr& b, int ch, int i) noexcept
    {
        if (b == nullptr || i >= b->getNumSamples()) return 0.0f;
        return b->getReadPointer (juce::jmin (ch, b->getNumChannels() - 1))[i];
    }

    void release (BufferPtr& b)
    {
        if (b == nullptr) return;
        if (retire) retire (std::shared_ptr<const void> (std::move (b)));
        b = nullptr;
    }

    BufferPtr current, previous;
    RetireFn retire;
    int pos = 0, fadeLeft = 0, fadeLen = 512;
    float gain = 0.0f, gainStep = 0.01f;
    bool active = false, stopping = false;
};
} // namespace brv
