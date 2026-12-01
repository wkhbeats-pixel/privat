#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <memory>
#include <vector>
#include "dsp/ReverseReverbEngine.h"
#include "dsp/PlaybackEngine.h"

class ReversaProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    using BufferPtr = brv::PlaybackEngine::BufferPtr;
    using RenderPtr = std::shared_ptr<const brv::RenderResult>;
    static constexpr int kMaxCaptureSeconds = 30;

    ReversaProcessor();
    ~ReversaProcessor() override;

    // --- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Reversa"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // --- UI -> audio thread (lock-free)
    void requestCaptureToggle();
    void requestPlayCapture();
    void requestPlayPreview();
    void requestStop();

    // --- UI queries
    bool isRecording() const noexcept { return recording.load(); }
    float getCaptureSeconds() const noexcept { return (float) ((double) captureWritePos.load() / juce::jmax (1.0, sampleRate.load())); }
    int getPlayMode() const noexcept { return playMode.load(); }        // 0 none, 1 capture, 2 preview
    float getPlayheadNorm() const noexcept { return playPosNorm.load(); }
    bool hasCapture() const noexcept { return hasSnapshot.load(); }
    RenderPtr getLatestRender() const;
    unsigned int getRenderVersion() const noexcept { return renderVersion.load(); }
    double getHostBpm() const noexcept { return hostBpm.load(); }
    int getTimeSigNumerator() const noexcept { return tsNum.load(); }
    int getTimeSigDenominator() const noexcept { return tsDen.load(); }
    bool hostProvidesTempo() const noexcept { return hostHasTempo.load(); }

    // --- Export (message thread). Writes a 24-bit WAV and returns the file (or {} on failure).
    juce::File exportWav();
    static juce::File getExportFolder();
    void clearCapture();

    juce::AudioProcessorValueTreeState apvts;

private:
    enum Command { cmdNone = 0, cmdStartCapture, cmdStopCapture, cmdPlayCapture, cmdPlayPreview, cmdStop };

    class RenderWorker : public juce::Thread
    {
    public:
        explicit RenderWorker (ReversaProcessor& o) : juce::Thread ("Reversa render"), owner (o) {}
        void request()    { ++generation; notify(); }
        void invalidate() { ++generation; }
        void run() override;
        std::atomic<int> generation { 0 };
    private:
        ReversaProcessor& owner;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;

    brv::RenderSettings makeSettings() const;
    std::shared_ptr<juce::AudioBuffer<float>> getSnapshot() const;
    void publishResult (std::unique_ptr<brv::RenderResult> result);
    void handleCaptureFinished();
    void syncTremoloLengthLock();

    // audio thread helpers
    void readHostInfo();
    void pullMailbox();
    void handleCommand();
    void recordInput (const juce::AudioBuffer<float>& in);
    void finishCapture();
    void retire (std::shared_ptr<const void> p);

    // capture
    juce::AudioBuffer<float> captureBuffer;
    std::atomic<int> captureWritePos { 0 };
    std::atomic<bool> recording { false };
    std::atomic<bool> captureFinished { false };
    std::atomic<double> sampleRate { 44100.0 };
    std::atomic<double> snapshotRate { 44100.0 };

    // snapshot + latest render (message / render threads)
    mutable juce::CriticalSection stateLock;
    std::shared_ptr<juce::AudioBuffer<float>> snapshot;
    RenderPtr latestRender;
    std::atomic<bool> hasSnapshot { false };
    std::atomic<unsigned int> renderVersion { 0 };
    brv::RenderSettings lastSubmitted;
    bool haveSubmitted = false;

    // mailbox: message/render thread -> audio thread
    juce::SpinLock mailboxLock;
    BufferPtr mbPreview, mbCapture;
    bool mbPreviewFresh = false, mbCaptureFresh = false;

    // retire queue: audio thread -> message thread (so buffers are never freed on the audio thread)
    juce::SpinLock retireLock;
    std::vector<std::shared_ptr<const void>> retired, retiredDrain;
    std::shared_ptr<const void> stash;

    // audio-thread state
    BufferPtr audioPreview, audioCapture;
    brv::PlaybackEngine playback;
    juce::AudioBuffer<float> scratch;
    juce::SmoothedValue<float> inputGain, outputGain;
    std::atomic<int> pendingCommand { cmdNone };
    std::atomic<int> playMode { 0 };
    std::atomic<float> playPosNorm { 0.0f };

    // host info
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<int> tsNum { 4 }, tsDen { 4 };
    std::atomic<bool> hostHasTempo { false };

    RenderWorker worker;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReversaProcessor)
};
