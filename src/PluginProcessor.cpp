#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
juce::String text (float v, int decimals)   // never "-0.0"
{
    return juce::String (std::abs (v) < 0.5f * std::pow (10.0f, (float) -decimals) ? 0.0f : v, decimals);
}
float parse (const juce::String& s) { return s.replaceCharacter (',', '.').retainCharacters ("0123456789.-").getFloatValue(); }

juce::AudioProcessorValueTreeState::ParameterLayout makeParameters()
{
    using Float = juce::AudioParameterFloat;
    const auto dB = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return text (v, 1) + " dB"; })
        .withValueFromStringFunction (parse);
    const auto percent = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return text (v, 0) + "%"; })
        .withValueFromStringFunction (parse);

    // Which part the bands spare in mid/side: under zero the mid, over zero the side.
    const auto spared = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int)
        {
            if (std::abs (v) < 0.5f) return juce::String ("Neutral");
            return juce::String (v > 0.0f ? "Side " : "Mid ") + text (std::abs (v), 0) + "%";
        })
        .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("mid") ? -std::abs (parse (s)) : parse (s); });

    const auto milliseconds = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return text (v, 0) + " ms"; })
        .withValueFromStringFunction (parse);
    juce::NormalisableRange<float> returning (10.0f, 1000.0f, 1.0f);
    returning.setSkewForCentre (100.0f);

    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<Float> (juce::ParameterID { "gain", 1 }, "Gain", juce::NormalisableRange<float> (0.0f, 18.0f, 0.1f), 0.0f, dB));
    layout.add (std::make_unique<Float> (juce::ParameterID { "ceiling", 1 }, "Ceiling", juce::NormalisableRange<float> (-6.0f, 0.0f, 0.1f), -1.0f, dB));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "style", 1 }, "Style", juce::StringArray { "Transparent", "Selective" }, 0));
    layout.add (std::make_unique<Float> (juce::ParameterID { "smooth", 1 }, "Smoothness", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 25.0f, percent));
    layout.add (std::make_unique<Float> (juce::ParameterID { "attack", 1 }, "Attack", juce::NormalisableRange<float> (2.0f, 20.0f, 1.0f), 12.0f, milliseconds));
    layout.add (std::make_unique<Float> (juce::ParameterID { "release", 1 }, "Release", returning, 50.0f, milliseconds));
    layout.add (std::make_unique<Float> (juce::ParameterID { "selectivity", 1 }, "Selectivity", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 60.0f, percent));
    layout.add (std::make_unique<Float> (juce::ParameterID { "clip", 1 }, "Clip", juce::NormalisableRange<float> (0.0f, 6.0f, 0.1f), 0.0f, dB));
    layout.add (std::make_unique<Float> (juce::ParameterID { "clipsoft", 1 }, "Clip Softness", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f, percent));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "midside", 1 }, "Mid/Side", false));
    layout.add (std::make_unique<Float> (juce::ParameterID { "msbias", 1 }, "Mid/Side Protect", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f, spared));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "return", 1 }, "Selective Release",
                                                              juce::StringArray { "Steady", "Short", "Fitted" }, 1));
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "phase", 1 }, "Phase", juce::StringArray { "Off", "Gentle", "Full" }, 0, juce::AudioParameterChoiceAttributes().withAutomatable (false)));
    const auto over = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return juce::String (v > 0.05f ? "+" : "") + text (v, 1) + " dB"; })
        .withValueFromStringFunction (parse);
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "grain", 1 }, "Grain", juce::StringArray { "Off", "Vintage", "Modern" }, 0, juce::AudioParameterChoiceAttributes().withAutomatable (false)));
    layout.add (std::make_unique<Float> (juce::ParameterID { "grainlevel", 1 }, "Tape Level", juce::NormalisableRange<float> (0.0f, 30.0f, 0.5f), 12.0f, over));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "flutter", 1 }, "Flutter", false));
    const auto lufs = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return text (v, 0) + " LUFS"; })
        .withValueFromStringFunction (parse);
    const auto seconds = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float v, int) { return text (v, 1) + " s"; })
        .withValueFromStringFunction (parse);
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "lift", 1 }, "Raise Quiet", false, juce::AudioParameterBoolAttributes().withAutomatable (false)));
    layout.add (std::make_unique<Float> (juce::ParameterID { "liftmax", 1 }, "Raise Up To", juce::NormalisableRange<float> (0.0f, 12.0f, 0.5f), 6.0f, dB));
    layout.add (std::make_unique<Float> (juce::ParameterID { "liftbelow", 1 }, "Raise Under", juce::NormalisableRange<float> (-50.0f, -10.0f, 1.0f), -28.0f, lufs));
    layout.add (std::make_unique<Float> (juce::ParameterID { "liftstrength", 1 }, "Raise Strength", juce::NormalisableRange<float> (0.0f, 100.0f, 5.0f), 50.0f, percent));
    layout.add (std::make_unique<Float> (juce::ParameterID { "liftfloor", 1 }, "Room Level", juce::NormalisableRange<float> (-80.0f, -30.0f, 1.0f), -55.0f, lufs));
    layout.add (std::make_unique<Float> (juce::ParameterID { "liftahead", 1 }, "Look-ahead", juce::NormalisableRange<float> (1.0f, 5.0f, 0.5f), 3.0f, seconds.withAutomatable (false)));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "bypass", 1 }, "Bypass", false));
    return layout;
}
}

LimiterProcessor::LimiterProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo())
                                       .withOutput ("Output", juce::AudioChannelSet::stereo())),
      state (*this, nullptr, "OreadesLimiter", makeParameters()),
      gain (state.getRawParameterValue ("gain")), ceiling (state.getRawParameterValue ("ceiling")),
      style (state.getRawParameterValue ("style")), smoothness (state.getRawParameterValue ("smooth")), attack (state.getRawParameterValue ("attack")), release (state.getRawParameterValue ("release")), selectivity (state.getRawParameterValue ("selectivity")), clip (state.getRawParameterValue ("clip")),
      clipSoftness (state.getRawParameterValue ("clipsoft")), midSide (state.getRawParameterValue ("midside")),
      midSideBias (state.getRawParameterValue ("msbias")), returnStyle (state.getRawParameterValue ("return")), phaseStrength (state.getRawParameterValue ("phase")),
      grain (state.getRawParameterValue ("grain")), grainLevel (state.getRawParameterValue ("grainlevel")), flutter (state.getRawParameterValue ("flutter")),
      liftOn (state.getRawParameterValue ("lift")), liftMost (state.getRawParameterValue ("liftmax")), liftBelow (state.getRawParameterValue ("liftbelow")),
      liftStrength (state.getRawParameterValue ("liftstrength")), liftFloor (state.getRawParameterValue ("liftfloor")), liftAhead (state.getRawParameterValue ("liftahead")),
      bypass (state.getRawParameterValue ("bypass"))
{
    for (const auto* id : { "lift", "liftahead", "phase", "grain" }) state.addParameterListener (id, this);
    learner.onFound = [this] { learned = true; triggerAsyncUpdate(); };
}

bool LimiterProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet();
    return in == l.getMainOutputChannelSet() && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void LimiterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int size = juce::jmax (64, samplesPerBlock);
    engine.setGain (juce::Decibels::decibelsToGain (gain->load()));
    engine.setClip (juce::Decibels::decibelsToGain (-clip->load()));
    engine.prepare (sampleRate, size);
    loudness.prepare (sampleRate);
    match.prepare (sampleRate);
    masterTrim = originalTrim = 1.0f;
    meter.prepare (sampleRate);
    for (auto& t : meterTail) t.assign ((size_t) (size + limiter::TruePeak::kTaps), 0.0f);
    lastMeterBlock = 0;
    heights.assign ((size_t) size, 0.0f);
    trace.prepare (sampleRate);
    work.setSize (2, size);
    raw.setSize (2, size);
    tape.prepare (sampleRate);
    tapeOn = false;
    phase.prepare (sampleRate);
    phaseOn = false;
    learner.prepare (sampleRate);
    for (auto& r : rawDelay) r.prepare (engine.latency() + tape.latency() + phase.latency() + 8);
    rawPos = 0;
    riderAhead = 0.0f;      // the rate may have changed: ready it again
    applyAhead();
}

LimiterProcessor::~LimiterProcessor()
{
    learner.cancel();
    cancelPendingUpdate();
    for (const auto* id : { "lift", "liftahead", "phase", "grain" }) state.removeParameterListener (id, this);
}

void LimiterProcessor::setTape() noexcept
{
    tape.set ((limiter::Tape::Machine) juce::roundToInt (grain->load()), juce::Decibels::decibelsToGain (grainLevel->load()), flutter->load() > 0.5f);
}

void LimiterProcessor::applyAhead()
{
    if (getSampleRate() <= 0.0 || engine.latency() <= 0) return;   // not playing yet
    const bool on = liftOn->load() > 0.5f;
    const float ahead = liftAhead->load();
    const bool taped = grain->load() > 0.5f, startTape = taped && ! tapeOn;
    const int strength = juce::roundToInt (phaseStrength->load());
    const auto shape = strength > 0 ? phaseFound (strength).shape : limiter::PhaseShape();
    const bool filtered = strength > 0, start = filtered && ! phaseOn, change = start || (filtered && ! (shape == phaseShape));
    limiter::PhaseFilter::Response response;
    if (change) response = limiter::PhaseFilter::design (shape, getSampleRate());
    {
        const juce::ScopedLock hold (getCallbackLock());
        if ((on && (! riderOn || std::abs (ahead - riderAhead) > 0.01f)) || start || startTape)
        {
            if (on) rider.prepare (getSampleRate(), ahead);
            for (auto& r : rawDelay) r.clear();
            engine.reset();
            if (on) riderAhead = ahead;
        }
        if (startTape) { setTape(); tape.reset(); setTape(); }   // at its settings from the first sample
        tapeOn = taped;
        if (change) phase.set (response);   // faded to, if it was already at work
        if (start) phase.reset();
        phaseShape = shape;
        phaseOn = filtered;
        riderOn = on;
    }
    setLatencySamples (engine.latency() + (on ? rider.latency() : 0) + (taped ? tape.latency() : 0) + (filtered ? phase.latency() : 0));
}

void LimiterProcessor::handleAsyncUpdate()
{
    if (learned.exchange (false)) takeLearned();
    applyAhead();
}

void LimiterProcessor::takeLearned()
{
    const auto found = learner.found();
    for (size_t s = 0; s < found.size(); ++s)
    {
        juce::StringArray words { juce::String (found[s].pressing, 4) };
        for (float v : found[s].shape.values) words.add (juce::String (v, 3));
        for (auto* slotState : { &state.state, &other })   // the same piece in both
            if (slotState->isValid()) slotState->setProperty (s == 0 ? "phaseGentle" : "phaseFull", words.joinIntoString (" "), nullptr);
    }
}

bool LimiterProcessor::phaseKnown (int strength) const { return state.state.hasProperty (strength == 1 ? "phaseGentle" : "phaseFull"); }

PhaseLearner::Found LimiterProcessor::phaseFound (int strength) const
{
    PhaseLearner::Found found;
    const auto words = juce::StringArray::fromTokens (state.state.getProperty (strength == 1 ? "phaseGentle" : "phaseFull").toString(), " ", {});
    if (words.size() != 1 + limiter::PhaseShape::kValues) return found;
    found.pressing = juce::jlimit (0.0, 1.0, words[0].getDoubleValue());
    found.shape.strength = strength;
    for (int v = 0; v < limiter::PhaseShape::kValues; ++v) found.shape.values[(size_t) v] = juce::jlimit (-1.0f, 1.0f, words[1 + v].getFloatValue());
    if (found.shape.flat()) found.shape = {};
    return found;
}

void LimiterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int channels = juce::jmin (2, getTotalNumInputChannels(), buffer.getNumChannels());
    if (channels == 0) return;

    const float driven = juce::Decibels::decibelsToGain (gain->load());
    engine.setGain (driven);
    engine.setCeiling (juce::Decibels::decibelsToGain (ceiling->load()));
    engine.setStyle (juce::roundToInt (style->load()));
    engine.setSmoothness (smoothness->load() * 0.01f);
    engine.setTimes (attack->load() * 0.001f, release->load() * 0.001f);
    engine.setSelectivity (selectivity->load() * 0.01f);
    engine.setClip (juce::Decibels::decibelsToGain (-clip->load()));
    engine.setClipSoftness (clipSoftness->load() * 0.01f);
    engine.setMidSide (midSide->load() > 0.5f);
    engine.setMidSideBias (midSideBias->load() * 0.01f);
    engine.setReturn (juce::roundToInt (returnStyle->load()));

    const bool offline = isNonRealtime();
    const bool off = bypass->load() > 0.5f;
    const int mode = off ? (int) original : offline ? (int) master : listen.load();
    const bool matched = equalLevel && ! offline && ! off;

    constexpr int tail = limiter::TruePeak::kTaps - 1;
    for (int start = 0; start < buffer.getNumSamples();)   // hosts may send more than announced
    {
        const int n = juce::jmin (work.getNumSamples(), buffer.getNumSamples() - start);
        for (int c = 0; c < 2; ++c) work.copyFrom (c, 0, buffer, juce::jmin (c, channels - 1), start, n);
        const bool ridden = riderOn;
        if (ridden)
            rider.process (work.getWritePointer (0), work.getWritePointer (1), raw.getWritePointer (0), raw.getWritePointer (1), n,
                           { liftMost->load(), liftBelow->load(), liftStrength->load() * 0.01f, liftFloor->load() });
        const bool taped = tapeOn, filtered = phaseOn;
        if (! ridden && (taped || filtered)) for (int c = 0; c < 2; ++c) raw.copyFrom (c, 0, work, c, 0, n);
        if (taped) { setTape(); tape.process (work.getWritePointer (0), work.getWritePointer (1), n); }
        learner.push (work.getReadPointer (0), work.getReadPointer (1), n, juce::Decibels::decibelsToGain (ceiling->load()) / driven, offline);
        if (filtered) phase.process (work.getWritePointer (0), work.getWritePointer (1), n);
        auto result = engine.process (work.getWritePointer (0), work.getWritePointer (1), n);
        if (ridden || taped || filtered)   // the original is the input, not the input once raised, recorded or filtered
        {
            for (int i = 0; i < n; ++i)
            {
                if (++rawPos >= rawDelay[0].size) rawPos = 0;
                for (int c = 0; c < 2; ++c)
                {
                    rawDelay[c].write (rawPos, raw.getSample (c, i));
                    raw.setSample (c, i, *rawDelay[c].at (rawPos, engine.latency() + (taped ? tape.latency() : 0) + (filtered ? phase.latency() : 0)));
                }
            }
            for (int c = 0; c < 2; ++c) result.original[c] = raw.getReadPointer (c);
        }

        // Equal loudness: the gain, less what the limiter took, is how much louder
        // the master is. The louder of the two is turned down, never the other up.
        match.process (result.driven[0], result.driven[1], work.getReadPointer (0), work.getReadPointer (1), n);
        const float louder = driven * match.ratio.load();
        const float masterTo = matched && louder > 1.0f ? 1.0f / louder : 1.0f, originalTo = matched && louder < 1.0f ? louder : 1.0f;
        const float masterFrom = masterTrim, originalFrom = originalTrim;
        masterTrim = masterTo;
        originalTrim = originalTo;
        const bool masterPlain = masterFrom == 1.0f && masterTo == 1.0f, originalPlain = originalFrom == 1.0f && originalTo == 1.0f;
        const auto ramp = [n] (float from, float to, int i) { return from + (to - from) * (float) (i + 1) / (float) n; };

        // The meters always read the master, whatever is being listened to.
        loudness.process (off ? result.original[0] : work.getReadPointer (0), off ? result.original[1] : work.getReadPointer (1), n);
        for (int c = 0; c < 2; ++c)
        {
            auto* t = meterTail[c].data();
            std::copy (t + lastMeterBlock, t + lastMeterBlock + tail, t);
            const float* src = off ? result.original[c] : work.getReadPointer (c);
            std::copy (src, src + n, t + tail);
            float peak = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float height = meter.between (t + i);
                heights[(size_t) i] = c == 0 ? height : juce::jmax (heights[(size_t) i], height);
                peak = juce::jmax (peak, height);
            }
            if (peak > outputPeak[c].load()) outputPeak[c] = peak;
        }
        lastMeterBlock = n;
        {
            const float raised = ridden && ! off ? rider.gain() : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float whole = off ? 1.0f : 1.0f - result.whole[i];
                trace.add (whole, off ? 1.0f : whole * (1.0f - result.part[i]), off ? 1.0f : 1.0f - result.clipped[i], heights[(size_t) i], raised);
            }
        }

        {
            const auto w = scopeFifo.write (n);
            auto put = [&] (int at, int len, int from)
            {
                for (int i = 0; i < len; ++i)
                    scope[(size_t) (at + i)] = 0.5f * (result.driven[0][from + i] + result.driven[1][from + i]);
            };
            put (w.startIndex1, w.blockSize1, 0);
            put (w.startIndex2, w.blockSize2, w.blockSize1);
        }

        for (int c = 0; c < channels; ++c)
        {
            auto* out = buffer.getWritePointer (c, start);
            const float* done = work.getReadPointer (c);
            if (mode == original)
            {
                if (originalPlain) std::copy (result.original[c], result.original[c] + n, out);
                else for (int i = 0; i < n; ++i) out[i] = result.original[c][i] * ramp (originalFrom, originalTo, i);
            }
            else if (mode == delta)  for (int i = 0; i < n; ++i) out[i] = (result.driven[c][i] - done[i]) * ramp (masterFrom, masterTo, i);
            else if (! masterPlain)  for (int i = 0; i < n; ++i) out[i] = done[i] * ramp (masterFrom, masterTo, i);
            else                     std::copy (done, done + n, out);
        }
        start += n;
    }
}

int LimiterProcessor::readScope (float* dest, int max)
{
    const auto r = scopeFifo.read (juce::jmin (max, scopeFifo.getNumReady()));
    std::copy_n (scope.data() + r.startIndex1, r.blockSize1, dest);
    std::copy_n (scope.data() + r.startIndex2, r.blockSize2, dest + r.blockSize1);
    return r.blockSize1 + r.blockSize2;
}

juce::AudioProcessorEditor* LimiterProcessor::createEditor() { return new LimiterEditor (*this); }

void LimiterProcessor::getStateInformation (juce::MemoryBlock& block)
{
    if (auto xml = state.copyState().createXml())
    {
        xml->setAttribute ("slot", slot);
        xml->setAttribute ("advanced", advanced);
        xml->setAttribute ("seconds", seconds);
        if (! windowSize.isOrigin()) { xml->setAttribute ("width", windowSize.x); xml->setAttribute ("height", windowSize.y); }
        if (other.isValid())
            if (auto second = other.createXml())
            {
                second->setTagName ("OtherSlot");
                xml->addChildElement (second.release());
            }
        copyXmlToBinary (*xml, block);
    }
}

void LimiterProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (state.state.getType())) return;
    slot = juce::jlimit (0, 1, xml->getIntAttribute ("slot", 0));
    advanced = xml->getBoolAttribute ("advanced", false);
    seconds = juce::jlimit (1, 60, xml->getIntAttribute ("seconds", 10));
    windowSize = { xml->getIntAttribute ("width"), xml->getIntAttribute ("height") };
    other = {};
    if (auto* second = xml->getChildByName ("OtherSlot"))
    {
        second->setTagName (state.state.getType());
        other = juce::ValueTree::fromXml (*second);
        xml->removeChildElement (second, true);
    }
    state.replaceState (juce::ValueTree::fromXml (*xml));
    if (juce::MessageManager::existsAndIsCurrentThread()) applyAhead(); else triggerAsyncUpdate();   // the phase filter comes with it
}

void LimiterProcessor::switchSlot()
{
    const auto now = state.copyState();
    if (other.isValid()) state.replaceState (other.createCopy());   // the first time, B starts as A
    other = now;
    slot = 1 - slot;
    applyAhead();
}

//==============================================================================
namespace
{
const char* const kCharacter[] { "style", "smooth", "attack", "release", "clip", "clipsoft", "selectivity", "midside", "msbias", "return", "lift", "liftmax", "liftstrength", "liftahead", "grain", "grainlevel", "flutter" };
struct Factory { const char* name; float values[17]; };
const Factory kFactory[] {
    //                                         style  smooth  attack  release  clip  soft   sel  m/s  bias  return  lift  up to  strength  ahead  grain  level  flutter
    { "Default",                                { 0, 25.0f, 12.0f,  50.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    1, 0, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
    { "Held sounds: organ, strings, choir",     { 0, 25.0f, 20.0f, 300.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    0, 0, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
    { "Lone peaks: piano, percussion",          { 0, 25.0f,  8.0f,  30.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    2, 0, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
    { "Raise quiet passages",                   { 0, 25.0f, 12.0f,  50.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    1, 1, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
    { "Voice in the centre kept",               { 1, 25.0f, 12.0f,  50.0f, 0.0f,  0.0f, 60.0f, 1, -60.0f,  1, 0, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
    { "Grain of a vintage tape",                { 0, 25.0f, 12.0f,  50.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    1, 0, 6.0f, 50.0f, 3.0f, 1, 12.0f, 0 } },
    { "Grain of a modern tape",                 { 0, 25.0f, 12.0f,  50.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    1, 0, 6.0f, 50.0f, 3.0f, 2, 21.0f, 0 } },
    { "Dense and loud",                         { 0,  0.0f,  8.0f,  30.0f, 0.0f,  0.0f, 60.0f, 0, 0.0f,    1, 0, 6.0f, 50.0f, 3.0f, 0, 12.0f, 0 } },
};
}

const juce::StringArray& LimiterProcessor::presetNames()
{
    static const juce::StringArray names = [] { juce::StringArray n; for (const auto& f : kFactory) n.add (f.name); return n; }();
    return names;
}

void LimiterProcessor::setParameter (const juce::String& id, float value)
{
    if (auto* p = state.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

void LimiterProcessor::loadPreset (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) std::size (kFactory))) return;
    for (size_t i = 0; i < std::size (kCharacter); ++i) setParameter (kCharacter[i], kFactory[index].values[i]);
}

juce::File LimiterProcessor::presetFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Oreades").getChildFile ("Limiter presets");
}

bool LimiterProcessor::savePreset (const juce::File& f) const
{
    juce::XmlElement xml ("OreadesLimiterPreset");
    for (const auto* id : kCharacter) xml.setAttribute (id, (double) state.getRawParameterValue (id)->load());
    f.getParentDirectory().createDirectory();
    return xml.writeTo (f);
}

void LimiterProcessor::loadPreset (const juce::File& f)
{
    const auto xml = juce::parseXML (f);
    if (xml == nullptr || ! xml->hasTagName ("OreadesLimiterPreset")) return;
    for (const auto* id : kCharacter)   // what a preset from before does not know of goes back to its default: no tape
    {
        const auto* x = state.getParameter (id);
        setParameter (id, (float) xml->getDoubleAttribute (id, x->convertFrom0to1 (x->getDefaultValue())));
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LimiterProcessor(); }
