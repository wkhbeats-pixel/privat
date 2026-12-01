#pragma once
#include "PluginProcessor.h"
#include "ui/ReversaLookAndFeel.h"
#include "ui/Widgets.h"

class ReversaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ReversaEditor (ReversaProcessor&);
    ~ReversaEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void showSettingsMenu();

    ReversaProcessor& proc;
    ui::ReversaLookAndFeel laf;

    // top bar
    juce::Label bpmLabel, tsLabel;
    juce::TextButton settingsButton { "SETTINGS" };

    // source + capture
    ui::SegmentedChoice modeSelect;
    ui::WaveformView waveform;
    juce::TextButton captureButton { "CAPTURE" }, playCaptureButton { "PLAY CAPTURE" }, previewButton { "PREVIEW" };
    ui::DragExportButton dragButton { "DRAG TO DAW" };

    // controls
    ui::SegmentedChoice lengthSelect, tremoloSelect;
    ui::KnobWithLabel sizeKnob, toneKnob, widthKnob, depthKnob, outputKnob;

    juce::Rectangle<int> topBar, capturePanel, controlsPanel, lengthTitle, tremoloTitle, divider;
    unsigned int lastWaveVersion = ~0u;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReversaEditor)
};
