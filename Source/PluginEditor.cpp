#include "PluginEditor.h"

using namespace ui;

ReversaEditor::ReversaEditor (ReversaProcessor& p)
    : juce::AudioProcessorEditor (&p),
      proc (p),
      modeSelect (p.apvts, "mode", { "VOCAL", "INSTRUMENT" }, 1001),
      waveform (p),
      lengthSelect (p.apvts, "length", { "1/4 BAR", "1/2 BAR", "1 BAR" }, 1002),
      tremoloSelect (p.apvts, "tremolo", { "OFF", "1/8", "1/16", "1/32" }, 1003),
      sizeKnob (p.apvts, "size", "SIZE"),
      toneKnob (p.apvts, "tone", "TONE"),
      widthKnob (p.apvts, "width", "WIDTH"),
      depthKnob (p.apvts, "depth", "DEPTH"),
      outputKnob (p.apvts, "output", "OUTPUT")
{
    setLookAndFeel (&laf);

    for (auto* l : { &bpmLabel, &tsLabel })
    {
        l->setJustificationType (juce::Justification::centred);
        l->setFont (juce::Font (15.0f, juce::Font::bold));
        l->setColour (juce::Label::textColourId, col::text);
        addAndMakeVisible (l);
    }

    addAndMakeVisible (settingsButton);
    settingsButton.onClick = [this] { showSettingsMenu(); };

    addAndMakeVisible (modeSelect);
    addAndMakeVisible (waveform);
    addAndMakeVisible (captureButton);
    addAndMakeVisible (playCaptureButton);
    addAndMakeVisible (previewButton);
    addAndMakeVisible (dragButton);
    addAndMakeVisible (lengthSelect);
    addAndMakeVisible (tremoloSelect);
    for (auto* k : { &sizeKnob, &toneKnob, &widthKnob, &depthKnob, &outputKnob })
        addAndMakeVisible (k);

    captureButton.onClick = [this] { proc.requestCaptureToggle(); };
    playCaptureButton.onClick = [this]
    {
        if (proc.getPlayMode() == 1) proc.requestStop(); else proc.requestPlayCapture();
    };
    previewButton.onClick = [this]
    {
        if (proc.getPlayMode() == 2) proc.requestStop(); else proc.requestPlayPreview();
    };
    dragButton.prepareFile = [this] { return proc.exportWav(); };
    dragButton.onClick = [this]                           // plain click: export and show the file
    {
        const auto f = proc.exportWav();
        if (f.existsAsFile()) f.revealToUser();
    };
    dragButton.setTooltip ("Drag onto a DAW track. Click to export and show the file.");

    setSize (900, 700);
    startTimerHz (30);
    timerCallback();
}

ReversaEditor::~ReversaEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void ReversaEditor::showSettingsMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "Open export folder");
    m.addItem (2, "Clear capture");
    m.addSeparator();
    m.addItem (3, "Reversa 0.1.0 - reverse reverb generator", false, false);

    juce::Component::SafePointer<ReversaEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton),
                     [safe] (int result)
                     {
                         if (safe == nullptr) return;
                         if (result == 1) ReversaProcessor::getExportFolder().revealToUser();
                         if (result == 2) safe->proc.clearCapture();
                     });
}

void ReversaEditor::timerCallback()
{
    const bool rec = proc.isRecording();
    const int playMode = proc.getPlayMode();
    const bool hasCap = proc.hasCapture();
    const bool hasRender = proc.getLatestRender() != nullptr;

    bpmLabel.setText (juce::String (proc.getHostBpm(), 1) + " BPM  " + (proc.hostProvidesTempo() ? "SYNC" : "(no host tempo)"),
                      juce::dontSendNotification);
    tsLabel.setText (juce::String (proc.getTimeSigNumerator()) + "/" + juce::String (proc.getTimeSigDenominator()),
                     juce::dontSendNotification);

    captureButton.setButtonText (rec ? "STOP" : "CAPTURE");
    captureButton.setToggleState (rec, juce::dontSendNotification);
    playCaptureButton.setToggleState (playMode == 1, juce::dontSendNotification);
    previewButton.setToggleState (playMode == 2, juce::dontSendNotification);

    playCaptureButton.setEnabled (hasCap && ! rec);
    previewButton.setEnabled (hasRender && ! rec);
    dragButton.setEnabled (hasRender && ! rec);

    // Tremolo on -> LENGTH is locked to 1/2 BAR
    const bool tremOn = juce::roundToInt (proc.apvts.getRawParameterValue ("tremolo")->load()) != 0;
    lengthSelect.setEnabled (! tremOn);
    depthKnob.setEnabled (tremOn);
    depthKnob.setAlpha (tremOn ? 1.0f : 0.45f);
    lengthSelect.setAlpha (tremOn ? 0.45f : 1.0f);

    if (rec || playMode != 0 || lastWaveVersion != proc.getRenderVersion())
    {
        lastWaveVersion = proc.getRenderVersion();
        waveform.repaint();
    }
}

void ReversaEditor::paint (juce::Graphics& g)
{
    g.fillAll (col::bg);

    // panels
    for (auto r : { capturePanel, controlsPanel })
    {
        g.setColour (col::panel);
        g.fillRoundedRectangle (r.toFloat(), 16.0f);
        g.setColour (col::border);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 16.0f, 1.0f);
    }

    // logo: five rising bars (a swell) + name
    auto logo = topBar.withWidth (44).withSizeKeepingCentre (36, 28).toFloat();
    for (int i = 0; i < 5; ++i)
    {
        const float h = logo.getHeight() * (0.25f + 0.15f * (float) i);
        g.setColour (col::accent.withAlpha (0.35f + 0.13f * (float) i));
        g.fillRoundedRectangle (logo.getX() + 7.2f * (float) i, logo.getCentreY() - h * 0.5f, 4.0f, h, 2.0f);
    }
    g.setColour (col::text);
    g.setFont (juce::Font (22.0f, juce::Font::bold));
    g.drawText ("REVERSA", topBar.withTrimmedLeft (56).withWidth (170), juce::Justification::centredLeft);
    g.setColour (col::textDim);
    g.setFont (juce::Font (11.0f, juce::Font::plain));
    g.drawText ("REVERSE REVERB", topBar.withTrimmedLeft (56).withWidth (170).translated (0, 18), juce::Justification::centredLeft);

    g.setColour (col::border);
    g.drawLine ((float) topBar.getX(), (float) topBar.getBottom() + 6.0f, (float) topBar.getRight(), (float) topBar.getBottom() + 6.0f);

    // section titles
    g.setColour (col::textDim);
    g.setFont (juce::Font (11.0f, juce::Font::bold));
    g.drawText ("LENGTH", lengthTitle, juce::Justification::centredLeft);
    g.drawText ("TREMOLO", tremoloTitle, juce::Justification::centredLeft);
    g.setColour (col::border);
    g.drawLine ((float) divider.getX(), (float) divider.getY(), (float) divider.getX(), (float) divider.getBottom());
}

void ReversaEditor::resized()
{
    auto r = getLocalBounds().reduced (20);

    // top bar
    topBar = r.removeFromTop (56);
    settingsButton.setBounds (topBar.removeFromRight (110).withSizeKeepingCentre (110, 32));
    auto mid = topBar.withSizeKeepingCentre (340, 32);
    bpmLabel.setBounds (mid.removeFromLeft (250));
    tsLabel.setBounds (mid);
    r.removeFromTop (16);

    // source selector
    modeSelect.setBounds (r.removeFromTop (34).removeFromLeft (260));
    r.removeFromTop (12);

    // capture panel
    capturePanel = r.removeFromTop (270);
    {
        auto cp = capturePanel.reduced (16);
        auto row = cp.removeFromBottom (48);
        cp.removeFromBottom (14);
        waveform.setBounds (cp);

        const int gap = 12;
        const int bw = (row.getWidth() - 3 * gap) / 4;
        for (auto* b : std::initializer_list<juce::Component*> { &captureButton, &playCaptureButton, &previewButton, &dragButton })
        {
            b->setBounds (row.removeFromLeft (bw));
            row.removeFromLeft (gap);
        }
    }
    r.removeFromTop (14);

    // controls panel
    controlsPanel = r;
    {
        auto c = controlsPanel.reduced (18, 14);
        auto left = c.removeFromLeft ((int) (c.getWidth() * 0.58f));
        divider = c.removeFromLeft (1).withTrimmedTop (4).withTrimmedBottom (4);
        c.removeFromLeft (17);
        auto right = c;

        lengthTitle = left.removeFromTop (14);
        lengthSelect.setBounds (left.removeFromTop (34).removeFromLeft (330));
        left.removeFromTop (8);
        const int kwL = left.getWidth() / 3;
        sizeKnob.setBounds (left.removeFromLeft (kwL));
        toneKnob.setBounds (left.removeFromLeft (kwL));
        widthKnob.setBounds (left);

        tremoloTitle = right.removeFromTop (14);
        tremoloSelect.setBounds (right.removeFromTop (34));
        right.removeFromTop (8);
        const int kwR = right.getWidth() / 2;
        depthKnob.setBounds (right.removeFromLeft (kwR));
        outputKnob.setBounds (right);
    }
}
