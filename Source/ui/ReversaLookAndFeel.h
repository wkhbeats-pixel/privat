#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace ui
{
namespace col
{
    const juce::Colour bg         (0xff0c0c10);
    const juce::Colour panel      (0xff15151b);
    const juce::Colour panelLight (0xff1d1d26);
    const juce::Colour border     (0xff2c2c3a);
    const juce::Colour accent     (0xffb69cff);   // lavender
    const juce::Colour accentDeep (0xff7b5cff);   // purple
    const juce::Colour text       (0xffe8e6f2);
    const juce::Colour textDim    (0xff8c88a0);
}

class ReversaLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ReversaLookAndFeel()
    {
        setColour (juce::Slider::textBoxTextColourId, col::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Label::textColourId, col::text);
        setColour (juce::PopupMenu::backgroundColourId, col::panel);
        setColour (juce::PopupMenu::textColourId, col::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accentDeep);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (8.0f);
        const float d = juce::jmin (bounds.getWidth(), bounds.getHeight());
        const auto c = bounds.getCentre();
        const float r = d * 0.5f;
        const float angle = startAngle + pos * (endAngle - startAngle);
        const bool enabled = s.isEnabled();

        g.setColour (col::panelLight);
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre (c));
        g.setColour (col::border);
        g.drawEllipse (juce::Rectangle<float> (d, d).withCentre (c), 1.0f);

        juce::Path track;
        track.addCentredArc (c.x, c.y, r - 5.0f, r - 5.0f, 0.0f, startAngle, endAngle, true);
        g.setColour (col::border);
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        juce::Path value;
        value.addCentredArc (c.x, c.y, r - 5.0f, r - 5.0f, 0.0f, startAngle, angle, true);
        const auto ac = enabled ? col::accent : col::textDim;
        g.setColour (ac.withAlpha (0.18f));
        g.strokePath (value, juce::PathStrokeType (8.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (ac);
        g.strokePath (value, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const auto p1 = c.getPointOnCircumference (r * 0.35f, angle);
        const auto p2 = c.getPointOnCircumference (r - 12.0f, angle);
        g.setColour (col::text);
        g.drawLine (juce::Line<float> (p1, p2), 2.5f);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool highlighted, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (1.5f);
        const float corner = juce::jmin (r.getHeight() * 0.5f, 16.0f);
        const bool on = b.getToggleState();
        const bool enabled = b.isEnabled();

        auto fill = on ? col::accentDeep.withAlpha (0.28f) : col::panelLight;
        if (highlighted && enabled) fill = fill.brighter (0.12f);
        if (down && enabled)        fill = fill.brighter (0.25f);

        if (on && enabled)
        {
            g.setColour (col::accent.withAlpha (0.14f));
            g.drawRoundedRectangle (r.expanded (2.0f), corner + 2.0f, 3.0f);
        }
        g.setColour (fill);
        g.fillRoundedRectangle (r, corner);
        g.setColour (on && enabled ? col::accent : col::border);
        g.drawRoundedRectangle (r, corner, on ? 1.5f : 1.0f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const bool on = b.getToggleState();
        g.setFont (juce::Font (b.getHeight() > 40 ? 14.0f : 12.0f, juce::Font::bold));
        g.setColour (! b.isEnabled() ? col::textDim.withAlpha (0.5f) : (on ? col::accent.brighter (0.3f) : col::text));
        g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
    }
};
} // namespace ui
