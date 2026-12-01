#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    // Transparent below 0.9, smooth limiting above. Protects against clipping.
    float softClip (float x) noexcept
    {
        const float a = std::abs (x);
        if (a <= 0.9f) return x;
        const float y = 0.9f + 0.1f * std::tanh ((a - 0.9f) / 0.1f);
        return x < 0.0f ? -y : y;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout ReversaProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto percent = AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; })
        .withValueFromStringFunction ([] (const String& t) { return t.getFloatValue() / 100.0f; });

    auto toneAttr = AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int)
        {
            if (std::abs (v - 0.5f) < 0.02f) return String ("FLAT");
            const int pct = roundToInt (std::abs (v - 0.5f) * 200.0f);
            return (v < 0.5f ? String ("DARK ") : String ("BRIGHT ")) + String (pct) + " %";
        })
        .withValueFromStringFunction ([] (const String& t)
        {
            const float x = t.retainCharacters ("0123456789.").getFloatValue() / 200.0f;
            return t.containsIgnoreCase ("dark") ? 0.5f - x : 0.5f + x;
        });

    auto dbAttr = AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; });

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Source",
                                                        StringArray { "VOCAL", "INSTRUMENT" }, 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "length", 1 }, "Length",
                                                        StringArray { "1/4 BAR", "1/2 BAR", "1 BAR" }, 1));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "size", 1 }, "Size",
                                                       NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone",
                                                       NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, toneAttr));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                                                       NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, percent));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "tremolo", 1 }, "Tremolo",
                                                        StringArray { "OFF", "1/8", "1/16", "1/32" }, 0));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "depth", 1 }, "Depth",
                                                       NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                                                       NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, dbAttr));
    return layout;
}

//==============================================================================
ReversaProcessor::ReversaProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout()),
      worker (*this)
{
    retired.reserve (16);
    retiredDrain.reserve (16);
    worker.startThread();
    startTimerHz (30);
}

ReversaProcessor::~ReversaProcessor()
{
    stopTimer();
    worker.invalidate();
    worker.stopThread (3000);
}

bool ReversaProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void ReversaProcessor::prepareToPlay (double sr, int samplesPerBlock)
{
    if (hasSnapshot.load() && std::abs (snapshotRate.load() - sr) > 0.5)
        clearCapture();                                   // a capture made at another rate would play at the wrong speed

    sampleRate.store (sr);
    recording.store (false);
    captureWritePos.store (0);
    captureBuffer.setSize (2, (int) (kMaxCaptureSeconds * sr), false, true, false);
    scratch.setSize (2, juce::jmax (samplesPerBlock, 4096), false, true, false);

    playback.prepare (sr, [this] (std::shared_ptr<const void> p) { retire (std::move (p)); });
    inputGain.reset (sr, 0.010);
    inputGain.setCurrentAndTargetValue (1.0f);
    outputGain.reset (sr, 0.030);
    outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("output")->load()));
}

//==============================================================================
// Audio thread
void ReversaProcessor::readHostInfo()
{
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
            {
                hostBpm.store (*bpm);
                hostHasTempo.store (true);
            }
            if (auto ts = pos->getTimeSignature())
            {
                tsNum.store (ts->numerator);
                tsDen.store (ts->denominator);
            }
        }
}

void ReversaProcessor::retire (std::shared_ptr<const void> p)
{
    if (p == nullptr) return;
    juce::SpinLock::ScopedTryLockType l (retireLock);
    if (l.isLocked() && retired.size() < retired.capacity())
    {
        retired.push_back (std::move (p));
        return;
    }
    stash = std::move (p);   // try again later (rare)
}

void ReversaProcessor::pullMailbox()
{
    BufferPtr p, c;
    bool gotP = false, gotC = false;
    {
        juce::SpinLock::ScopedTryLockType l (mailboxLock);
        if (l.isLocked())
        {
            if (mbPreviewFresh) { p = mbPreview; gotP = true; mbPreviewFresh = false; }
            if (mbCaptureFresh) { c = mbCapture; gotC = true; mbCaptureFresh = false; }
        }
    }

    if (stash != nullptr)
    {
        auto s = std::move (stash);
        stash = nullptr;
        retire (std::move (s));
    }

    if (gotP)
    {
        retire (std::move (audioPreview));
        audioPreview = std::move (p);
        if (playMode.load() == 2)
        {
            if (audioPreview != nullptr && playback.isActive()) playback.replaceKeepingPosition (audioPreview);
            else playback.reset();
        }
    }
    if (gotC)
    {
        retire (std::move (audioCapture));
        audioCapture = std::move (c);
        if (playMode.load() == 1) playback.reset();
    }
}

void ReversaProcessor::handleCommand()
{
    switch (pendingCommand.exchange (cmdNone))
    {
        case cmdStartCapture:
            playback.reset();
            captureWritePos.store (0);
            recording.store (true);
            break;
        case cmdStopCapture:
            if (recording.load()) finishCapture();
            break;
        case cmdPlayCapture:
            if (! recording.load() && audioCapture != nullptr) { playback.start (audioCapture); playMode.store (1); }
            break;
        case cmdPlayPreview:
            if (! recording.load() && audioPreview != nullptr) { playback.start (audioPreview); playMode.store (2); }
            break;
        case cmdStop:
            playback.stop();
            break;
        default: break;
    }
}

void ReversaProcessor::recordInput (const juce::AudioBuffer<float>& in)
{
    const int n = in.getNumSamples();
    const int maxN = captureBuffer.getNumSamples();
    const int pos = captureWritePos.load();
    const int count = juce::jmin (n, maxN - pos);
    if (count > 0 && in.getNumChannels() > 0)
    {
        captureBuffer.copyFrom (0, pos, in, 0, 0, count);
        captureBuffer.copyFrom (1, pos, in, juce::jmin (1, in.getNumChannels() - 1), 0, count);   // mono -> both
    }
    captureWritePos.store (pos + juce::jmax (0, count));
    if (pos + count >= maxN)
        finishCapture();
}

void ReversaProcessor::finishCapture()
{
    recording.store (false);
    captureFinished.store (true);
}

void ReversaProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    for (int ch = getTotalNumInputChannels(); ch < numCh; ++ch)
        buffer.clear (ch, 0, numSamples);

    readHostInfo();
    pullMailbox();
    handleCommand();

    if (recording.load())
        recordInput (buffer);                              // record the clean input (before any muting)

    // The input is muted (with a short ramp) while a capture/preview plays, to avoid doubling.
    inputGain.setTargetValue (playback.isActive() ? 0.0f : 1.0f);
    if (inputGain.isSmoothing() || inputGain.getTargetValue() < 1.0f)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = inputGain.getNextValue();
            for (int ch = 0; ch < numCh; ++ch)
                buffer.getWritePointer (ch)[i] *= g;
        }
    }

    outputGain.setTargetValue (juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("output")->load()));

    if (playback.isActive())
    {
        const int chunkMax = scratch.getNumSamples();
        for (int start = 0; start < numSamples; start += chunkMax)
        {
            const int m = juce::jmin (chunkMax, numSamples - start);
            scratch.clear (0, 0, m);
            scratch.clear (1, 0, m);
            playback.process (scratch, m);

            const float* sl = scratch.getReadPointer (0);
            const float* sr = scratch.getReadPointer (1);
            for (int i = 0; i < m; ++i)
            {
                const float g = outputGain.getNextValue();
                const float l = softClip (sl[i] * g);
                const float r = softClip (sr[i] * g);
                if (numCh == 1)
                    buffer.getWritePointer (0)[start + i] += 0.5f * (l + r);
                else
                {
                    buffer.getWritePointer (0)[start + i] += l;
                    buffer.getWritePointer (1)[start + i] += r;
                }
            }
        }
    }
    else
        outputGain.skip (numSamples);

    if (playback.isActive())
    {
        const int len = playback.getLength();
        playPosNorm.store (len > 0 ? (float) playback.getPosition() / (float) len : 0.0f);
    }
    else
    {
        playPosNorm.store (0.0f);
        playMode.store (0);
    }
}

//==============================================================================
// UI -> audio thread
void ReversaProcessor::requestCaptureToggle()
{
    pendingCommand.store (recording.load() ? cmdStopCapture : cmdStartCapture);
}
void ReversaProcessor::requestPlayCapture() { pendingCommand.store (cmdPlayCapture); }
void ReversaProcessor::requestPlayPreview() { pendingCommand.store (cmdPlayPreview); }
void ReversaProcessor::requestStop()        { pendingCommand.store (cmdStop); }

//==============================================================================
// Message thread
brv::RenderSettings ReversaProcessor::makeSettings() const
{
    brv::RenderSettings s;
    s.sampleRate = snapshotRate.load();
    s.bpm = hostBpm.load();
    s.timeSigNumerator = tsNum.load();
    s.timeSigDenominator = tsDen.load();
    s.mode = (brv::SourceMode) juce::roundToInt (apvts.getRawParameterValue ("mode")->load());
    s.length = (brv::LengthChoice) juce::roundToInt (apvts.getRawParameterValue ("length")->load());
    s.tremolo = (brv::TremoloDivision) juce::roundToInt (apvts.getRawParameterValue ("tremolo")->load());
    s.size = apvts.getRawParameterValue ("size")->load();
    s.tone = apvts.getRawParameterValue ("tone")->load();
    s.width = apvts.getRawParameterValue ("width")->load();
    s.depth = apvts.getRawParameterValue ("depth")->load();
    return s;
}

std::shared_ptr<juce::AudioBuffer<float>> ReversaProcessor::getSnapshot() const
{
    const juce::ScopedLock sl (stateLock);
    return snapshot;
}

ReversaProcessor::RenderPtr ReversaProcessor::getLatestRender() const
{
    const juce::ScopedLock sl (stateLock);
    return latestRender;
}

void ReversaProcessor::publishResult (std::unique_ptr<brv::RenderResult> result)
{
    RenderPtr res (std::move (result));
    BufferPtr buf (res, &res->audio);                      // aliasing: keeps the RenderResult alive
    {
        const juce::ScopedLock sl (stateLock);
        latestRender = res;
    }
    {
        const juce::SpinLock::ScopedLockType sl (mailboxLock);
        mbPreview = buf;
        mbPreviewFresh = true;
    }
    ++renderVersion;
}

void ReversaProcessor::handleCaptureFinished()
{
    const double sr = sampleRate.load();
    const int len = juce::jmin (captureWritePos.load(), captureBuffer.getNumSamples());
    if (len < (int) (0.1 * sr))
        return;

    auto snap = std::make_shared<juce::AudioBuffer<float>> (2, len);
    for (int ch = 0; ch < 2; ++ch)
        snap->copyFrom (ch, 0, captureBuffer, ch, 0, len);

    snapshotRate.store (sr);
    {
        const juce::ScopedLock sl (stateLock);
        snapshot = snap;
    }
    hasSnapshot.store (true);
    {
        const juce::SpinLock::ScopedLockType sl (mailboxLock);
        mbCapture = snap;
        mbCaptureFresh = true;
    }
    lastSubmitted = makeSettings();
    haveSubmitted = true;
    worker.request();
}

void ReversaProcessor::clearCapture()
{
    worker.invalidate();
    pendingCommand.store (cmdStop);
    hasSnapshot.store (false);
    {
        const juce::ScopedLock sl (stateLock);
        snapshot = nullptr;
        latestRender = nullptr;
    }
    {
        const juce::SpinLock::ScopedLockType sl (mailboxLock);
        mbPreview = nullptr; mbCapture = nullptr;
        mbPreviewFresh = true; mbCaptureFresh = true;
    }
    haveSubmitted = false;
    ++renderVersion;
}

// Tremolo ON forces LENGTH to 1/2 BAR (the engine enforces it too).
void ReversaProcessor::syncTremoloLengthLock()
{
    const int trem = juce::roundToInt (apvts.getRawParameterValue ("tremolo")->load());
    const int len = juce::roundToInt (apvts.getRawParameterValue ("length")->load());
    if (trem != 0 && len != 1)
        if (auto* p = apvts.getParameter ("length"))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (1.0f));
            p->endChangeGesture();
        }
}

void ReversaProcessor::timerCallback()
{
    {
        const juce::SpinLock::ScopedLockType l (retireLock);
        retiredDrain.swap (retired);
    }
    retiredDrain.clear();                                  // old buffers are freed here, not on the audio thread

    if (captureFinished.exchange (false))
        handleCaptureFinished();

    syncTremoloLengthLock();

    // Re-render when a parameter or the host tempo / time signature changed.
    if (hasSnapshot.load())
    {
        const auto s = makeSettings();
        if (! haveSubmitted || s != lastSubmitted)
        {
            lastSubmitted = s;
            haveSubmitted = true;
            worker.request();
        }
    }
}

void ReversaProcessor::RenderWorker::run()
{
    while (! threadShouldExit())
    {
        wait (-1);
        while (! threadShouldExit())
        {
            const int gen = generation.load();
            auto snap = owner.getSnapshot();
            if (snap == nullptr) break;

            auto result = brv::ReverseReverbEngine::render (*snap, owner.makeSettings(),
                [this, gen] { return threadShouldExit() || generation.load() != gen; });

            if (result != nullptr && generation.load() == gen)
                owner.publishResult (std::move (result));
            if (generation.load() == gen)
                break;                                     // nothing newer requested
        }
    }
}

//==============================================================================
juce::File ReversaProcessor::getExportFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Reversa");
    dir.createDirectory();
    return dir;
}

juce::File ReversaProcessor::exportWav()
{
    auto res = getLatestRender();
    if (res == nullptr || res->audio.getNumSamples() == 0)
        return {};

    const auto settings = makeSettings();
    const char* lenName = "half";
    switch (brv::ReverseReverbEngine::effectiveLength (settings))
    {
        case brv::LengthChoice::QuarterBar: lenName = "quarter"; break;
        case brv::LengthChoice::HalfBar:    lenName = "half";    break;
        case brv::LengthChoice::OneBar:     lenName = "1bar";    break;
    }

    auto file = getExportFolder().getChildFile ("Reversa_" + juce::String (juce::roundToInt (res->bpm)) + "bpm_"
                                                + lenName + "_" + juce::Time::getCurrentTime().formatted ("%H%M%S") + ".wav");
    file.deleteFile();

    auto stream = std::make_unique<juce::FileOutputStream> (file);
    if (! stream->openedOk())
        return {};

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), res->sampleRate, 2, 24,
                                                                           juce::StringPairArray(), 0));
    if (writer == nullptr)
        return {};
    stream.release();                                      // the writer owns the stream now

    juce::AudioBuffer<float> out (res->audio);
    out.applyGain (juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("output")->load()));

    float peak = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        peak = juce::jmax (peak, out.getMagnitude (ch, 0, out.getNumSamples()));
    if (peak > 0.989f)
        out.applyGain (0.989f / peak);                     // never export clipped audio

    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    writer.reset();                                        // flush + close
    return file;
}

//==============================================================================
void ReversaProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void ReversaProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* ReversaProcessor::createEditor() { return new ReversaEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ReversaProcessor(); }
