#include "Look.h"

using namespace ui;

//==============================================================================
namespace
{
juce::File lightFile() { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Oreades").getChildFile ("light.txt"); }
bool& morningNow() { static bool m = lightFile().loadFileAsString().trim() == "morning"; return m; }
}

bool ui::isMorning() { return morningNow(); }

void ui::setMorning (bool m)
{
    if (m == morningNow()) return;
    morningNow() = m;
    lightFile().getParentDirectory().createDirectory();
    lightFile().replaceWithText (m ? "morning" : "dusk");
}

const Inks& ui::sky()
{
    using C = juce::Colour;
    static const Inks dusk { C (0xfff6ece4), C (0xb8f6ece4), C (0x33f6ece4), C (0x400a0f1c), C (0x990d1322), C (0xffdcb9a9), C (0xffff9d62), C (0xfff5d283), C (0xffcdb4f5), C (0xffb9dca9) };
    static const Inks morning { C (0xff16323c), C (0xc016323c), C (0x3816323c), C (0x80fbfaf4), C (0xb8f4f1e8), C (0xff3f6876), C (0xffd8461c), C (0xffa87410), C (0xff7650b8), C (0xff2f7a3c) };
    return isMorning() ? morning : dusk;
}

const Inks& ui::ground()
{
    using C = juce::Colour;
    static const Inks dusk { C (0xfff6efe8), C (0xa8f6efe8), C (0x2ef6efe8), C (0x12f6efe8), C (0xff0b101c), C (0xffdcb9a9), C (0xfff6935f), C (0xfff2c879), C (0xffc3a6f2), C (0xffa9cfa0) };
    static const Inks morning { C (0xfff6efe8), C (0xb4f6efe8), C (0x33f6efe8), C (0x14f6efe8), C (0xff142e39), C (0xffa9c4ca), C (0xffff8a5e), C (0xfff2c879), C (0xffc9b0f4), C (0xffa9d3a0) };
    return isMorning() ? morning : dusk;
}

juce::Colour ui::groundColour() { return ground().bg; }

void ui::drawSky (juce::Graphics& g, juce::Rectangle<float> r)
{
    using C = juce::Colour;
    const bool m = isMorning();
    juce::ColourGradient air (m ? C (0xffb9cfd6) : C (0xff141c2b), 0.0f, r.getY(), m ? C (0xfff1dfca) : C (0xff8a6271), 0.0f, r.getBottom(), false);
    air.addColour (0.45, m ? C (0xffd6dedb) : C (0xff2a344c));
    air.addColour (0.80, m ? C (0xffeae3d4) : C (0xff594f6b));
    g.setGradientFill (air);
    g.fillRect (r);
    const auto light = m ? C (0xc0fff4de) : C (0x70ffb890);     // the sun, just under the horizon
    const float x = r.getX() + 0.62f * r.getWidth();
    juce::ColourGradient glow (light, x, r.getBottom(), light.withAlpha (0.0f), x + 0.36f * r.getWidth(), r.getBottom(), true);
    glow.addColour (0.5, light.withMultipliedAlpha (0.36f));
    g.setGradientFill (glow);
    g.fillRect (r);
}

//==============================================================================
LimiterLook::LimiterLook (bool inFrontOfTheSky) : onSky (inFrontOfTheSky)
{
    setDefaultSansSerifTypeface (font (14.0f).getTypefacePtr());
    refresh();
}

const Inks& LimiterLook::of (const juce::Component& c)
{
    if (auto* l = dynamic_cast<LimiterLook*> (&c.getLookAndFeel())) return l->inks();
    return ground();
}

void LimiterLook::refresh()
{
    const auto& [text, dim, line, field, bg, music, cut, wide, clipped, raised] = inks();
    const auto solid = isMorning() ? juce::Colour (0xff1f3f4b) : juce::Colour (0xff1a2234);   // menus and tips, whatever is behind
    const auto light = ground().text;
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, cut.withAlpha (0.4f));
    setColour (juce::Label::textColourId, text);
    setColour (juce::Label::textWhenEditingColourId, text);
    setColour (juce::TextEditor::highlightColourId, cut.withAlpha (0.4f));
    setColour (juce::TextEditor::highlightedTextColourId, text);
    setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, line);
    setColour (juce::TextEditor::focusedOutlineColourId, dim);
    setColour (juce::CaretComponent::caretColourId, text);
    setColour (juce::TooltipWindow::backgroundColourId, solid);
    setColour (juce::TooltipWindow::textColourId, light);
    setColour (juce::TooltipWindow::outlineColourId, light.withAlpha (0.2f));
    setColour (juce::PopupMenu::backgroundColourId, solid);
    setColour (juce::PopupMenu::textColourId, light);
    setColour (juce::PopupMenu::headerTextColourId, light.withAlpha (0.6f));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, light.withAlpha (0.14f));
    setColour (juce::PopupMenu::highlightedTextColourId, light);
    setColour (juce::TextButton::buttonColourId, line);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);
    setColour (juce::AlertWindow::backgroundColourId, solid);
    setColour (juce::AlertWindow::textColourId, light);
    setColour (juce::AlertWindow::outlineColourId, light.withAlpha (0.2f));
    setColour (juce::ListBox::backgroundColourId, field);
    setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, line);
    setColour (juce::ProgressBar::backgroundColourId, line);
    setColour (juce::ProgressBar::foregroundColourId, cut);
    setColour (juce::ResizableWindow::backgroundColourId, ground().bg);
    juce::ignoreUnused (bg, music, wide, clipped, raised);
}

void LimiterLook::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const auto& ink = inks();
    const bool big = Fader::figureOf (s) > 0.0f;
    const float alpha = s.isEnabled() ? 1.0f : 0.35f, mid = (float) y + (float) h * 0.5f, thick = big ? 4.0f : 3.0f;
    const bool hot = s.isEnabled() && (s.isMouseOverOrDragging() || s.hasKeyboardFocus (true));
    const float past = big ? 8.0f : 0.0f;      // the line begins under the name, the knob stays inside
    g.setColour (ink.line.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle ((float) x - past, mid - thick * 0.5f, (float) w + 2.0f * past, thick, thick * 0.5f);
    // filled from zero: from the left, or from the middle when the setting goes both ways
    const bool both = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float zero = both ? (float) x + (float) w * (float) s.valueToProportionOfLength (0.0) : (float) x - past;
    g.setColour ((s.getProperties()["leaf"] ? ink.raised : ink.cut).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (juce::jmin (zero, pos), mid - thick * 0.5f, std::abs (pos - zero), thick, thick * 0.5f);
    const float r = (big ? 8.0f : 5.0f) + (hot ? 1.0f : 0.0f);
    if (big && hot) { g.setColour (ink.text.withAlpha (0.16f)); g.fillEllipse (juce::Rectangle<float> (r * 3.4f, r * 3.4f).withCentre ({ pos, mid })); }
    g.setColour (s.isEnabled() ? ink.text : ink.text.withAlpha (0.4f));
    g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre ({ pos, mid }));
}

juce::Slider::SliderLayout LimiterLook::getSliderLayout (juce::Slider& s)
{
    auto b = s.getLocalBounds();
    juce::Slider::SliderLayout l;
    if (Fader::figureOf (s) > 0.0f)
    {
        l.sliderBounds = b.removeFromBottom (24).reduced (8, 0);
        l.textBoxBounds = b.withWidth (juce::jmin (b.getWidth(), juce::roundToInt (Fader::figureOf (s) * 3.4f)));
        return l;
    }
    l.textBoxBounds = b.removeFromRight (s.getTextBoxWidth());
    l.sliderBounds = b.reduced (7, 0);
    return l;
}

juce::Label* LimiterLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    const float figure = Fader::figureOf (s);
    l->setFont (figure > 0.0f ? font (figure, 300) : font (13.0f, 500));
    l->setJustificationType (juce::Justification::centredLeft);
    l->setBorderSize ({ 0, 0, 0, 0 });
    l->setMinimumHorizontalScale (1.0f);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

void LimiterLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    const auto& ink = inks();
    auto r = b.getLocalBounds().toFloat();
    auto pill = r.removeFromRight (34.0f).withSizeKeepingCentre (32.0f, 18.0f);
    const bool on = b.getToggleState();
    const float alpha = b.isEnabled() ? 1.0f : 0.4f;
    g.setColour ((on ? (b.getProperties()["leaf"] ? ink.raised : ink.cut) : over ? ink.line.withMultipliedAlpha (1.5f) : ink.line).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour ((on ? (onSky && isMorning() ? juce::Colours::white : ground().bg) : ink.dim).withMultipliedAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ on ? pill.getRight() - 9.0f : pill.getX() + 9.0f, pill.getCentreY() }));
    g.setColour ((on || over ? ink.text : ink.dim).withMultipliedAlpha (alpha));
    g.setFont (font (13.5f, 500));
    g.drawText (b.getButtonText(), r.withTrimmedRight (8.0f), juce::Justification::centredRight);
}

juce::Font LimiterLook::getTextButtonFont (juce::TextButton&, int) { return font (14.0f, 600); }
juce::Font LimiterLook::getPopupMenuFont() { return font (14.0f, 500); }

void LimiterLook::drawPopupMenuBackground (juce::Graphics& g, int, int) { g.fillAll (findColour (juce::PopupMenu::backgroundColourId)); }

void LimiterLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat();
    if (b.getProperties()["quiet"])   // a word, until the mouse is on it
    {
        if (over || down) { g.setColour (inks().line.withMultipliedAlpha (down ? 1.0f : 0.6f)); g.fillRoundedRectangle (r, r.getHeight() * 0.5f); }
        return;
    }
    const bool solid = c.getAlpha() == 255;
    g.setColour ((down || over ? (solid ? c.brighter (0.12f) : c.withMultipliedAlpha (1.5f)) : c).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
}

void LimiterLook::drawTableHeaderBackground (juce::Graphics& g, juce::TableHeaderComponent& h)
{
    g.setColour (inks().field);
    g.fillAll();
    g.setColour (inks().line);
    g.fillRect (h.getLocalBounds().removeFromBottom (1));
}

void LimiterLook::drawTableHeaderColumn (juce::Graphics& g, juce::TableHeaderComponent&, const juce::String& name, int, int width, int height, bool over, bool, int flags)
{
    const bool up = (flags & juce::TableHeaderComponent::sortedForwards) != 0, down = (flags & juce::TableHeaderComponent::sortedBackwards) != 0;
    g.setColour (over || up || down ? inks().text : inks().dim);
    g.setFont (font (12.5f, up || down ? 600 : 500));
    g.drawText (name, 6, 0, width - 8, height, juce::Justification::centredLeft);
    if (up || down)
    {
        const float x = 12.0f + widthOf (font (12.5f, 600), name), y = (float) height * 0.5f;
        juce::Path p;
        p.addTriangle (x, y + (up ? 2.5f : -2.5f), x + 7.0f, y + (up ? 2.5f : -2.5f), x + 3.5f, y + (up ? -2.5f : 2.5f));
        g.fillPath (p);
    }
}

//==============================================================================
Choices::Choices (juce::StringArray names, juce::StringArray tips, bool asWords) : words (asWords)
{
    for (int i = 0; i < names.size(); ++i)
    {
        auto* b = buttons.add (new Choice (names[i], asWords));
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
    if (words) return;
    g.setColour (LimiterLook::of (*this).field);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), (float) getHeight() * 0.5f);
}

int Choices::idealWidth() const
{
    int w = 0;
    for (auto* b : buttons) w += juce::roundToInt (widthOf (font (14.5f, 600), b->getName())) + kGap + 2;
    return w;
}

void Choices::resized()
{
    auto r = getLocalBounds();
    if (words)
    {
        for (auto* b : buttons) b->setBounds (r.removeFromLeft (juce::roundToInt (widthOf (font (14.5f, 600), b->getName())) + kGap + 2));
        return;
    }
    r = r.reduced (2);
    const int w = r.getWidth() / juce::jmax (1, buttons.size());
    for (auto* b : buttons) b->setBounds (r.removeFromLeft (w));
}

void Choices::Choice::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto& ink = LimiterLook::of (*this);
    const bool on = getToggleState();
    const auto r = getLocalBounds().toFloat();
    if (word)
    {
        g.setColour (on || over ? ink.text : ink.dim);
        g.setFont (font (14.5f, on ? 600 : 500));
        g.drawText (getName(), r, juce::Justification::centred);
        if (on)
        {
            const float w = widthOf (font (14.5f, 600), getName());
            g.fillRoundedRectangle (juce::Rectangle<float> (w, 2.0f).withCentre ({ r.getCentreX(), r.getCentreY() + 13.0f }), 1.0f);
        }
        return;
    }
    if (on)
    {
        g.setColour (ink.text.withMultipliedAlpha (isEnabled() ? 0.92f : 0.35f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
    g.setColour (on ? (ink.text.getPerceivedBrightness() > 0.5f ? ground().bg : juce::Colours::white) : over ? ink.text : ink.dim);
    g.setFont (font (13.0f, on ? 600 : 500));
    g.drawText (getName(), r, juce::Justification::centred);
}

//==============================================================================
Fader::Fader (juce::String n, juce::String u, float figureHeight, Tint tint) : name (std::move (n)), unit (std::move (u)), figure (figureHeight)
{
    slider.getProperties().set ("figure", figureHeight);
    if (tint == leaf) slider.getProperties().set ("leaf", true);
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxAbove, false, 120, juce::roundToInt (figureHeight * 1.15f));
    slider.setTitle (name);
    slider.setWantsKeyboardFocus (true);
    slider.addListener (this);
    addAndMakeVisible (slider);
}

float Fader::figureOf (const juce::Slider& s) { return (float) s.getProperties().getWithDefault ("figure", 0.0f); }

void Fader::showFigure (int decimals)
{
    slider.textFromValueFunction = [decimals] (double v) { return number ((float) v, decimals); };
    slider.valueFromTextFunction = [negative = slider.getMaximum() <= 0.0] (const juce::String& t)
        {
            const double v = t.replace (utf8 ("\xe2\x88\x92"), "-").replaceCharacter (',', '.').retainCharacters ("0123456789.-").getDoubleValue();
            return negative ? -std::abs (v) : v;
        };
    slider.updateText();
}

void Fader::paint (juce::Graphics& g)
{
    const auto& ink = LimiterLook::of (*this);
    const float alpha = slider.isEnabled() && isEnabled() ? 1.0f : 0.45f;
    g.setColour (ink.dim.withMultipliedAlpha (alpha));
    g.setFont (font (14.0f, 500));
    if (head() > 0) g.drawText (name, 0, 0, getWidth(), head(), juce::Justification::centredLeft);
    const float x = widthOf (font (figure, 300), slider.getTextFromValue (slider.getValue())) + figure * 0.18f;
    const float bottom = (float) getHeight() - 24.0f, line = bottom - ((float) (getHeight() - head()) - 24.0f) * 0.5f + figure * 0.34f;
    g.setFont (font (figure * 0.37f, 400));
    g.drawText (unit, juce::Rectangle<float> (x, line - 24.0f, (float) getWidth() - x, 24.0f), juce::Justification::bottomLeft);
}

//==============================================================================
void LightButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto& ink = LimiterLook::of (*this);
    const auto c = getLocalBounds().toFloat().getCentre();
    g.setColour (over ? ink.text : ink.dim);
    if (isMorning())   // the sun
    {
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (c));
        for (int i = 0; i < 8; ++i)
        {
            const float a = juce::MathConstants<float>::twoPi * (float) i / 8.0f;
            g.drawLine ({ c.getPointOnCircumference (7.0f, a), c.getPointOnCircumference (9.5f, a) }, 1.6f);
        }
    }
    else               // the moon
    {
        juce::Path moon, bite;
        moon.addEllipse (juce::Rectangle<float> (15.0f, 15.0f).withCentre (c));
        bite.addEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (c.translated (4.5f, -3.5f)));
        g.saveState();
        juce::Path outside;
        outside.addRectangle (getLocalBounds().toFloat());
        outside.addPath (bite);
        outside.setUsingNonZeroWinding (false);
        g.reduceClipRegion (outside);
        g.fillPath (moon);
        g.restoreState();
    }
}

//==============================================================================
void ui::drawCard (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& number, const juce::String& title)
{
    const auto& ink = ground();
    g.setColour (ink.field);
    g.fillRoundedRectangle (area.toFloat(), 12.0f);
    auto head = area.reduced (kCardPad + 2, 0).removeFromTop (kCardHead + 2);
    g.setFont (font (14.0f, 600));
    g.setColour (ink.cut);
    g.drawText (number, head.removeFromLeft (17), juce::Justification::centredLeft);
    g.setColour (ink.text);
    g.drawText (title, head, juce::Justification::centredLeft);
}
