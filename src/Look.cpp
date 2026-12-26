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
    setColour (juce::PopupMenu::backgroundColourId, field);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, dim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, line.brighter (0.15f));
    setColour (juce::PopupMenu::highlightedTextColourId, text);
    setColour (juce::TextButton::buttonColourId, line);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::AlertWindow::backgroundColourId, field);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, line);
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

juce::Font LimiterLook::getTextButtonFont (juce::TextButton&, int) { return font (13.5f, 600); }
juce::Font LimiterLook::getPopupMenuFont() { return font (14.0f, 500); }

void LimiterLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down)
{
    g.setColour ((down ? c.brighter (0.25f) : over ? c.brighter (0.12f) : c).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.45f));
    g.fillRoundedRectangle (b.getLocalBounds().toFloat(), 6.0f);
}

void LimiterLook::drawTableHeaderBackground (juce::Graphics& g, juce::TableHeaderComponent& h)
{
    g.fillAll (field);
    g.setColour (line);
    g.fillRect (h.getLocalBounds().removeFromBottom (1));
}

void LimiterLook::drawTableHeaderColumn (juce::Graphics& g, juce::TableHeaderComponent&, const juce::String& name, int, int width, int height, bool over, bool, int flags)
{
    const bool up = (flags & juce::TableHeaderComponent::sortedForwards) != 0, down = (flags & juce::TableHeaderComponent::sortedBackwards) != 0;
    g.setColour (over || up || down ? text : dim);
    g.setFont (font (12.0f, up || down ? 600 : 500));
    g.drawText (name, 6, 0, width - 8, height, juce::Justification::centredLeft);
    if (up || down)
    {
        const float x = 12.0f + juce::GlyphArrangement::getStringWidth (font (12.0f, 600), name), y = (float) height * 0.5f;
        juce::Path p;
        p.addTriangle (x, y + (up ? 2.5f : -2.5f), x + 7.0f, y + (up ? 2.5f : -2.5f), x + 3.5f, y + (up ? -2.5f : 2.5f));
        g.fillPath (p);
    }
}

//==============================================================================
Choices::Choices (juce::StringArray names, juce::StringArray tips)
{
    for (int i = 0; i < names.size(); ++i)
    {
        auto* b = buttons.add (new Choice (names[i]));
        b->setTooltip (tips[i]);
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        b->setWantsKeyboardFocus (false);
        b->setToggleState (i == 0, juce::dontSendNotification);
        b->onClick = [this, i, b] { if (b->getToggleState() && chosen != i) { chosen = i; if (onChange) onChange(); } };
        addAndMakeVisible (b);
    }
}

void Choices::setIndex (int i)
{
    chosen = juce::jlimit (0, buttons.size() - 1, i);
    for (int k = 0; k < buttons.size(); ++k) buttons[k]->setToggleState (k == chosen, juce::dontSendNotification);
}

void Choices::paint (juce::Graphics& g)
{
    g.setColour (bg.interpolatedWith (field, 0.5f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
    g.setColour (line);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 1.0f);
}

void Choices::resized()
{
    auto r = getLocalBounds().reduced (2);
    const int w = r.getWidth() / juce::jmax (1, buttons.size());
    for (auto* b : buttons) b->setBounds (r.removeFromLeft (w));
}

void Choices::Choice::paintButton (juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    const auto* all = findParentComponentOfClass<Choices>();
    const int me = all != nullptr ? all->buttons.indexOf (this) : -1;
    const bool coloured = all != nullptr && juce::isPositiveAndBelow (me, all->colours.size());
    if (on)
    {
        g.setColour (coloured ? all->colours[me] : line.brighter (0.25f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.5f);
    }
    g.setColour (on && coloured ? bg : on || over ? ui::text : dim);
    g.setFont (font (12.5f, on ? 600 : 500));
    g.drawText (getName(), getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
void ui::drawCard (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& number, const juce::String& title)
{
    g.setColour (field);
    g.fillRoundedRectangle (area.toFloat(), 8.0f);
    auto head = area.reduced (kCardPad, 0).removeFromTop (kCardHead);
    g.setFont (font (13.0f, 600));
    g.setColour (dim);
    g.drawText (number, head.removeFromLeft (16), juce::Justification::centredLeft);
    g.setColour (text);
    g.drawText (title, head, juce::Justification::centredLeft);
}
