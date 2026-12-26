#include "Look.h"

using namespace ui;

//==============================================================================
LimiterLook::LimiterLook()
{
    setDefaultSansSerifTypeface (font (14.0f).getTypefacePtr());
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::highlightColourId, music.withAlpha (0.4f));
    setColour (juce::TextEditor::backgroundColourId, field);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::focusedOutlineColourId, music);
    setColour (juce::CaretComponent::caretColourId, text);
    setColour (juce::TooltipWindow::backgroundColourId, field);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, line);
}

void LimiterLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (5.0f);
    const float r = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
    const auto c = area.getCentre();
    const float angle = start + pos * (end - start);
    const bool hot = s.isMouseOverOrDragging() || s.hasKeyboardFocus (true);

    g.setColour (hot ? field.brighter (0.12f) : field.brighter (0.05f));
    g.fillEllipse (juce::Rectangle<float> (r * 1.5f, r * 1.5f).withCentre (c));

    const juce::PathStrokeType stroke (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path track, value;
    track.addCentredArc (c.x, c.y, r - 2, r - 2, 0, start, end, true);
    g.setColour (line);
    g.strokePath (track, stroke);
    if (pos > 0.001f)
    {
        value.addCentredArc (c.x, c.y, r - 2, r - 2, 0, start, angle, true);
        g.setColour (music.brighter (0.25f));
        g.strokePath (value, stroke);
    }
    g.setColour (text);
    g.drawLine ({ c.getPointOnCircumference (r * 0.42f, angle), c.getPointOnCircumference (r * 0.68f, angle) }, 2.5f);
}

void LimiterLook::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const float alpha = s.isEnabled() ? 1.0f : 0.35f, mid = (float) y + (float) h * 0.5f;
    const bool hot = s.isEnabled() && (s.isMouseOverOrDragging() || s.hasKeyboardFocus (true));
    g.setColour ((hot ? line.brighter (0.2f) : line).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle ((float) x, mid - 1.5f, (float) w, 3.0f, 1.5f);
    // filled from zero: from the left, or from the middle when the setting goes both ways
    const float zero = s.getMinimum() < 0.0 && s.getMaximum() > 0.0 ? (float) x + (float) w * 0.5f : (float) x;
    g.setColour (music.brighter (0.25f).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (juce::jmin (zero, pos), mid - 1.5f, std::abs (pos - zero), 3.0f, 1.5f);
    g.setColour (text.withMultipliedAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (hot ? 11.0f : 9.0f, hot ? 11.0f : 9.0f).withCentre ({ pos, mid }));
}

juce::Slider::SliderLayout LimiterLook::getSliderLayout (juce::Slider& s)
{
    auto b = s.getLocalBounds();
    juce::Slider::SliderLayout l;
    if (! s.isRotary())
    {
        l.textBoxBounds = b.removeFromRight (s.getTextBoxWidth());
        l.sliderBounds = b.reduced (7, 0);
        return l;
    }
    l.sliderBounds = b.removeFromLeft (b.getHeight());
    b.removeFromLeft (14);
    l.textBoxBounds = b.withSizeKeepingCentre (b.getWidth(), 34).translated (0, 2);
    return l;
}

juce::Label* LimiterLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (s.isRotary() ? font (22.0f, 500) : font (12.5f, 500));
    l->setJustificationType (juce::Justification::centredLeft);
    l->setBorderSize ({ 0, 0, 0, 0 });
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

void LimiterLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat();
    auto pill = r.removeFromRight (34.0f).withSizeKeepingCentre (32.0f, 18.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? wide : (over ? line.brighter (0.2f) : line));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour (on ? bg : dim);
    g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ on ? pill.getRight() - 9.0f : pill.getX() + 9.0f, pill.getCentreY() }));
    g.setColour (on || over ? text : dim);
    g.setFont (font (13.0f, 500));
    g.drawText (b.getButtonText(), r.withTrimmedRight (8.0f), juce::Justification::centredRight);
}
