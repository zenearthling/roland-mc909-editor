#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace mc909;

//==============================================================================
namespace
{
    /** Host parameter whose displayed name follows what the knob is currently assigned to. */
    class MacroParam : public juce::AudioParameterFloat
    {
    public:
        explicit MacroParam (int n)
            : juce::AudioParameterFloat (juce::ParameterID { "macro." + juce::String (n), 1 },
                                         "Knob " + juce::String (n),
                                         juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f),
              number (n)
        {}

        void setLabel (const juce::String& l)
        {
            const juce::ScopedLock sl (lock);
            label = l;
        }

        juce::String getName (int maxLen) const override
        {
            const juce::ScopedLock sl (lock);
            const auto name = label.isEmpty() ? "Knob " + juce::String (number)
                                              : "Knob " + juce::String (number) + " " + label;
            return name.substring (0, maxLen);
        }

    private:
        int number;
        juce::CriticalSection lock;
        juce::String label;
    };
}

juce::AudioProcessorValueTreeState::ParameterLayout MC909EditorProcessor::makeLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Only the Quick SysEx set is exposed for host automation. Exposing all
    // ~900 addressable parameters would swamp the host's automation list and
    // saturate the MIDI link; these twelve are the ones worth a fader.
    for (const auto& ap : quick::automatable())
        layout.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { ap.id, 1 }, ap.name, 0, 127, 64));

    for (int n = 1; n <= numMacros; ++n)
        layout.add (std::make_unique<MacroParam> (n));

    return layout;
}

MC909EditorProcessor::MC909EditorProcessor()
    : AudioProcessor (BusesProperties()
#ifndef MC909_INSTRUMENT
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
#else
                        // The unit's return, taken from another track (Live: "Audio From" in the device
                        // header). Only read for the Master and Comp/EQ meters; never heard.
                        .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
#endif
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      valueTree (*this, nullptr, "MC909", makeLayout())
{
    hub.addListener (this);
    hub.setSendInterval (5);
    hub.onNoteMessage = [this] (const juce::MidiMessage& m)
    {
        noteSeen (m.getChannel() - 1, m.getNoteNumber(), m.isNoteOn());
    };

    hub.onControlMessage = [this] (const juce::MidiMessage& m) { controlFromUnit (m); };
    learn.log = [this] (const juce::String& s) { hub.logLine (s); };

    for (const auto& ap : quick::automatable())
        valueTree.addParameterListener (ap.id, this);

    for (int n = 0; n < numMacros; ++n)
    {
        valueTree.addParameterListener ("macro." + juce::String (n + 1), this);
        macroLastRaw[n] = -1;
    }
    macroQuietUntil = juce::Time::getMillisecondCounter() + 2000;
    startTimer (10);

    // Allocate the local mirror so the UI has something coherent before the
    // first dump arrives.
    const Block all[] { Block::patchCommon, Block::patchTMT, Block::patchTone,
                        Block::partInfoPart, Block::compEQ,
                        Block::systemCommon, Block::mastering,
                        Block::setup, Block::mfx1, Block::mfx2, Block::reverb };
    for (auto b : all)
        blockData (b).assign (mc909::blockByteCount (b), 0);

   #ifdef MC909_UI_DEMO
    // Local test aid, never compiled into release builds: replay the RX lines of a saved
    // MIDI log through the normal receive path, so decoding can be checked without hardware.
    if (const auto path = juce::SystemStats::getEnvironmentVariable ("MC909_REPLAY_LOG", {}); path.isNotEmpty())
    {
        selectedPart = (int) juce::SystemStats::getEnvironmentVariable ("MC909_REPLAY_PART", "9").getIntValue();

        for (const auto& line : juce::StringArray::fromLines (juce::File (path).loadFileAsString()))
        {
            const auto tokens = juce::StringArray::fromTokens (line, " ", "");
            const int rx = tokens.indexOf ("RX");
            if (rx < 0) continue;

            std::vector<uint8_t> bytes;
            for (int i = rx + 1; i < tokens.size(); ++i)
            {
                const auto& t = tokens[i];
                if (t.length() != 2 || ! t.containsOnly ("0123456789abcdef")) break;
                bytes.push_back ((uint8_t) t.getHexValue32());
            }

            if (bytes.size() > 2 && bytes.front() == 0xF0 && bytes.back() == 0xF7)
                sysExReceived (juce::MidiMessage::createSysExMessage (bytes.data() + 1, (int) bytes.size() - 2));
        }
    }

    // Local test aid: hold these notes down on the selected part, to check the lit keys and pads.
    for (const auto& n : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("MC909_DEMO_NOTES", {}), ",", ""))
        noteSeen (selectedPart, n.getIntValue(), true);
   #endif
}

MC909EditorProcessor::~MC909EditorProcessor()
{
    stopTimer();

    for (const auto& ap : quick::automatable())
        valueTree.removeParameterListener (ap.id, this);

    for (int n = 0; n < numMacros; ++n)
        valueTree.removeParameterListener ("macro." + juce::String (n + 1), this);

    hub.onNoteMessage = nullptr;
    hub.removeListener (this);
}

//==============================================================================
void MC909EditorProcessor::noteSeen (int channel0, int note, bool on)
{
    if (! juce::isPositiveAndBelow (channel0, 16) || ! juce::isPositiveAndBelow (note, 128))
        return;

    // bit 0 = held; bits 1-3 = struck, cleared by each display once it has drawn them.
    const uint8_t strikes = (uint8_t) (strikeKeyboard | strikePads | strikeKit);
    noteStates[channel0][note] = on ? (uint8_t) (1 | strikes)
                                    : (uint8_t) (noteStates[channel0][note].load() & strikes);
}

uint8_t MC909EditorProcessor::takeNoteState (int channel0, int note, uint8_t strikeBit)
{
    auto& s = noteStates[juce::jlimit (0, 15, channel0)][juce::jlimit (0, 127, note)];
    const uint8_t v = s.load();
    if (v & strikeBit)
        s.fetch_and ((uint8_t) ~strikeBit);
    return v;
}

void MC909EditorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    // Effect build: audio passes through untouched and is only looked at, for the meters and
    // spectrum on the Master tab. Instrument build: there is no audio input, so the output is
    // silence.
    if (isInstrumentBuild)
    {
        // The sidechain shares channels with the output, so look at it BEFORE clearing. Some hosts
        // hand an unrouted sidechain the plugin's own last output; as that is silence, it reads as
        // "no audio" either way. If the bus is off, feed silence so "no audio" shows after a couple
        // of seconds instead of the last level freezing.
        const int n = buffer.getNumSamples();
        auto* sc = getBus (true, 0);
        sidechainChannels = (sc != nullptr && sc->isEnabled()) ? sc->getNumberOfChannels() : 0;
        if (sc != nullptr && sc->isEnabled() && sc->getNumberOfChannels() > 0)
        {
            analyser.process (getBusBuffer (buffer, true, 0));
        }
        else
        {
            for (int pos = 0; pos < n; pos += silence.getNumSamples())
            {
                auto* ch = silence.getArrayOfWritePointers();
                juce::AudioBuffer<float> view (ch, 2, juce::jmin (silence.getNumSamples(), n - pos));
                analyser.process (view);
            }
        }
        buffer.clear();
    }
    else
        analyser.process (buffer);

    // MIDI the host routes here (a MIDI track, or the MPK) lights the on-screen keyboard
    // and, if Thru is on, is passed on to the MC-909 over the plugin's own MIDI Out.
    const bool thru = midiThru.load();

    const bool toPart = thruToPart.load();
    const int partChannel = juce::jlimit (0, 15, selectedPart) + 1;

    for (const auto metadata : midiMessages)
    {
        auto m = metadata.getMessage();

        if (toPart && m.getChannel() > 0 && ! m.isSysEx())
            m.setChannel (partChannel);

        // Launch Control XL 3 knobs (CC13-36) and faders (CC5-12): the editor takes them, they are not passed on.
        if (m.isController())
        {
            const int cc = m.getControllerNumber();
            int slot = -1;
            if (cc >= xl3::knobCC0 && cc < xl3::knobCC0 + xl3::numKnobs)        slot = cc - xl3::knobCC0;
            else if (cc >= xl3::faderCC0 && cc < xl3::faderCC0 + xl3::numFaders) slot = xl3::numKnobs + (cc - xl3::faderCC0);

            if (slot >= 0)
            {
                xl3Value[slot] = m.getControllerValue();
                xl3Dirty.fetch_or (1u << slot);
                continue;
            }
        }

        if (m.isNoteOnOrOff())
            noteSeen (m.getChannel() - 1, m.getNoteNumber(), m.isNoteOn());

        if (thru && m.getChannel() > 0 && ! m.isSysEx())
            hub.sendNow (m);
    }

    if (isInstrumentBuild)
        midiMessages.clear();
}

juce::AudioProcessorEditor* MC909EditorProcessor::createEditor()
{
    return new MC909EditorComponent (*this);
}

//==============================================================================
juce::String MC909EditorProcessor::blockKey (Block b) const
{
    switch (b)
    {
        case Block::patchCommon:  return "patchCommon:" + juce::String (selectedPart);
        case Block::patchTMT:     return "patchTMT:"    + juce::String (selectedPart);
        case Block::patchTone:    return "patchTone:"   + juce::String (selectedPart)
                                                        + ":" + juce::String (selectedTone);
        case Block::partInfoPart: return "partInfo:"    + juce::String (selectedPart);
        case Block::compEQ:       return "compEQ";
        case Block::systemCommon: return "systemCommon";
        case Block::mastering:    return "mastering";
        case Block::setup:        return "setup";
        case Block::mfx1:         return "mfx1";
        case Block::mfx2:         return "mfx2";
        case Block::reverb:       return "reverb";
        case Block::rhythmCommon: return "rhythmCommon:" + juce::String (selectedPart);
        case Block::rhythmNote:   return blockKeyFor (b, selectedPad);
    }
    return "unknown";
}

juce::String MC909EditorProcessor::blockKeyFor (Block b, int pad) const
{
    jassert (b == Block::rhythmNote);
    juce::ignoreUnused (b);
    return "rhythmNote:" + juce::String (selectedPart) + ":" + juce::String (pad);
}

uint32_t MC909EditorProcessor::effectiveOffset (const ParamDef& p) const
{
    return p.offset + (p.toneStride != 0 ? (uint32_t) selectedTone * p.toneStride : 0u);
}

std::vector<uint8_t>& MC909EditorProcessor::blockData (Block b)
{
    auto& v = blocks[blockKey (b)];
    if (v.size() < mc909::blockByteCount (b))
        v.resize (mc909::blockByteCount (b), 0);
    return v;
}

const std::vector<uint8_t>* MC909EditorProcessor::findBlock (Block b) const
{
    const auto it = blocks.find (blockKey (b));
    return it == blocks.end() ? nullptr : &it->second;
}

int MC909EditorProcessor::readValue (const std::vector<uint8_t>& data, uint32_t offset, int numBytes)
{
    if (offset + (uint32_t) numBytes > data.size())
        return 0;

    return roland::fromNibbles (data.data() + offset, numBytes);
}

int MC909EditorProcessor::getParameterValue (const ParamDef& p) const
{
    if (const auto* data = findBlock (p.block))
        return readValue (*data, effectiveOffset (p), p.numBytes);

    return p.rawMin;
}

void MC909EditorProcessor::setParameterValue (const ParamDef& p, int rawValue, bool sendToDevice)
{
    rawValue = juce::jlimit (p.rawMin, p.rawMax, rawValue);

    std::vector<uint8_t> bytes;
    roland::toNibbles (rawValue, p.numBytes, bytes);

    const uint32_t offset = effectiveOffset (p);

    auto& data = blockData (p.block);
    for (size_t i = 0; i < bytes.size() && offset + i < data.size(); ++i)
        data[offset + i] = bytes[i];

    if (sendToDevice)
    {
        lastLocalEditMs = juce::Time::getMillisecondCounter();
        const auto addr = blockAddress (p.block, selectedPart, selectedTone, selectedPad) + offset;
        hub.send (roland::makeDT1 (deviceId, addr, bytes.data(), bytes.size()));
    }

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

//==============================================================================
int MC909EditorProcessor::getPartValue (int part, const ParamDef& p) const
{
    jassert (p.block == Block::partInfoPart);
    const auto it = blocks.find ("partInfo:" + juce::String (juce::jlimit (0, 15, part)));
    return it == blocks.end() ? p.rawMin : readValue (it->second, p.offset, p.numBytes);
}

void MC909EditorProcessor::setPartValue (int part, const ParamDef& p, int rawValue, bool sendToDevice)
{
    jassert (p.block == Block::partInfoPart);
    part = juce::jlimit (0, 15, part);
    rawValue = juce::jlimit (p.rawMin, p.rawMax, rawValue);

    std::vector<uint8_t> bytes;
    roland::toNibbles (rawValue, p.numBytes, bytes);

    auto& data = blocks["partInfo:" + juce::String (part)];
    if (data.size() < mc909::blockByteCount (Block::partInfoPart))
        data.resize (mc909::blockByteCount (Block::partInfoPart), 0);

    for (size_t i = 0; i < bytes.size() && p.offset + i < data.size(); ++i)
        data[p.offset + i] = bytes[i];

    if (sendToDevice)
        hub.send (roland::makeDT1 (deviceId, blockAddress (Block::partInfoPart, part, 0, 0) + p.offset,
                                   bytes.data(), bytes.size()));

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

bool MC909EditorProcessor::haveAllPartInfo() const
{
    for (bool seen : partInfoSeen)
        if (! seen)
            return false;
    return true;
}

void MC909EditorProcessor::requestPartInfo (int gapMs)
{
    for (int part = 0; part < 16; ++part)
        hub.send (roland::makeRQ1 (deviceId, blockAddress (Block::partInfoPart, part, 0, 0),
                                   mc909::blockByteCount (Block::partInfoPart)), gapMs);
}

//==============================================================================
juce::String MC909EditorProcessor::getPatchName() const
{
    const auto* data = findBlock (Block::patchCommon);
    if (data == nullptr || data->size() < 12)
        return {};

    juce::String s;
    for (int i = 0; i < 12; ++i)
    {
        const auto c = (*data)[(size_t) i];
        s += juce::juce_wchar (c >= 32 && c <= 127 ? c : ' ');
    }
    return s.trimEnd();
}

void MC909EditorProcessor::setPatchName (const juce::String& newName)
{
    auto padded = newName.substring (0, 12);
    while (padded.length() < 12)
        padded += " ";

    uint8_t bytes[12];
    for (int i = 0; i < 12; ++i)
    {
        const auto c = (int) padded[i];
        bytes[i] = (uint8_t) juce::jlimit (32, 127, c);
    }

    auto& data = blockData (Block::patchCommon);
    for (int i = 0; i < 12; ++i)
        data[(size_t) i] = bytes[i];

    const auto addr = blockAddress (Block::patchCommon, selectedPart, selectedTone);
    hub.send (roland::makeDT1 (deviceId, addr, bytes, 12));

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

//==============================================================================
void MC909EditorProcessor::requestBlock (Block b, int gapMs)
{
    const auto addr = blockAddress (b, selectedPart, selectedTone, selectedPad);
    hub.send (roland::makeRQ1 (deviceId, addr, mc909::blockByteCount (b)), gapMs);
}

void MC909EditorProcessor::requestAll()
{
    const Block order[] { Block::systemCommon, Block::mastering, Block::compEQ,
                          Block::partInfoPart, Block::patchCommon, Block::patchTMT };

    // Give the unit time to answer each request before the next one arrives.
    constexpr int requestGapMs = 150;

    dt1Stored = dt1Unplaced = sysexUnreadable = 0;
    hub.logLine ("--- Get from MC-909: part " + juce::String (selectedPart + 1) + " ---");

    for (auto b : order)
        requestBlock (b, requestGapMs);

    // All four tones of the selected part.
    const int savedTone = selectedTone;
    for (int t = 0; t < 4; ++t)
    {
        selectedTone = t;
        requestBlock (Block::patchTone, requestGapMs);
    }
    selectedTone = savedTone;

    requestEffects (requestGapMs);

    // Rhythm kit (answered only when the part holds a rhythm set).
    requestRhythm (100);
}

void MC909EditorProcessor::requestEffects (int gapMs)
{
    for (auto b : { Block::setup, Block::mfx1, Block::mfx2, Block::reverb })
        requestBlock (b, gapMs);

    // The last parameter of each MFX straddles the 128-byte boundary; the unit omits such a
    // value from a bulk reply, so ask for it on its own (as with a rhythm tone's wave number).
    hub.send (roland::makeRQ1 (deviceId, blockAddress (Block::mfx1, 0, 0) + (mc909::kMfx1ParamBase + 4u * 31u), 4), gapMs);
    hub.send (roland::makeRQ1 (deviceId, blockAddress (Block::mfx2, 0, 0) + (mc909::kMfx2ParamBase + 4u * 31u), 4), gapMs);
}

void MC909EditorProcessor::requestRhythm (int gapMs)
{
    hub.send (roland::makeRQ1 (deviceId, blockAddress (Block::rhythmCommon, selectedPart, 0), mc909::kSizeRhythmCommon), gapMs);

    for (int pad = 0; pad < (int) mc909::kRhythmPads; ++pad)
    {
        const auto base = blockAddress (Block::rhythmNote, selectedPart, 0, pad);
        hub.send (roland::makeRQ1 (deviceId, base, mc909::kSizeRhythmNote), gapMs);

        // The unit leaves out any 4-byte value that straddles the edge of a reply, and
        // tone 4's wave number sits right on the 128-byte boundary. Ask for it alone.
        hub.send (roland::makeRQ1 (deviceId, base + (mc909::kRhythmToneBase + 3u * mc909::kRhythmToneSpan + 6u), 4), gapMs);
    }
}

void MC909EditorProcessor::probePatchSizes()
{
    // Kit dump v4: (1) pad 2 (note block at 5E 00) read in 16-byte chunks to find the
    // exact data boundaries, (2) the following 3rd-byte ranges (13 31 xx, 13 32 xx)
    // in 128-byte pages to find the remaining notes.
    const int gapMs = 100;
    hub.setFullHexLogging (true);
    hub.logLine ("--- KIT DUMP v4, part " + juce::String (selectedPart + 1) + " ---");

    const uint32_t base = (mc909::temporaryPart (selectedPart) + mc909::kTempRhythm).toLinear();

    const uint32_t pad2 = base + 0x5Eu * 128u;
    for (uint32_t i = 0; i < 16; ++i)
        hub.send (roland::makeRQ1 (deviceId, roland::Address::fromLinear (pad2 + i * 16u), 0x10), gapMs);

    for (uint32_t page = 0; page < 192; ++page)
        hub.send (roland::makeRQ1 (deviceId, roland::Address::fromLinear (base + 128u * 128u + page * 128u), 0x80), gapMs);
}

void MC909EditorProcessor::loadPatchFromSvd (const svd::PatchBlocks& pb)
{
    lastLocalEditMs = juce::Time::getMillisecondCounter();
    if (pb.common.size() != mc909::blockByteCount (Block::patchCommon)
        || pb.tmt.size() != mc909::blockByteCount (Block::patchTMT))
        return;

    std::vector<juce::MidiMessage> out;
    const int savedTone = selectedTone;

    auto push = [&] (Block b, const std::vector<uint8_t>& bytes)
    {
        blockData (b) = bytes;                                   // local mirror first
        const auto base = blockAddress (b, selectedPart, selectedTone, selectedPad);
        constexpr size_t chunk = 128;                            // as in sendAll()
        for (size_t pos = 0; pos < bytes.size();)
        {
            const size_t n = juce::jmin (chunk, bytes.size() - pos);
            out.push_back (roland::makeDT1 (deviceId, base + (uint32_t) pos, bytes.data() + pos, n));
            pos += n;
        }
    };

    push (Block::patchCommon, pb.common);
    push (Block::patchTMT, pb.tmt);
    for (int t = 0; t < 4; ++t)
    {
        selectedTone = t;
        push (Block::patchTone, pb.tone[(size_t) t]);
    }
    selectedTone = savedTone;

    hub.setSendInterval (20);
    hub.sendAll (out);

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

void MC909EditorProcessor::sendAll()
{
    lastLocalEditMs = juce::Time::getMillisecondCounter();
    std::vector<juce::MidiMessage> out;

    auto pushBlock = [&] (Block b)
    {
        // Never push a block we have not read: that would overwrite the unit with zeros.
        if (findBlock (b) == nullptr)
            return;

        const auto& data = blockData (b);
        const auto base  = blockAddress (b, selectedPart, selectedTone, selectedPad);

        // The device wants packets of 256 bytes or fewer; 128 keeps us clear of
        // the base-128 address boundary too, which makes the maths trivial.
        // A rhythm pad has a 4-byte value across the 128-byte edge, so its first packet is
        // 130 bytes and keeps that value whole.
        constexpr size_t chunk = 128;
        for (size_t pos = 0; pos < data.size();)
        {
            const size_t want = (b == Block::rhythmNote && pos == 0) ? 130 : chunk;
            const size_t n = juce::jmin (want, data.size() - pos);
            out.push_back (roland::makeDT1 (deviceId, base + (uint32_t) pos, data.data() + pos, n));
            pos += n;
        }
    };

    pushBlock (Block::partInfoPart);
    pushBlock (Block::patchCommon);
    pushBlock (Block::patchTMT);

    const int savedTone = selectedTone;
    for (int t = 0; t < 4; ++t)
    {
        selectedTone = t;
        pushBlock (Block::patchTone);
    }
    selectedTone = savedTone;

    // Rhythm pads are deliberately not part of this bulk send: every edit already goes
    // out live, and a pad block that was only partly read must never be written back.

    // Bulk transfers need breathing room, so slow the queue down for the burst.
    hub.setSendInterval (20);
    hub.sendAll (out);
}

//==============================================================================
void MC909EditorProcessor::setSelectedPart (int part)
{
    selectedPart = juce::jlimit (0, 15, part);
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

void MC909EditorProcessor::setSelectedTone (int tone)
{
    selectedTone = juce::jlimit (0, 3, tone);
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

const ParamDef* MC909EditorProcessor::getMacroDef (int slot) const
{
    return juce::isPositiveAndBelow (slot, numMacros) ? macroDef[slot] : nullptr;
}

juce::RangedAudioParameter* MC909EditorProcessor::getMacroParameter (int slot)
{
    return valueTree.getParameter ("macro." + juce::String (slot + 1));
}

void MC909EditorProcessor::assignMacro (int slot, const ParamDef* def)
{
    if (! juce::isPositiveAndBelow (slot, numMacros))
        return;

    macroDef[slot] = def;
    macroLastRaw[slot] = -1;

    if (auto* mp = dynamic_cast<juce::AudioParameterFloat*> (getMacroParameter (slot)))
    {
        // Put the knob where the parameter currently is, without sending anything.
        if (def != nullptr && def->rawMax > def->rawMin)
        {
            const float v = (float) (getParameterValue (*def) - def->rawMin) / (float) (def->rawMax - def->rawMin);
            macroSuppress = true;
            mp->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, v));
            macroSuppress = false;
        }

        // Rename it in the host (see MacroParam::getName).
        if (auto* m = dynamic_cast<MacroParam*> (mp))
            m->setLabel (def != nullptr ? def->name : juce::String());
    }

    updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

void MC909EditorProcessor::controlFromUnit (const juce::MidiMessage& m)
{
    // Learn panel is listening: tally it and leave Follow alone, so nothing is read back mid-capture.
    if (learn.isActive())
    {
        learn.feedControl (m);
        return;
    }

    if (! followUnit.load())
    {
        if (m.isProgramChange())
            hub.logLine ("unit Program Change ignored: Follow unit is off");
        return;
    }

    const auto now = juce::Time::getMillisecondCounter();

    // Our own edits can come back as control changes; ignore those for a moment.
    if (now - lastLocalEditMs.load() < 900)
    {
        if (m.isProgramChange())
            hub.logLine ("unit Program Change ignored: within 900 ms of our own send");
        return;
    }

    const int ch0 = m.getChannel() - 1;
    if (ch0 < 0 || ch0 > 15)
        return;

    if (m.isProgramChange() || (m.isController() && (m.getControllerNumber() == 0 || m.getControllerNumber() == 32)))
        hub.logLine ("unit sent " + juce::String (m.isProgramChange() ? "Program Change " + juce::String (m.getProgramChangeNumber())
                                                                     : "Bank Select CC" + juce::String (m.getControllerNumber()) + "=" + juce::String (m.getControllerValue()))
                     + " on ch " + juce::String (m.getChannel()) + " (editor is on part " + juce::String (selectedPart + 1) + ")");

    if (m.isProgramChange())
    {
        // A patch or rhythm set was chosen on the unit: wait for the Bank Select / Program Change
        // pair to finish, then read that part.
        followPart = ch0;
        followDueAt = now + 350;
        return;
    }

    if (m.isController())
    {
        const int cc = m.getControllerNumber();

        if (cc == 0 || cc == 32)                       // bank select: part of a patch change
        {
            followPart = ch0;
            followDueAt = now + 350;
            return;
        }

        // Panel knobs and sliders on the selected part (Roland's table: pitch, filter, amp, envelopes, LFO,
        // portamento, unison). Read back once they stop moving.
        static const int panelCCs[] { 5, 9, 15, 16, 18, 19, 21, 25, 26, 27, 28, 29, 31, 34, 35, 36, 37, 39, 40,
                                      71, 72, 73, 74, 75, 77, 80, 81, 82, 83, 89, 90, 126, 127 };
        for (int c : panelCCs)
            if (c == cc)
            {
                if (followDueAt.load() == 0 || followPart.load() == ch0 || followPart.load() < 0)
                {
                    followPart = ch0;
                    followDueAt = now + 450;
                }
                return;
            }
    }
}

void MC909EditorProcessor::requestPatchOnly (int gapMs)
{
    for (auto b : { Block::partInfoPart, Block::patchCommon, Block::patchTMT })
        requestBlock (b, gapMs);

    const int savedTone = selectedTone;
    for (int t = 0; t < 4; ++t)
    {
        selectedTone = t;
        requestBlock (Block::patchTone, gapMs);
    }
    selectedTone = savedTone;
}

void MC909EditorProcessor::timerCallback()
{
    // Learn panel is running: read nothing back, so the capture only ever hears the unit's own messages.
    if (learn.isActive())
        followDueAt = 0;

    // Follow the unit: a patch change or a panel knob move was reported a moment ago.
    if (const auto due = followDueAt.load(); due != 0 && (juce::int32) (juce::Time::getMillisecondCounter() - due) >= 0)
    {
        followDueAt = 0;
        const int part = followPart.exchange (-1);

        if (followUnit.load())
        {
            // A knob moved on a different part from the one shown: switch the editor to it (the unit's selected part).
            if (part >= 0 && part != selectedPart && followSwitch.exchange (false))
                setSelectedPart (part);
            followSwitch = false;

            if (part < 0 || part == selectedPart)
            {
                hub.logLine ("--- following the unit: reading part " + juce::String (selectedPart + 1) + " ---");
                requestPatchOnly();
                if (rhythmTabOpen.load())
                    requestRhythm (100);        // a rhythm set change shows in the pad labels
            }
            else
                requestPartInfo();                      // another part changed: refresh the mixer's names and levels
        }
    }

    if (const uint32_t xm = xl3Dirty.exchange (0); xm != 0)
        applyXl3 (xm);

    const uint32_t mask = macroDirty.exchange (0);
    if (mask == 0)
        return;

    for (int n = 0; n < numMacros; ++n)
    {
        if ((mask & (1u << n)) == 0 || macroDef[n] == nullptr)
            continue;

        const auto& d = *macroDef[n];
        const int raw = juce::jlimit (d.rawMin, d.rawMax,
                                      d.rawMin + juce::roundToInt (macroValue[n].load() * (float) (d.rawMax - d.rawMin)));

        if (raw != macroLastRaw[n])
        {
            macroLastRaw[n] = raw;
            setParameterValue (d, raw, true);
        }
    }
}

// Preset / user / card rhythm sets are Bank Select MSB 82, SRX rhythm sets 92. With no Part Info read yet, part 10 is the rhythm part.
bool MC909EditorProcessor::partIsRhythm (int part) const
{
    const auto it = blocks.find ("partInfo:" + juce::String (juce::jlimit (0, 15, part)));
    if (it == blocks.end() || it->second.size() < 2)
        return part == 9;

    const int msb = it->second[1];
    return msb == 82 || msb == 92;
}

const mc909::ParamDef* MC909EditorProcessor::xl3Param (int knob, bool rhythm) const
{
    static const mc909::ParamDef* patchCache[xl3::numKnobs] {};
    static const mc909::ParamDef* rhythmCache[xl3::numKnobs] {};
    static bool built = false;

    if (! built)
    {
        for (int i = 0; i < xl3::numKnobs; ++i)
            for (const auto& p : mc909::allParams())
            {
                if (xl3::knobs()[i].patchId  != nullptr && p.id == xl3::knobs()[i].patchId)  patchCache[i]  = &p;
                if (xl3::knobs()[i].rhythmId != nullptr && p.id == xl3::knobs()[i].rhythmId) rhythmCache[i] = &p;
            }
        built = true;
    }

    return juce::isPositiveAndBelow (knob, xl3::numKnobs) ? (rhythm ? rhythmCache[knob] : patchCache[knob]) : nullptr;
}

void MC909EditorProcessor::applyXl3 (uint32_t mask)
{
    const bool rhythm = partIsRhythm (selectedPart);

    for (int n = 0; n < xl3::numKnobs + xl3::numFaders; ++n)
    {
        if ((mask & (1u << n)) == 0)
            continue;

        const int v = juce::jlimit (0, 127, xl3Value[n].load());

        if (n >= xl3::numKnobs)                         // fader: that part's level
        {
            static const mc909::ParamDef* level = [] { for (const auto& p : mc909::allParams()) if (p.id == "part.level") return &p; return (const mc909::ParamDef*) nullptr; }();
            if (level != nullptr)
                setPartValue (n - xl3::numKnobs, *level, v, true);
            continue;
        }

        if (const auto* d = xl3Param (n, rhythm))
            setParameterValue (*d, d->rawMin + juce::roundToInt ((float) v / 127.0f * (float) (d->rawMax - d->rawMin)), true);
    }
}

void MC909EditorProcessor::setSelectedPad (int pad)
{
    selectedPad = juce::jlimit (0, (int) mc909::kRhythmPads - 1, pad);
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

static juce::String asciiName (const std::vector<uint8_t>* data)
{
    if (data == nullptr || data->size() < 12)
        return {};

    juce::String s;
    for (int i = 0; i < 12; ++i)
    {
        const auto c = (*data)[(size_t) i];
        s += juce::juce_wchar (c >= 32 && c <= 126 ? c : ' ');
    }
    return s.trimEnd();
}

void MC909EditorProcessor::markSeen (const juce::String& key, size_t offset, size_t count)
{
    const auto it = blocks.find (key);
    if (it == blocks.end()) return;
    auto& s = seen[key];
    if (s.size() < it->second.size()) s.resize (it->second.size(), 0);
    for (size_t i = 0; i < count && offset + i < s.size(); ++i)
        s[offset + i] = 1;
}

int MC909EditorProcessor::getPadValue (int pad, const ParamDef& p, int tone) const
{
    jassert (p.block == Block::rhythmNote);
    const auto it = blocks.find (blockKeyFor (Block::rhythmNote, juce::jlimit (0, 15, pad)));
    if (it == blocks.end())
        return p.rawMin;
    return readValue (it->second, p.offset + (p.toneStride != 0 ? (uint32_t) juce::jlimit (0, 3, tone) * p.toneStride : 0u), p.numBytes);
}

void MC909EditorProcessor::setPadValue (int pad, const ParamDef& p, int rawValue, int tone, bool sendToDevice)
{
    jassert (p.block == Block::rhythmNote);
    pad  = juce::jlimit (0, 15, pad);
    tone = juce::jlimit (0, 3, tone);
    rawValue = juce::jlimit (p.rawMin, p.rawMax, rawValue);

    std::vector<uint8_t> bytes;
    roland::toNibbles (rawValue, p.numBytes, bytes);

    const uint32_t offset = p.offset + (p.toneStride != 0 ? (uint32_t) tone * p.toneStride : 0u);
    const auto key = blockKeyFor (Block::rhythmNote, pad);

    auto& data = blocks[key];
    if (data.size() < mc909::blockByteCount (Block::rhythmNote))
        data.resize (mc909::blockByteCount (Block::rhythmNote), 0);

    for (size_t i = 0; i < bytes.size() && offset + i < data.size(); ++i)
        data[offset + i] = bytes[i];
    markSeen (key, offset, bytes.size());

    if (sendToDevice)
    {
        lastLocalEditMs = juce::Time::getMillisecondCounter();
        const auto addr = blockAddress (Block::rhythmNote, selectedPart, tone, pad) + offset;
        hub.send (roland::makeDT1 (deviceId, addr, bytes.data(), bytes.size()));
    }

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

svd::KitImage MC909EditorProcessor::kitImage() const
{
    svd::KitImage k;

    auto fill = [this] (const juce::String& key, uint8_t* dst, bool* known, size_t n)
    {
        const auto bi = blocks.find (key);
        const auto si = seen.find (key);
        for (size_t i = 0; i < n; ++i)
        {
            dst[i]   = (bi != blocks.end() && i < bi->second.size()) ? bi->second[i] : (uint8_t) 0;
            known[i] = si != seen.end() && i < si->second.size() && si->second[i] != 0;
        }
    };

    fill ("rhythmCommon:" + juce::String (selectedPart), k.common.data(), k.commonKnown.data(), k.common.size());
    for (int pad = 0; pad < svd::kKitPads; ++pad)
        fill (blockKeyFor (Block::rhythmNote, pad), k.pad[(size_t) pad].data(), k.padKnown[(size_t) pad].data(), k.pad[(size_t) pad].size());
    return k;
}

void MC909EditorProcessor::setKitName (const juce::String& newName)
{
    const auto key = "rhythmCommon:" + juce::String (selectedPart);
    auto& data = blocks[key];
    if (data.size() < mc909::blockByteCount (Block::rhythmCommon))
        data.resize (mc909::blockByteCount (Block::rhythmCommon), 0);

    const auto padded = newName.paddedRight (' ', 12).substring (0, 12);
    std::vector<uint8_t> bytes (12);
    for (int i = 0; i < 12; ++i)
    {
        const auto ch = padded[i];
        bytes[(size_t) i] = (uint8_t) (ch >= 32 && ch <= 126 ? ch : ' ');
        data[(size_t) i] = bytes[(size_t) i];
    }
    markSeen (key, 0, 12);

    lastLocalEditMs = juce::Time::getMillisecondCounter();
    hub.send (roland::makeDT1 (deviceId, blockAddress (Block::rhythmCommon, selectedPart, 0), bytes.data(), bytes.size()));
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

void MC909EditorProcessor::setPadName (int pad, const juce::String& newName)
{
    pad = juce::jlimit (0, 15, pad);
    const auto key = blockKeyFor (Block::rhythmNote, pad);
    auto& data = blocks[key];
    if (data.size() < mc909::blockByteCount (Block::rhythmNote))
        data.resize (mc909::blockByteCount (Block::rhythmNote), 0);

    const auto padded = newName.paddedRight (' ', 12).substring (0, 12);
    std::vector<uint8_t> bytes (12);
    for (int i = 0; i < 12; ++i)
    {
        const auto ch = padded[i];
        bytes[(size_t) i] = (uint8_t) (ch >= 32 && ch <= 126 ? ch : ' ');
        data[(size_t) i] = bytes[(size_t) i];
    }
    markSeen (key, 0, 12);

    lastLocalEditMs = juce::Time::getMillisecondCounter();
    hub.send (roland::makeDT1 (deviceId, blockAddress (Block::rhythmNote, selectedPart, 0, pad), bytes.data(), bytes.size()));
    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

juce::String MC909EditorProcessor::getPadName (int pad) const
{
    const auto it = blocks.find (blockKeyFor (Block::rhythmNote, pad));
    return it == blocks.end() ? juce::String() : asciiName (&it->second);
}

juce::String MC909EditorProcessor::getKitName() const
{
    return asciiName (findBlock (Block::rhythmCommon));
}

void MC909EditorProcessor::playTestNote (int noteNumber, int velocity, bool on)
{
    const int channel = selectedPart + 1;
    hub.send (on ? juce::MidiMessage::noteOn  (channel, noteNumber, (juce::uint8) velocity)
                 : juce::MidiMessage::noteOff (channel, noteNumber));
}

void MC909EditorProcessor::selectBankProgram (int part, int msb, int lsb, int program)
{
    lastLocalEditMs = juce::Time::getMillisecondCounter();
    const int channel = juce::jlimit (1, 16, part + 1);
    hub.sendAll ({ juce::MidiMessage::controllerEvent (channel, 0,  juce::jlimit (0, 127, msb)),
                   juce::MidiMessage::controllerEvent (channel, 32, juce::jlimit (0, 127, lsb)),
                   juce::MidiMessage::programChange   (channel,     juce::jlimit (0, 127, program)) });
}

void MC909EditorProcessor::detectDevice()
{
    hub.send (roland::makeIdentityRequest());
}

//==============================================================================
void MC909EditorProcessor::parameterChanged (const juce::String& paramId, float newValue)
{
    lastLocalEditMs = juce::Time::getMillisecondCounter();
    if (paramId.startsWith ("macro."))
    {
        const int slot = paramId.fromFirstOccurrenceOf (".", false, false).getIntValue() - 1;

        // Ignore the burst of values a host replays while loading a project, and the
        // value we set ourselves when a knob is (re)assigned.
        if (macroSuppress || juce::Time::getMillisecondCounter() < macroQuietUntil)
            return;

        if (juce::isPositiveAndBelow (slot, numMacros))
        {
            macroValue[slot].store (newValue);
            macroDirty.fetch_or (1u << slot);
        }
        return;
    }

    // Host automation goes out as Quick SysEx: four bytes shorter than DT1 and
    // able to address several tones at once, which is what the hardware's own
    // knobs use.
    for (const auto& ap : quick::automatable())
    {
        if (paramId == ap.id)
        {
            const uint8_t page = quick::kPatchPage + (uint8_t) selectedPart;
            hub.send (roland::makeQuickSysEx (deviceId,
                                              page,
                                              ap.offset,
                                              (uint8_t) juce::jlimit (0, 127, (int) newValue),
                                              (uint8_t) toneMask));
            return;
        }
    }
}

namespace
{
    /** Panel knob / slider code (the param byte of the unit's quick message) -> the editor parameter it moves.
        Values are the raw 0-127 control positions, which are the editor's raw values for these parameters.
        Envelope slots: attack = time 1, decay = time 2, sustain = level 3, release = time 4.
        A patch part edits the selected tone; a rhythm part edits the selected pad (its filter / amp / pitch
        envelope section is shared by the pad's tones). Anything not listed is left to the re-read that follows
        every panel move (Tune sends one code for Fine and Coarse; LFO Rate is 0-149 against the knob's 0-127). */
    const mc909::ParamDef* panelParamFor (int code, bool rhythm)
    {
        static const std::map<int, juce::String> patchIds
        {
            { 0x05, "tone.penv_depth" }, { 0x06, "tone.penv_t1" },  { 0x07, "tone.penv_t2" },
            { 0x0b, "tone.tvf_cutoff" }, { 0x0c, "tone.tvf_reso" }, { 0x0d, "tone.tvf_env_depth" },
            { 0x0e, "tone.tvf_t1" },     { 0x0f, "tone.tvf_t2" },   { 0x10, "tone.tvf_l3" },        { 0x11, "tone.tvf_t4" },
            { 0x12, "tone.tva_t1" },     { 0x13, "tone.tva_t2" },   { 0x14, "tone.tva_l3" },        { 0x15, "tone.tva_t4" },
            { 0x16, "tone.lfo1.morph" }
        };
        static const std::map<int, juce::String> rhythmIds
        {
            { 0x05, "rn.penv_depth" },   { 0x06, "rn.penv_t1" },    { 0x07, "rn.penv_t2" },
            { 0x0b, "rn.tvf_cutoff" },   { 0x0c, "rn.tvf_reso" },   { 0x0d, "rn.tvf_env_depth" },
            { 0x0e, "rn.tvf_t1" },       { 0x0f, "rn.tvf_t2" },     { 0x10, "rn.tvf_l3" },        { 0x11, "rn.tvf_t4" },
            { 0x12, "rn.tva_t1" },       { 0x13, "rn.tva_t2" },     { 0x14, "rn.tva_l3" },        { 0x15, "rn.tva_t4" }
        };

        static std::map<int, const mc909::ParamDef*> patchCache, rhythmCache;
        if (patchCache.empty())
        {
            for (const auto& [c, id] : patchIds)
                for (const auto& p : mc909::allParams())
                    if (p.id == id)
                        patchCache[c] = &p;

            for (const auto& [c, id] : rhythmIds)
                for (const auto& p : mc909::allParams())
                    if (p.id == id)
                        rhythmCache[c] = &p;
        }

        const auto& cache = rhythm ? rhythmCache : patchCache;
        const auto it = cache.find (code);
        return it == cache.end() ? nullptr : it->second;
    }
}

void MC909EditorProcessor::sysExReceived (const juce::MidiMessage& m)
{
    if (roland::isMC909IdentityReply (m))
    {
        const auto id = hub.currentInputId();
        editListeners.call ([&id] (EditListener& l) { l.deviceDetected (id); });
        return;
    }

    const bool learning = learn.isActive();
    if (learning)
        learn.feedSysEx (m);

    // Panel moves on the unit arrive as short 11-byte messages: F0 41 dev 5D 12 <page+part> <param> <value> .. csum F7
    // (a knob sweep sends one per step). The page is 0x00 + part for a patch part and 0x20 + part for a rhythm part.
    // The common knobs (cutoff, resonance, envelopes, LFO...) are applied straight to the selected tone (patch part) or
    // pad (rhythm part), so the editor's knobs move with the unit's; once the stream stops, Follow re-reads the part
    // to confirm it.
    if (const auto* raw = m.getSysExData(); m.getSysExDataSize() >= 7 && raw[0] == 0x41 && raw[2] == 0x5d && raw[3] == 0x12
                                            && ((raw[4] >> 4) == 0 || (raw[4] >> 4) == 2))
    {
        if (followUnit.load() && ! learning && juce::Time::getMillisecondCounter() - lastLocalEditMs.load() >= 900)
        {
            const int part = raw[4] & 0x0f;
            const bool patchPage = (raw[4] >> 4) == 0;
            const auto now = juce::Time::getMillisecondCounter();
            bool applied = false;

            if (part == selectedPart)
                if (const auto* def = panelParamFor (raw[5], ! patchPage))
                {
                    setParameterValue (*def, raw[6], false);
                    applied = true;
                }

            if (followDueAt.load() == 0)
                hub.logLine ("unit panel move on part " + juce::String (part + 1) + " (" + (patchPage ? "patch" : "rhythm") + " page, param "
                             + juce::String::toHexString (raw[5]) + (applied ? ", applied live" : ", will re-read") + ")");

            followPart = part;
            followSwitch = true;
            followDueAt = now + (applied ? 900u : 450u);
        }
        return;
    }

    roland::DT1 dt;
    if (! roland::parseDT1 (m, dt))
    {
        ++sysexUnreadable;
        hub.logLine ("  -> not a valid DT1 for this model (wrong header or checksum)");
        return;
    }

    // Work out which block this belongs to by comparing absolute addresses.
    const Block candidates[] { Block::patchCommon, Block::patchTMT, Block::patchTone,
                               Block::partInfoPart, Block::compEQ,
                               Block::systemCommon, Block::mastering,
                               Block::rhythmCommon, Block::rhythmNote,
                               Block::setup, Block::mfx1, Block::mfx2, Block::reverb };

    const uint32_t incoming = dt.address.toLinear();

    const int savedTone = selectedTone, savedPad = selectedPad;
    bool matched = false;

    // Part Info of any of the 16 parts (the Part mixer asks for all of them).
    for (int part = 0; part < 16 && ! matched; ++part)
    {
        const uint32_t base = blockAddress (Block::partInfoPart, part, 0, 0).toLinear();
        if (incoming >= base && incoming < base + mc909::blockByteCount (Block::partInfoPart))
        {
            auto& data = blocks["partInfo:" + juce::String (part)];
            if (data.size() < mc909::blockByteCount (Block::partInfoPart))
                data.resize (mc909::blockByteCount (Block::partInfoPart), 0);

            for (size_t i = 0; i < dt.data.size(); ++i)
                if (incoming - base + i < data.size())
                    data[incoming - base + i] = dt.data[i];

            partInfoSeen[part] = true;
            matched = true;

            // The unit announces a patch / rhythm set change on a part as a tiny Part Info write:
            // 3 bytes at offset 1 (bank MSB, bank LSB, program). Our own reads come back from offset 0
            // and are bigger, so this is the unit speaking. Follow it.
            if (followUnit.load() && ! learning && incoming - base == 1 && dt.data.size() == 3
                && juce::Time::getMillisecondCounter() - lastLocalEditMs.load() >= 900)
            {
                hub.logLine ("unit changed the patch on part " + juce::String (part + 1) + " (bank "
                             + juce::String (dt.data[0]) + "/" + juce::String (dt.data[1]) + ", program " + juce::String (dt.data[2]) + ")");
                followPart = part;
                followDueAt = juce::Time::getMillisecondCounter() + 350;
            }
        }
    }

    for (auto b : candidates)
    {
        const int count = (b == Block::patchTone) ? 4 : (b == Block::rhythmNote) ? (int) mc909::kRhythmPads : 1;

        for (int n = 0; n < count && ! matched; ++n)
        {
            if (b == Block::patchTone)  selectedTone = n;
            if (b == Block::rhythmNote) selectedPad  = n;

            const uint32_t base = blockAddress (b, selectedPart, selectedTone, selectedPad).toLinear();
            const uint32_t size = mc909::blockByteCount (b);

            if (incoming >= base && incoming < base + size)
            {
                auto& data = blockData (b);
                const uint32_t start = incoming - base;

                for (size_t i = 0; i < dt.data.size(); ++i)
                    if (start + i < data.size())
                        data[start + i] = dt.data[i];

                markSeen (blockKey (b), start, dt.data.size());
                matched = true;
            }
        }

        if (matched)
            break;
    }

    selectedTone = savedTone;
    selectedPad  = savedPad;

    if (matched)
    {
        ++dt1Stored;
        editListeners.call ([] (EditListener& l) { l.modelChanged(); });
    }
    else
    {
        ++dt1Unplaced;
        hub.logLine ("  -> DT1 at address " + juce::String::toHexString (dt.address.b.data(), 4, 1)
                     + " does not fall inside any block this editor knows");
    }
}

//==============================================================================
void MC909EditorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree root ("MC909EditorState");

    root.setProperty ("part",     selectedPart, nullptr);
    root.setProperty ("tone",     selectedTone, nullptr);
    root.setProperty ("pad",      selectedPad,  nullptr);
    root.setProperty ("toneMask", toneMask,     nullptr);
    root.setProperty ("deviceId", (int) deviceId, nullptr);
    root.setProperty ("midiOut",  hub.currentOutputId(), nullptr);
    root.setProperty ("midiIn",   hub.currentInputId(),  nullptr);
    root.setProperty ("midiThru", midiThru.load(), nullptr);
    root.setProperty ("thruToPart", thruToPart.load(), nullptr);
    root.setProperty ("followUnit", followUnit.load(), nullptr);

    juce::ValueTree blocksTree ("Blocks");
    for (const auto& [key, data] : blocks)
    {
        juce::ValueTree b ("Block");
        b.setProperty ("key", key, nullptr);
        b.setProperty ("data", juce::Base64::toBase64 (data.data(), data.size()), nullptr);
        blocksTree.appendChild (b, nullptr);
    }
    root.appendChild (blocksTree, nullptr);

    juce::ValueTree macros ("Macros");
    for (int n = 0; n < numMacros; ++n)
        macros.setProperty ("m" + juce::String (n), macroDef[n] != nullptr ? macroDef[n]->id : juce::String(), nullptr);
    root.appendChild (macros, nullptr);
    root.appendChild (valueTree.copyState(), nullptr);

    juce::MemoryOutputStream stream (destData, false);
    root.writeToStream (stream);
}

void MC909EditorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto root = juce::ValueTree::readFromData (data, (size_t) sizeInBytes);
    if (! root.isValid())
        return;

    selectedPart = root.getProperty ("part", 0);
    selectedTone = root.getProperty ("tone", 0);
    selectedPad  = juce::jlimit (0, 15, (int) root.getProperty ("pad", 1));
    toneMask     = root.getProperty ("toneMask", quick::kAllTones);
    deviceId     = (uint8_t) (int) root.getProperty ("deviceId", 0x10);

    blocks.clear();
    if (auto blocksTree = root.getChildWithName ("Blocks"); blocksTree.isValid())
    {
        for (const auto& b : blocksTree)
        {
            juce::MemoryOutputStream out;
            if (juce::Base64::convertFromBase64 (out, b.getProperty ("data").toString()))
            {
                const auto* p = (const uint8_t*) out.getData();
                blocks[b.getProperty ("key").toString()] =
                    std::vector<uint8_t> (p, p + out.getDataSize());
            }
        }
    }

    macroQuietUntil = juce::Time::getMillisecondCounter() + 2000;
    macroDirty = 0;

    if (auto params = root.getChildWithName (valueTree.state.getType()); params.isValid())
        valueTree.replaceState (params);

    {
        auto macros = root.getChildWithName ("Macros");
        for (int n = 0; n < numMacros; ++n)
        {
            const mc909::ParamDef* found = nullptr;
            const auto id = macros.getProperty ("m" + juce::String (n)).toString();
            if (id.isNotEmpty())
                for (const auto& d : allParams())
                    if (d.id == id) { found = &d; break; }

            macroDef[n] = found;
            macroLastRaw[n] = -1;
            if (auto* m = dynamic_cast<MacroParam*> (getMacroParameter (n)))
                m->setLabel (found != nullptr ? found->name : juce::String());
        }
        updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
    }

    midiThru = (bool) root.getProperty ("midiThru", isInstrumentBuild);
    thruToPart = (bool) root.getProperty ("thruToPart", isInstrumentBuild);
    followUnit = (bool) root.getProperty ("followUnit", true);

    hub.openOutput (root.getProperty ("midiOut", "").toString());
    hub.openInput  (root.getProperty ("midiIn",  "").toString());

    editListeners.call ([] (EditListener& l) { l.modelChanged(); });
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MC909EditorProcessor();
}
