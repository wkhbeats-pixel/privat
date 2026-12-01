#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "ReversaLookAndFeel.h"
#include "../PluginProcessor.h"

namespace ui
{
// Radio-style buttons bound to a choice parameter.
class SegmentedChoice : public juce::Component
{
public:
    SegmentedChoice (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramID,
                     const juce::StringArray& labels, int radioGroup)
        : attachment (*apvts.getParameter (paramID), [this] (float v) { setSelected ((int) std::round (v)); })
    {
        for (int i = 0; i < labels.size(); ++i)
        {
            auto* b = buttons.add (new juce::TextButton (labels[i]));
            b->setClickingTogglesState (true);
            b->setRadioGroupId (radioGroup);
            b->onClick = [this, i]
            {
                if (buttons[i]->getToggleState())
                    attachment.setValueAsCompleteGesture ((float) i);
            };
            addAndMakeVisible (b);
        }
        attachment.sendInitialUpdate();
    }

    void resized() override
    {
        auto r = getLocalBounds();
        const int gap = 6;
        const int n = buttons.size();
        const int w = (r.getWidth() - gap * (n - 1)) / juce::jmax (1, n);
        for (auto* b : buttons)
        {
            b->setBounds (r.removeFromLeft (w));
            r.removeFromLeft (gap);
        }
    }

private:
    void setSelected (int idx)
    {
        for (int i = 0; i < buttons.size(); ++i)
            buttons[i]->setToggleState (i == idx, juce::dontSendNotification);
    }

    juce::OwnedArray<juce::TextButton> buttons;      // must be declared before the attachment
    juce::ParameterAttachment attachment;
};

// Title + rotary knob + value text, bound to a float parameter.
class KnobWithLabel : public juce::Component
{
public:
    KnobWithLabel (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramID, const juce::String& title)
        : attachment (*apvts.getParameter (paramID), slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
        addAndMakeVisible (slider);

        name.setText (title, juce::dontSendNotification);
        name.setJustificationType (juce::Justification::centred);
        name.setFont (juce::Font (12.0f, juce::Font::bold));
        name.setColour (juce::Label::textColourId, col::textDim);
        addAndMakeVisible (name);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        name.setBounds (r.removeFromTop (18));
        slider.setBounds (r);
    }

private:
    juce::Slider slider;                             // must be declared before the attachment
    juce::Label name;
    juce::SliderParameterAttachment attachment;
};

// Click: export + show the file. Drag: start a real file drag to the DAW.
class DragExportButton : public juce::TextButton
{
public:
    explicit DragExportButton (const juce::String& text) : juce::TextButton (text) {}
    std::function<juce::File()> prepareFile;

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragStarted && isEnabled() && e.getDistanceFromDragStart() > 6)
        {
            dragStarted = true;
            if (prepareFile)
            {
                const auto f = prepareFile();
                if (f.existsAsFile())
                    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
            }
            return;
        }
        if (! dragStarted)
            juce::TextButton::mouseDrag (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragStarted)
        {
            dragStarted = false;
            setState (buttonNormal);
            return;
        }
        juce::TextButton::mouseUp (e);
    }

private:
    bool dragStarted = false;
};

// Result waveform: swell (tinted) + sound, onset marker, playhead, recording status.
class WaveformView : public juce::Component
{
public:
    explicit WaveformView (ReversaProcessor& p) : proc (p) {}

    void resized() override { cachedVersion = ~0u; }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (col::bg);
        g.fillRoundedRectangle (b, 12.0f);
        g.setColour (col::border);
        g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);
        auto area = b.reduced (14.0f, 12.0f);

        g.setFont (juce::Font (13.0f, juce::Font::bold));

        if (proc.isRecording())
        {
            const float secs = proc.getCaptureSeconds();
            g.setColour (col::accent);
            g.drawText ("RECORDING  " + juce::String (secs, 1) + " s", area.toNearestInt(), juce::Justification::centred);
            const float frac = juce::jlimit (0.0f, 1.0f, secs / (float) ReversaProcessor::kMaxCaptureSeconds);
            g.setColour (col::accentDeep);
            g.fillRoundedRectangle (area.getX(), area.getBottom() - 4.0f, area.getWidth() * frac, 4.0f, 2.0f);
            return;
        }

        auto res = proc.getLatestRender();
        if (res == nullptr)
        {
            g.setColour (col::textDim);
            g.drawText (proc.hasCapture() ? "RENDERING..." : "Press CAPTURE, play audio through the track, press STOP",
                        area.toNearestInt(), juce::Justification::centred);
            return;
        }

        const int width = juce::jmax (1, (int) area.getWidth());
        if (cachedVersion != proc.getRenderVersion() || (int) peaks.size() != width * 2)
            rebuild (*res, width);

        const float total = (float) res->audio.getNumSamples();
        const float leadX = area.getX() + area.getWidth() * (float) res->leadInSamples / total;

        g.setColour (col::accentDeep.withAlpha (0.10f));
        g.fillRect (juce::Rectangle<float> (area.getX(), area.getY(), leadX - area.getX(), area.getHeight()));

        const float cy = area.getCentreY();
        const float half = area.getHeight() * 0.5f;
        for (int i = 0; i < width; ++i)
        {
            const float x = area.getX() + (float) i + 0.5f;
            const float mn = peaks[(size_t) i * 2], mx = peaks[(size_t) i * 2 + 1];
            g.setColour (x < leadX ? col::accent.withAlpha (0.85f) : col::text.withAlpha (0.75f));
            g.drawLine (x, cy - mx * half, x, cy - mn * half + 1.0f, 1.0f);
        }

        g.setColour (col::accent);
        const float dashes[] = { 4.0f, 4.0f };
        g.drawDashedLine (juce::Line<float> (leadX, area.getY(), leadX, area.getBottom()), dashes, 2, 1.0f);
        g.setFont (juce::Font (10.0f, juce::Font::bold));
        g.drawText ("SOUND STARTS (ON GRID)", juce::Rectangle<float> (leadX + 4.0f, area.getY(), 160.0f, 12.0f),
                    juce::Justification::left);

        if (proc.getPlayMode() == 2)
        {
            const float px = area.getX() + area.getWidth() * proc.getPlayheadNorm();
            g.setColour (col::text);
            g.drawLine (px, area.getY(), px, area.getBottom(), 1.5f);
        }
    }

private:
    void rebuild (const brv::RenderResult& res, int width)
    {
        peaks.assign ((size_t) width * 2, 0.0f);
        const int n = res.audio.getNumSamples();
        const double perPx = (double) n / (double) width;
        for (int i = 0; i < width; ++i)
        {
            const int s0 = (int) (i * perPx);
            const int s1 = juce::jmin (n, juce::jmax (s0 + 1, (int) ((i + 1) * perPx)));
            float mn = 0.0f, mx = 0.0f;
            for (int ch = 0; ch < res.audio.getNumChannels(); ++ch)
            {
                const float* d = res.audio.getReadPointer (ch);
                for (int k = s0; k < s1; ++k) { mn = juce::jmin (mn, d[k]); mx = juce::jmax (mx, d[k]); }
            }
            peaks[(size_t) i * 2] = juce::jlimit (-1.0f, 1.0f, mn);
            peaks[(size_t) i * 2 + 1] = juce::jlimit (-1.0f, 1.0f, mx);
        }
        cachedVersion = proc.getRenderVersion();
    }

    ReversaProcessor& proc;
    std::vector<float> peaks;
    unsigned int cachedVersion = ~0u;
};
} // namespace ui
