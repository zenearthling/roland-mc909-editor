#pragma once
#include "SvdFile.h"
#include "SvdKit.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include "MC909Map.h"
#include "MidiHub.h"
#include "AudioAnalyser.h"
#include "PanelLearn.h"
#include "Xl3Map.h"

#include <map>

class MC909EditorProcessor : public juce::AudioProcessor,
                             private MidiHub::Listener,
                             private juce::AudioProcessorValueTreeState::Listener,
                             private juce::Timer
{
public:
    MC909EditorProcessor();
    ~MC909EditorProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override
    {
        analyser.prepare (sampleRate);
        silence.setSize (2, juce::jmax (samplesPerBlock, 4096));
        silence.clear();
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override { return true; }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    /** Read-only look at the audio passing through (the MC-909's return, when it is routed here). */
    AudioAnalyser analyser;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MC-909 Editor"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    // Editing model
    //==============================================================================

    /** Change one parameter and push a DT1 to the hardware. */
    void setParameterValue (const mc909::ParamDef& p, int rawValue, bool sendToDevice = true);

    /** Current raw value from the local mirror of the device state. */
    int getParameterValue (const mc909::ParamDef& p) const;

    /** Part Info settings (level, pan, sends, output, receive) of ANY of the 16 parts, without
        changing which part is selected. Used by the Part mixer. */
    int  getPartValue (int part, const mc909::ParamDef& p) const;
    void setPartValue (int part, const mc909::ParamDef& p, int rawValue, bool sendToDevice = true);
    bool havePartInfo (int part) const { return juce::isPositiveAndBelow (part, 16) && partInfoSeen[part]; }
    bool haveAllPartInfo() const;
    void requestPartInfo (int gapMs = 60);   ///< asks the unit for all 16 parts' Part Info blocks

    /** Patch name lives at Patch Common 0x00..0x0B as 12 ASCII bytes. */
    juce::String getPatchName() const;
    void setPatchName (const juce::String& newName);

    /** Ask the device for one block, or for everything the editor shows. */
    void requestBlock (mc909::Block b, int gapMs = -1);
    void requestAll();

    /** Diagnostic: asks for the patch blocks with a range of candidate sizes, so the log
        shows which size the unit accepts. Triggered by Alt+click on Get. */
    void probePatchSizes();

    /** Push the whole local edit buffer back to the device. */
    void sendAll();

    /** Replace the selected part's patch (Patch Common, TMT and the four tones) with one read from a
        snd909.svd, and send it to the unit. The patch's own effect settings are not in the file's
        decoded part, so the part's current effects stay as they are. */
    void loadPatchFromSvd (const svd::PatchBlocks&);

    //==============================================================================
    // Note activity, for the keyboard display. Fed by MIDI the host routes to the plugin
    // (instrument build) and by notes arriving from the unit on the MIDI In port.
    //==============================================================================
    void noteSeen (int channel0, int note, bool on);

    /** Bit 0 = held. Bits 1 and 2 = "struck since last looked at", one per display (keyboard
        and pad list) so very short notes still flash. Pass the display's bit to clear it. */
    static constexpr uint8_t strikeKeyboard = 2, strikePads = 4, strikeKit = 8;
    uint8_t takeNoteState (int channel0, int note, uint8_t strikeBit);

    /** Follow the unit: when it reports a patch change or a panel knob move (needs System > MIDI Tx
        on the unit), read the part back so the editor shows what the unit has. */
    void setFollowUnit (bool on) { followUnit = on; }

    /** The editor says whether the Rhythm tab is showing, so Follow unit also re-reads the rhythm kit then. */
    void setRhythmTabOpen (bool open) { rhythmTabOpen = open; }
    bool getFollowUnit() const   { return followUnit.load(); }

    /** Learn panel: a guided capture of what the unit's knobs and sliders send (see PanelLearn.h). */
    panellearn::Session& panelLearn() { return learn; }

    /** Instrument build: -1 not seen yet, 0 the host has not switched the sidechain on, else its channel count.
        Shown next to "no audio" so it is clear whether Live offered the sidechain at all. */
    int sidechainState() const noexcept { return sidechainChannels.load(); }

    /** Read only the selected part's patch (common, TMT, four tones) and Part Info: lighter than requestAll. */
    void requestPatchOnly (int gapMs = 120);

    /** Forward MIDI the host sends this plugin on to the MC-909 (instrument build). */
    void setMidiThru (bool on)  { midiThru = on; }
    bool getMidiThru() const    { return midiThru.load(); }

    /** Instrument build: play whatever the host sends (the MPK, a MIDI clip) on the part selected in the
        editor, whatever channel it arrives on. Off = each message keeps its own channel. */
    void setThruToPart (bool on) { thruToPart = on; }
    bool getThruToPart() const   { return thruToPart.load(); }

    static constexpr bool isInstrumentBuild =
#ifdef MC909_INSTRUMENT
        true;
#else
        false;
#endif

    void setSelectedPart (int part);
    void setSelectedTone (int tone);
    void setSelectedPad (int pad);

    //==============================================================================
    // Assignable knobs. Eight host-visible parameters ("Knob 1".."Knob 8"); each can be
    // pointed at any editor parameter, and then follows the part / pad / tone selected in
    // the editor. Map them to a controller with the host's own MIDI mapping.
    //==============================================================================
    static constexpr int numMacros = 8;
    const mc909::ParamDef* getMacroDef (int slot) const;
    void assignMacro (int slot, const mc909::ParamDef* def);   // nullptr clears
    juce::RangedAudioParameter* getMacroParameter (int slot);
    int  getSelectedPad() const { return selectedPad; }

    //==============================================================================
    // Kit builder: edit any of the 16 pads of the selected rhythm part without changing the selected pad.
    //==============================================================================
    /** `pad` 0-15 (key 59 + pad). `tone` 0-3 picks the WMT tone for parameters that repeat per tone. */
    int  getPadValue (int pad, const mc909::ParamDef& p, int tone = 0) const;
    void setPadValue (int pad, const mc909::ParamDef& p, int rawValue, int tone = 0, bool sendToDevice = true);

    bool selectedPartIsRhythm() const { return partIsRhythm (selectedPart); }

    /** The selected part's kit as the byte images snd909.svd packing wants, flagged with the bytes that
        really arrived from the unit. Check it with svd::kitCheck before writing it anywhere. */
    svd::KitImage kitImage() const;

    /** Rhythm set name (12 characters) in Rhythm Common; sent to the unit. */
    void setKitName (const juce::String&);

    /** Name of one drum (the pad's tone name, 12 characters), pad 0-15; sent to the unit. */
    void setPadName (int pad, const juce::String&);

    /** Name of a rhythm pad / of the kit, from the last Get (empty if not read yet). */
    juce::String getPadName (int pad) const;
    juce::String getKitName() const;
    void requestEffects (int gapMs = 150);
    void requestRhythm (int gapMs = 100);
    int  getSelectedPart() const { return selectedPart; }
    int  getSelectedTone() const { return selectedTone; }

    /** Bitmask of tones that automation and Quick SysEx apply to. */
    void setToneMask (int mask) { toneMask = mask & 0x0F; }
    int  getToneMask() const    { return toneMask; }

    void setDeviceId (int id) { deviceId = (uint8_t) juce::jlimit (0x10, 0x7F, id); }
    int  getDeviceId() const  { return deviceId; }

    /** Audition a note on the device without leaving the editor. */
    void playTestNote (int noteNumber, int velocity, bool on);

    /** Bank Select (CC#0 = msb, CC#32 = lsb) then Program Change (0-based) on a part's MIDI channel.
        This is how a preset patch (MSB 81) or rhythm set (MSB 82) is chosen; the unit's edit
        buffer changes, so the caller should read it back afterwards (requestAll). */
    void selectBankProgram (int part, int msb, int lsb, int program);

    /** Probe every MIDI input for an MC-909 identity reply. */
    void detectDevice();

    MidiHub& midi() { return hub; }

    /** Diagnostics for the header: replies stored / replies we could not place / unreadable. */
    int rxStored() const    { return dt1Stored; }
    int rxUnplaced() const  { return dt1Unplaced; }
    int rxUnreadable() const { return sysexUnreadable; }
    juce::AudioProcessorValueTreeState& apvts() { return valueTree; }

    struct EditListener
    {
        virtual ~EditListener() = default;
        virtual void modelChanged() = 0;
        virtual void deviceDetected (const juce::String& inputId) {}
    };

    void addEditListener (EditListener* l)    { editListeners.add (l); }
    void removeEditListener (EditListener* l) { editListeners.remove (l); }

private:
    //==============================================================================
    void sysExReceived (const juce::MidiMessage&) override;
    void timerCallback() override;
    void parameterChanged (const juce::String& paramId, float newValue) override;

    juce::String blockKey (mc909::Block b) const;
    std::vector<uint8_t>& blockData (mc909::Block b);
    const std::vector<uint8_t>* findBlock (mc909::Block b) const;
    juce::String blockKeyFor (mc909::Block b, int pad) const;
    uint32_t effectiveOffset (const mc909::ParamDef& p) const;

    static int readValue (const std::vector<uint8_t>& data, uint32_t offset, int numBytes);

    juce::AudioProcessorValueTreeState::ParameterLayout makeLayout();

    MidiHub hub;
    panellearn::Session learn;
    int dt1Stored = 0, dt1Unplaced = 0, sysexUnreadable = 0;
    juce::AudioProcessorValueTreeState valueTree;

    std::map<juce::String, std::vector<uint8_t>> blocks;
    std::map<juce::String, std::vector<uint8_t>> seen;   // same keys: 1 where a byte came from the unit (or was set by us)
    void markSeen (const juce::String& key, size_t offset, size_t count);

    bool    partInfoSeen[16] {};
    std::atomic<uint8_t> noteStates[16][128] {};
    std::atomic<bool>    midiThru { isInstrumentBuild };
    std::atomic<bool>    thruToPart { false };   // transparent by default: each message keeps its own channel

    // Follow the unit (see setFollowUnit). The MIDI thread only sets these; timerCallback acts on them.
    std::atomic<bool>     followUnit { true };
    std::atomic<bool>     rhythmTabOpen { false };
    std::atomic<uint32_t> followDueAt { 0 };      // 0 = nothing pending, else the time (ms) to read
    std::atomic<bool> followSwitch { false };   // the pending follow came from a panel move: jump the editor to that part
    std::atomic<int>      followPart { -1 };      // part whose patch changed, -1 = selected part
    std::atomic<uint32_t> lastLocalEditMs { 0 };  // our own edits: ignore echoes for a moment
    void controlFromUnit (const juce::MidiMessage&);
    juce::AudioBuffer<float> silence;
    std::atomic<int> sidechainChannels { -1 };   // -1 = not seen yet, 0 = bus off, n = channels the host gave us

    int     selectedPart = 0;
    int     selectedTone = 0;
    int     selectedPad  = 1;     // pad 2 = key C4
    int     toneMask     = mc909::quick::kAllTones;
    uint8_t deviceId     = 0x10;

    const mc909::ParamDef* macroDef[numMacros] {};
    std::atomic<float>     macroValue[numMacros] {};
    std::atomic<uint32_t>  macroDirty { 0 };
    int                    macroLastRaw[numMacros];
    uint32_t               macroQuietUntil = 0;
    bool                   macroSuppress = false;

    // Launch Control XL 3 (see Xl3Map.h): CCs seen on the audio thread, applied on the message thread.
    std::atomic<int>       xl3Value[xl3::numKnobs + xl3::numFaders] {};
    std::atomic<uint32_t>  xl3Dirty { 0 };
    const mc909::ParamDef* xl3Param (int knob, bool rhythm) const;
    bool                   partIsRhythm (int part) const;
    void                   applyXl3 (uint32_t mask);

    juce::ListenerList<EditListener> editListeners;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MC909EditorProcessor)
};
