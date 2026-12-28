#include "PluginEditor.h"
#include "Help.h"
#include "SvdSearch.h"
#include <cstdio>

namespace
{
    struct SvdSourceData { svd::File file; juce::String path; };

    SvdSourceData& svdSource (mc909search::Kind k)
    {
        static SvdSourceData data[2];
        return data[k == mc909search::Kind::userPatch ? 0 : 1];
    }
}


using namespace mc909;

//==============================================================================
ParamRow::ParamRow (MC909EditorProcessor& p, const ParamDef& d)
    : proc (p), def (d)
{
    label.setText (def.name, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centredLeft);
    label.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (label);

    if (def.isChoice())
    {
        for (int i = 0; i < def.choices.size(); ++i)
            combo.addItem (def.choices[i], i + 1);

        combo.addListener (this);
        addAndMakeVisible (combo);
    }
    else
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
        slider.setRange (def.toDisplay (def.rawMin), def.toDisplay (def.rawMax),
                         juce::jmax (1, def.dispMul));
        slider.addListener (this);
        addAndMakeVisible (slider);
    }

    refresh();
}

void ParamRow::resized()
{
    auto r = getLocalBounds().reduced (2, 1);
    label.setBounds (r.removeFromLeft (160));

    if (def.isChoice()) combo.setBounds (r.removeFromLeft (200));
    else                slider.setBounds (r);
}

void ParamRow::refresh()
{
    const juce::ScopedValueSetter<bool> guard (updating, true);
    const int raw = proc.getParameterValue (def);

    if (def.isChoice())
        combo.setSelectedId (juce::jlimit (1, def.choices.size(), raw - def.rawMin + 1),
                             juce::dontSendNotification);
    else
        slider.setValue (def.toDisplay (raw), juce::dontSendNotification);
}

void ParamRow::sliderValueChanged (juce::Slider* s)
{
    if (updating)
        return;

    proc.setParameterValue (def, def.fromDisplay ((int) s->getValue()));
}

void ParamRow::comboBoxChanged (juce::ComboBox* c)
{
    if (updating)
        return;

    proc.setParameterValue (def, def.rawMin + c->getSelectedId() - 1);
}

//==============================================================================
ParamPanel::ParamPanel (MC909EditorProcessor& p, Block b)
{
    for (const auto* def : paramsForBlock (b))
        rows.add (new ParamRow (p, *def));

    for (auto* r : rows)
        holder.addAndMakeVisible (r);

    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
}

void ParamPanel::resized()
{
    viewport.setBounds (getLocalBounds());

    constexpr int rowHeight = 24;
    const int width = juce::jmax (400, viewport.getMaximumVisibleWidth());
    holder.setSize (width, rowHeight * rows.size());

    int y = 0;
    for (auto* r : rows)
    {
        r->setBounds (0, y, width, rowHeight);
        y += rowHeight;
    }
}

void ParamPanel::refresh()
{
    for (auto* r : rows)
        r->refresh();
}

//==============================================================================
MC909EditorComponent::MC909EditorComponent (MC909EditorProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lookAndFeel);
    proc.addEditListener (this);

    addAndMakeVisible (content);
    content.onPaint = [this] (juce::Graphics& g) { paintContent (g); };

    content.addAndMakeVisible (midiOutBox);
    content.addAndMakeVisible (midiInBox);
    content.addAndMakeVisible (deviceIdBox);
    content.addAndMakeVisible (partBox);
    content.addAndMakeVisible (automateLabel);
    content.addAndMakeVisible (detectButton);
    content.addAndMakeVisible (searchButton);
    content.addAndMakeVisible (getButton);
    content.addAndMakeVisible (sendButton);
    content.addAndMakeVisible (patchNameLabel);
    content.addAndMakeVisible (patchNameEditor);
    content.addAndMakeVisible (statusLabel);
    content.addAndMakeVisible (tabs);
    content.addAndMakeVisible (keyboard);

    channelLabel.setFont (ui::font (10.0f));
    channelLabel.setColour (juce::Label::textColourId, ui::col::textDim);
    channelLabel.setJustificationType (juce::Justification::centredRight);
    channelLabel.setInterceptsMouseClicks (false, false);
    content.addAndMakeVisible (channelLabel);

    loadedLabel.setFont (ui::font (10.5f, true));
    loadedLabel.setColour (juce::Label::textColourId, juce::Colour (0xffff8a3d));
    loadedLabel.setJustificationType (juce::Justification::centredLeft);
    loadedLabel.setInterceptsMouseClicks (false, false);
    content.addAndMakeVisible (loadedLabel);

    thruButton.setTooltip ("Pass MIDI that the host sends this plugin on to the MC-909. "
                           "Turn on when your MIDI tracks and the MPK are routed to this plugin; "
                           "turn off if they also go straight to the UM-1, or notes will double.");
    thruButton.setToggleState (proc.getMidiThru(), juce::dontSendNotification);
    thruButton.onClick = [this] { proc.setMidiThru (thruButton.getToggleState()); };
    content.addAndMakeVisible (thruButton);

    toPartButton.setTooltip ("Play the MPK and any MIDI clips routed to this plugin on the part selected above, "
                             "whatever channel they arrive on. Turn off to let each message keep its own channel "
                             "(for example, several MIDI clips driving different parts).");
    toPartButton.setToggleState (proc.getThruToPart(), juce::dontSendNotification);
    toPartButton.onClick = [this] { proc.setThruToPart (toPartButton.getToggleState()); updateChannelLabel(); };
    content.addAndMakeVisible (toPartButton);

    followButton.setTooltip ("Read the part back when you change a patch or turn a knob on the MC-909, so the editor "
                             "shows what the unit has. Needs System > MIDI Tx (F3) on the unit: Transmit Program Change and "
                             "Transmit Bank Select ON, and Transmit Patch Edit Type set (QUICK or CC).");
    followButton.setToggleState (proc.getFollowUnit(), juce::dontSendNotification);
    followButton.onClick = [this] { proc.setFollowUnit (followButton.getToggleState()); };
    content.addAndMakeVisible (followButton);

    learnButton.setTooltip ("Guided capture of what the MC-909's own knobs and sliders send. It names one control at a time; "
                            "turn it and the editor records the message. Saves Documents/MC909-panel-map.json.");
    learnButton.onClick = [this] { if (learnOverlay != nullptr && ! learnOverlay->running()) learnOverlay->begin(); };
    content.addAndMakeVisible (learnButton);

    macroBar = std::make_unique<MacroBar> (proc, [this] { teachModeChanged(); });
    content.addAndMakeVisible (*macroBar);
    teachOverlay = std::make_unique<TeachOverlay> (
        [this] (juce::Point<int> p) { return pickAt (p); },
        [this] (const mc909::ParamDef& d) { macroBar->assignArmed (d); });
    content.addChildComponent (*teachOverlay);
    helpOverlay = std::make_unique<HelpOverlay> ([this] (juce::Point<int> p, juce::String& t, juce::String& r, juce::String& b) { return helpAt (p, t, r, b); });
    content.addChildComponent (*helpOverlay);
    macroBar->onHelp = [this] { helpModeChanged(); };
    learnOverlay = std::make_unique<panellearn::Overlay> (proc.panelLearn(), [this] { learnButton.setToggleState (false, juce::dontSendNotification); });
    content.addChildComponent (*learnOverlay);

    // Kit builder: above the teach / help layers, below the search overlay (which it opens to browse a drum's wave).
    {
        KitPanel::Host kitHost;
        kitHost.browseDrum    = [this] (int pad) { proc.setSelectedPad (pad); proc.setSelectedTone (0); browseWaves (0); };
        kitHost.suggestedFile = [this] { return juce::File (svdSource (mc909search::Kind::userPatch).path); };
        kitHost.status        = [this] (const juce::String& s) { flashStatus (s); };
        kitHost.closed        = [this] { grabKeyboardFocus(); };
        kitPanel = std::make_unique<KitPanel> (proc, std::move (kitHost));
        content.addChildComponent (*kitPanel);
    }

    // Added last so it sits above everything else, including the teach / help layers.
    SearchOverlay::Host searchHost;
    searchHost.describeAction = [this] (const mc909search::Entry& e) { return searchActionText (e); };
    searchHost.perform        = [this] (const mc909search::Entry& e, bool audition) { return performSearchAction (e, audition); };
    searchHost.cancelBrowse   = [this] { endWaveBrowse (true); };
    searchHost.closed         = [this] { endWaveBrowse (false); grabKeyboardFocus(); };
    searchHost.chooseSource   = [this] (mc909search::Kind k) { chooseSvd (k); };
    searchHost.sourceInfo     = [this] (mc909search::Kind k) { return svdInfo (k); };
    searchOverlay = std::make_unique<SearchOverlay> (std::move (searchHost));

    // Reload the USER / CARD files used last time (once per process; instances share them).
    {
        juce::PropertiesFile props (svdSettingsOptions());
        for (auto k : { mc909search::Kind::userPatch, mc909search::Kind::cardPatch })
        {
            const juce::File f (props.getValue (k == mc909search::Kind::userPatch ? "svdUser" : "svdCard"));
            if (f.existsAsFile() && svdSource (k).path.isEmpty())
                loadSvd (k, f);
        }
        searchOverlay->refreshSources();
    }
    content.addChildComponent (*searchOverlay);

    searchButton.setTooltip ("Search every waveform, patch, rhythm kit and pattern in the MC-909  (Ctrl/Cmd+F)");
    searchButton.onClick = [this] { openSearch(); };
    setWantsKeyboardFocus (true);

    automateLabel.setFont (ui::font (10.5f, true).withExtraKerningFactor (0.12f));
    automateLabel.setColour (juce::Label::textColourId, ui::col::textDim);
    automateLabel.setJustificationType (juce::Justification::centredRight);
    automateLabel.setTooltip ("Tones that host automation and Quick SysEx knob moves apply to");

    for (int i = 0; i < 4; ++i)
    {
        auto& b = toneMaskButtons[i];
        b.setButtonText (juce::String (i + 1));
        b.setToggleState ((proc.getToneMask() & (1 << i)) != 0, juce::dontSendNotification);
        b.onClick = [this]
        {
            int mask = 0;
            for (int n = 0; n < 4; ++n)
                if (toneMaskButtons[n].getToggleState())
                    mask |= (1 << n);

            proc.setToneMask (mask);
        };
        content.addAndMakeVisible (b);
    }

    refreshDeviceLists();

    midiOutBox.onChange = [this]
    {
        const auto devices = proc.midi().availableOutputs();
        const int idx = midiOutBox.getSelectedId() - 1;
        proc.midi().openOutput (juce::isPositiveAndBelow (idx, devices.size())
                                    ? devices[idx].identifier : juce::String());
    };

    midiInBox.onChange = [this]
    {
        const auto devices = proc.midi().availableInputs();
        const int idx = midiInBox.getSelectedId() - 1;
        proc.midi().openInput (juce::isPositiveAndBelow (idx, devices.size())
                                   ? devices[idx].identifier : juce::String());
    };

    for (int i = 0x10; i <= 0x1F; ++i)
        deviceIdBox.addItem ("Unit " + juce::String (i - 0x0F), i);
    deviceIdBox.addItem ("Broadcast", 0x7F);
    deviceIdBox.setSelectedId (proc.getDeviceId(), juce::dontSendNotification);
    deviceIdBox.onChange = [this] { proc.setDeviceId (deviceIdBox.getSelectedId()); };

    for (int i = 1; i <= 16; ++i)
        partBox.addItem ("Part " + juce::String (i), i);
    partBox.setSelectedId (proc.getSelectedPart() + 1, juce::dontSendNotification);
    partBox.onChange = [this]
    {
        proc.setSelectedPart (partBox.getSelectedId() - 1);

        // Reading the whole unit (including all 16 rhythm pads) takes several seconds, during which the
        // unit is slow to answer notes. For a part change read only that part's patch, and leave the
        // rhythm kit until the Rhythm tab is opened.
        if (rhythmTabActive())
            proc.requestAll();
        else
        {
            proc.requestPatchOnly();
            rhythmStale = true;
        }
    };

    for (int i = 0; i < 4; ++i)
    {
        auto& b = toneButtons[i];
        b.setButtonText ("TONE " + juce::String (i + 1));
        b.setClickingTogglesState (true);
        b.setRadioGroupId (4101);
        b.setColour (juce::TextButton::buttonOnColourId, ui::toneColour (i));
        b.setToggleState (i == proc.getSelectedTone(), juce::dontSendNotification);
        b.onClick = [this, i]
        {
            if (! toneButtons[i].getToggleState())
                return;

            proc.setSelectedTone (i);
            refreshAll();
        };
        content.addAndMakeVisible (b);
    }

    detectButton.onClick = [this] { proc.detectDevice(); };
    getButton.onClick    = [this]
    {
        // Alt+click runs the size probe used to diagnose silent patch requests.
        if (juce::ModifierKeys::currentModifiers.isAltDown())
            proc.probePatchSizes();
        else
            proc.requestAll();
    };
    sendButton.onClick   = [this] { proc.sendAll(); };

    patchNameEditor.setTextToShowWhenEmpty ("(no patch loaded)", juce::Colours::grey);
    patchNameEditor.onReturnKey = [this] { proc.setPatchName (patchNameEditor.getText()); };
    patchNameEditor.onFocusLost = [this] { proc.setPatchName (patchNameEditor.getText()); };

    // Graphical pages first; the generic list pages follow for everything else.
    const auto tabColour = ui::col::bg;
    tabs.setTabBarDepth (32);
    tabs.setOutline (0);
    tabs.setIndent (0);
    tabs.onTabOpened = [this] (const juce::String& name)
    {
        proc.setRhythmTabOpen (name == "Rhythm");

        if (name == "Rhythm" && rhythmStale)
        {
            rhythmStale = false;
            proc.requestRhythm (100);
        }
    };

    pages.add (new TonePage (proc));
    pages.add (new ModPage (proc));
    pages.add (new OutPage (proc));
    pages.add (new RhythmPage (proc));
    pages.add (new PatchPage (proc));
    pages.add (new TmtPage (proc));
    pages.add (new FxPage (proc));
    tabs.addTab ("Tone", tabColour, pages[0], false);
    tabs.addTab ("Mod",  tabColour, pages[1], false);
    tabs.addTab ("Out",  tabColour, pages[2], false);
    tabs.addTab ("Rhythm", tabColour, pages[3], false);
    tabs.addTab ("Patch", tabColour, pages[4], false);
    tabs.addTab ("TMT",   tabColour, pages[5], false);
    tabs.addTab ("FX",    tabColour, pages[6], false);
    pages.add (new RoutingPage (proc));
    tabs.addTab ("Routing", tabColour, pages[7], false);

    if (auto* rp = dynamic_cast<RhythmPage*> (pages[3]))
        rp->onOpenKit = [this] { kitPanel->open(); };

    struct TabDef { const char* name; Block block; };
    const TabDef tabDefs[] {
        { "Part",     Block::partInfoPart },
        { "Comp/EQ",  Block::compEQ       },
        { "System",   Block::systemCommon },
        { "Master",   Block::mastering    },
        { "All Tone", Block::patchTone    },   // every tone parameter as a plain list
    };

    for (const auto& t : tabDefs)
    {
        if (t.block == Block::mastering || t.block == Block::compEQ || t.block == Block::partInfoPart)
        {
            // graphs, dials and a mixer instead of a list of sliders
            if (t.block == Block::partInfoPart)
            {
                auto* mixer = new PartMixerPage (proc);
                mixer->getBoard().onPartPicked = [this] (int part)
                {
                    partBox.setSelectedId (part + 1, juce::sendNotificationSync);   // same as picking it in the box
                };
                pages.add (mixer);
            }
            else
                pages.add (t.block == Block::mastering ? static_cast<ui::PageBase*> (new MasterPage (proc))
                                                       : static_cast<ui::PageBase*> (new CompEqPage (proc)));
            tabs.addTab (t.name, tabColour, pages.getLast(), false);
            continue;
        }

        auto* panel = new ParamPanel (proc, t.block);
        panels.add (panel);
        tabs.addTab (t.name, tabColour, panel, false);
    }

    for (auto* page : pages)
        page->onBrowseWaves = [this] (int t) { browseWaves (t); };

   #ifdef MC909_UI_DEMO
    if (juce::SystemStats::getEnvironmentVariable ("MC909_DEMO_BROWSE", {}).isNotEmpty())
        juce::Timer::callAfterDelay (2500, [this] { browseWaves (0); });
   #endif

    keyboard.setAvailableRange (24, 96);
    keyboard.setScrollButtonsVisible (false);       // the whole range fits; resized() sets the key width
    keyboard.setKeyWidth (17.0f);
    keyboard.setColour (juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour (0xffd8dbe1));
    keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff17191e));
    keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0xff3a3f4a));
    keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, juce::Colours::white.withAlpha (0.12f));
    keyboard.setColour (juce::MidiKeyboardComponent::textLabelColourId, ui::col::textDim);
    keyboardState.addListener (this);

    statusLabel.setJustificationType (juce::Justification::centredRight);
    statusLabel.setColour (juce::Label::textColourId, ui::col::textDim);
    statusLabel.setFont (ui::font (9.5f));
    statusLabel.setTooltip ("MIDI out port, MIDI in port, and SysEx messages received from the MC-909 so far. "
                            "If RX stays at 0 after Detect/Get, nothing is coming back. "
                            "A log of every SysEx message is written to Documents\\MC909-Editor-midi-log.txt");

    updateAccent();

   #ifdef MC909_UI_DEMO
    seedDemo();
   #endif

    refreshAll();

    for (auto* b : { &zoomOutButton, &zoomInButton })
        content.addAndMakeVisible (b);
    zoomOutButton.setTooltip ("Make the whole editor smaller");
    zoomInButton.setTooltip ("Make the whole editor bigger (you can also drag the window corner)");
    zoomOutButton.onClick = [this] { zoomBy (1.0f / 1.15f); };
    zoomInButton.onClick  = [this] { zoomBy (1.15f); };

    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) kBaseW / (double) kBaseH);
    setResizeLimits ((int) (kBaseW * 0.7), (int) (kBaseH * 0.7), (int) (kBaseW * 2.0), (int) (kBaseH * 2.0));

    {
        // Open at a size that fits the screen: smaller on small laptops, a little bigger on large displays.
        const auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr
                              ? juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea
                              : juce::Rectangle<int> (0, 0, 1600, 900);
        const float z = juce::jlimit (0.7f, 1.3f, juce::jmin ((float) area.getHeight() * 0.9f / (float) kBaseH,
                                                              (float) area.getWidth()  * 0.9f / (float) kBaseW));
        setSize ((int) (kBaseW * z), (int) (kBaseH * z));
    }

    startTimerHz (30);
}

MC909EditorComponent::~MC909EditorComponent()
{
    stopTimer();
    keyboardState.removeListener (this);
    proc.removeEditListener (this);
    setLookAndFeel (nullptr);
}

//==============================================================================
// Search
//==============================================================================
bool MC909EditorComponent::keyPressed (const juce::KeyPress& k)
{
    // Ctrl+F on Windows / Linux, Cmd+F on macOS.
    if (k == juce::KeyPress ('f', juce::ModifierKeys::commandModifier, 0))
    {
        openSearch();
        return true;
    }
    return false;
}

void MC909EditorComponent::openSearch()
{
    waveTarget = 0;                  // a wave picked from plain Search goes to Wave L, as always
    searchOverlay->open();
}

void MC909EditorComponent::browseWaves (int target)
{
    beginWaveBrowse (target);

    // Start on the wave that is loaded now, if it is one of the internal waveforms.
    const juce::String root = rhythmTabActive() ? "rn.t." : "tone.";
    const bool internal = savedWaveGroup == 0;
    const int current = internal ? (waveTarget == 1 ? savedWaveR : savedWaveL) : 0;
    searchOverlay->openOnWaveforms (current);
}

// While browsing waves, remember what the tone had so Esc can put it back exactly, and switch the
// patch's other tones off so the audition is the wave you are on, not the wave plus the rest of the
// patch. Everything is put back when the browser closes.
void MC909EditorComponent::beginWaveBrowse (int target)
{
    if (waveBrowseActive)
        endWaveBrowse (false);

    waveTarget = target == 1 ? 1 : 0;
    const juce::String root = rhythmTabActive() ? "rn.t." : "tone.";
    savedWaveGroup = proc.getParameterValue (ui::findParam (root + "wave_group"));
    savedWaveL     = proc.getParameterValue (ui::findParam (root + "wave_l"));
    savedWaveR     = proc.getParameterValue (ui::findParam (root + "wave_r"));
    waveBrowseActive = true;

    if (! rhythmTabActive())
    {
        const int me = proc.getSelectedTone();
        for (int t = 0; t < 4; ++t)
        {
            const auto& def = ui::findParam ("tmt.tmt" + juce::String (t + 1) + ".sw");
            savedTmtSwitch[t] = proc.getParameterValue (def);
            if (t == me)
            {
                if (savedTmtSwitch[t] == 0)
                    proc.setParameterValue (def, 1);      // the tone being browsed must be audible
            }
            else if (savedTmtSwitch[t] != 0)
                proc.setParameterValue (def, 0);
        }
    }
}

void MC909EditorComponent::endWaveBrowse (bool restoreWaves)
{
    if (! waveBrowseActive)
        return;

    waveBrowseActive = false;
    const juce::String root = rhythmTabActive() ? "rn.t." : "tone.";

    if (restoreWaves)
    {
        proc.setParameterValue (ui::findParam (root + "wave_group"), savedWaveGroup);
        proc.setParameterValue (ui::findParam (root + "wave_l"), savedWaveL);
        proc.setParameterValue (ui::findParam (root + "wave_r"), savedWaveR);
    }

    if (! rhythmTabActive())
        for (int t = 0; t < 4; ++t)
            proc.setParameterValue (ui::findParam ("tmt.tmt" + juce::String (t + 1) + ".sw"), savedTmtSwitch[t]);
}

bool MC909EditorComponent::rhythmTabActive() const
{
    return tabs.getCurrentTabName() == "Rhythm";
}

void MC909EditorComponent::flashStatus (const juce::String& text)
{
    statusFlash = text;
    statusFlashUntil = juce::Time::getMillisecondCounter() + 5000;
    statusLabel.setText (text, juce::dontSendNotification);
}

void MC909EditorComponent::setLoaded (int part, const juce::String& text)
{
    loadedText[juce::jlimit (0, 15, part)] = text;
    if (part == proc.getSelectedPart())
        loadedLabel.setText (text, juce::dontSendNotification);
}

void MC909EditorComponent::auditionSoon (int note, int delayMs)
{
    juce::Component::SafePointer<MC909EditorComponent> safe (this);
    juce::Timer::callAfterDelay (delayMs, [safe, note]
    {
        if (safe == nullptr)
            return;

        safe->proc.playTestNote (note, 100, true);
        juce::Timer::callAfterDelay (450, [safe, note]
        {
            if (safe != nullptr)
                safe->proc.playTestNote (note, 0, false);
        });
    });
}

//==============================================================================
// USER / CARD patches in the search: snd909.svd files, read with SvdFile.
juce::PropertiesFile::Options MC909EditorComponent::svdSettingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Sporecode MC-909 Editor";
    o.filenameSuffix = ".settings";
    o.folderName = "Sporecode";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

void MC909EditorComponent::rebuildSvdEntries (mc909search::Kind k)
{
    const auto& src = svdSource (k);
    std::vector<mc909search::DynamicEntry> list;
    if (src.file.isLoaded())
        for (int slot = 1; slot <= svd::kSlotCount; ++slot)
            if (src.file.name (slot) != "INIT PATCH")           // empty slots would bury every search
                list.push_back (svd::makeSearchEntry (src.file, slot, k == mc909search::Kind::userPatch ? "USER" : "CARD"));

    mc909search::setDynamicEntries (k, std::move (list));

    // Rhythm sets (kits) of the same file, listed beside the factory kits.
    std::vector<mc909search::DynamicEntry> kits;
    if (src.file.isLoaded())
        for (int slot = 1; slot <= svd::kKitSlots; ++slot)
        {
            auto d = svd::makeKitSearchEntry (src.file, slot, k == mc909search::Kind::cardPatch);
            if (! d.name.empty())
                kits.push_back (std::move (d));
        }
    mc909search::setDynamicRhythmEntries (k == mc909search::Kind::cardPatch, std::move (kits));
}

bool MC909EditorComponent::loadSvd (mc909search::Kind k, const juce::File& file, juce::String* error)
{
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb))
    {
        if (error != nullptr) *error = "could not read " + file.getFullPathName();
        return false;
    }

    std::string why;
    auto& src = svdSource (k);
    svd::File fresh;
    if (! fresh.load (static_cast<const uint8_t*> (mb.getData()), mb.getSize(), &why))
    {
        if (error != nullptr) *error = juce::String (why);
        return false;
    }

    src.file = std::move (fresh);
    src.path = file.getFullPathName();
    rebuildSvdEntries (k);
    return true;
}

void MC909EditorComponent::chooseSvd (mc909search::Kind k)
{
    juce::PropertiesFile props (svdSettingsOptions());
    juce::File start (props.getValue ("svdLastDir"));
    if (! start.isDirectory())
        start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);

    const bool user = (k == mc909search::Kind::userPatch);
    svdChooser = std::make_unique<juce::FileChooser> (user ? "Choose the USER patch file (snd909.svd)"
                                                           : "Choose the CARD patch file (snd909.svd)",
                                                     start, "*.svd");

    juce::Component::SafePointer<MC909EditorComponent> safe (this);
    svdChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [safe, k, user] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (safe == nullptr || ! f.existsAsFile())
            return;

        juce::String error;
        if (safe->loadSvd (k, f, &error))
        {
            juce::PropertiesFile props (svdSettingsOptions());
            props.setValue (user ? "svdUser" : "svdCard", f.getFullPathName());
            props.setValue ("svdLastDir", f.getParentDirectory().getFullPathName());
            props.saveIfNeeded();
            safe->flashStatus ("Loaded " + f.getFileName() + " as " + (user ? "USER" : "CARD") + " patches");
        }
        else
            safe->flashStatus ("Could not load " + f.getFileName() + ": " + error);

        safe->searchOverlay->refreshSources();
    });
}

juce::String MC909EditorComponent::svdInfo (mc909search::Kind k) const
{
    const auto& src = svdSource (k);
    if (! src.file.isLoaded())
        return {};

    int n = 0;
    for (int slot = 1; slot <= svd::kSlotCount; ++slot)
        if (src.file.name (slot) != "INIT PATCH")
            ++n;
    return juce::File (src.path).getFileName() + ", " + juce::String (n) + " patches";
}

juce::String MC909EditorComponent::searchActionText (const mc909search::Entry& e) const
{
    using mc909search::Kind;
    const int part = proc.getSelectedPart() + 1;

    switch (e.kind)
    {
        case Kind::waveform:
        {
            const auto tone = "tone " + juce::String (proc.getSelectedTone() + 1);
            if (rhythmTabActive())
                return "Load waveform " + juce::String (e.number) + " into pad "
                       + juce::MidiMessage::getMidiNoteName (59 + proc.getSelectedPad(), true, true, 4) + ", " + tone;
            return "Load waveform " + juce::String (e.number) + " into Part " + juce::String (part) + ", " + tone;
        }
        case Kind::userPatch:
        case Kind::cardPatch:
            return "Load " + juce::String (e.where) + " into Part " + juce::String (part) + " (tones, TMT, common)";
        case Kind::patch:
            return "Select " + juce::String (e.where) + " on Part " + juce::String (part);
        case Kind::rhythmKit:
            return "Select " + juce::String (e.where) + " on Part " + juce::String (part)
                   + (e.bank != 0 ? " (the unit must hold the same snd909.svd)" : "");
        case Kind::pattern:
        case Kind::patternSet:
        case Kind::rpsPattern:
        case Kind::rpsSet:
            break;      // the editor has no way to load these, so they are reference only
    }

    return "Copy the name to the clipboard";
}

juce::String MC909EditorComponent::performSearchAction (const mc909search::Entry& e, bool audition)
{
    using mc909search::Kind;
    const int part = proc.getSelectedPart();
    juce::String done;

    switch (e.kind)
    {
        case Kind::waveform:
        {
            // Internal waveform on the left channel; right off, which the unit plays on both sides.
            const juce::String root = rhythmTabActive() ? "rn.t." : "tone.";
            proc.setParameterValue (ui::findParam (root + "wave_group"), 0);
            if (waveTarget == 1)
            {
                proc.setParameterValue (ui::findParam (root + "wave_r"), e.number);      // keeps Wave L
                if (proc.getParameterValue (ui::findParam (root + "wave_l")) == 0)       // a lone R would be silent
                    proc.setParameterValue (ui::findParam (root + "wave_l"), e.number);
            }
            else
            {
                proc.setParameterValue (ui::findParam (root + "wave_l"), e.number);
                proc.setParameterValue (ui::findParam (root + "wave_r"), 0);
            }

            done = (waveTarget == 1 ? "Loaded (Wave R) " : "Loaded ") + juce::String (juce::CharPointer_UTF8 (e.name)) + " (waveform " + juce::String (e.number) + ")";
            setLoaded (part, "Now loaded:  Waveform " + juce::String (e.number).paddedLeft ('0', 3) + "  "
                                 + juce::String (juce::CharPointer_UTF8 (e.name))
                                 + (rhythmTabActive() ? "  (pad " + juce::String (proc.getSelectedPad() + 1) + ")"
                                                      : "  (tone " + juce::String (proc.getSelectedTone() + 1) + ")"));
            if (audition)
                auditionSoon (rhythmTabActive() ? 59 + proc.getSelectedPad() : 60, 120);
            break;
        }

        case Kind::patch:
        case Kind::rhythmKit:
        {
            // Preset patches: MSB 81, LSB 64-70 (banks A-G). Rhythm sets: MSB 82, LSB 64 = preset,
            // 0 = USER, 32 = CARD (e.bank 1 / 2 for kits that came from a loaded snd909.svd).
            const bool kit = (e.kind == Kind::rhythmKit);
            const int lsb = kit ? (e.bank == 1 ? 0 : e.bank == 2 ? 32 : 64) : 64 + e.bank;
            proc.selectBankProgram (part, kit ? 82 : 81, lsb, e.number - 1);
            if (kit && kitPanel != nullptr)
                kitPanel->newKitLoaded();       // RESET must not go back to the previous kit's values

            // The edit buffer just changed under us; read it back once the unit has switched.
            juce::Component::SafePointer<MC909EditorComponent> safe (this);
            juce::Timer::callAfterDelay (350, [safe]
            {
                if (safe != nullptr)
                    safe->proc.requestAll();
            });

            done = "Selected " + juce::String (juce::CharPointer_UTF8 (e.name)) + " on Part " + juce::String (part + 1);
            setLoaded (part, "Now loaded:  " + juce::String (e.where) + "  " + juce::String (juce::CharPointer_UTF8 (e.name)));
            if (audition)
                auditionSoon (60, 600);
            break;
        }

        case Kind::userPatch:
        case Kind::cardPatch:
        {
            const auto& src = svdSource (e.kind);
            if (! src.file.isLoaded())
            {
                done = "No patch file loaded";
                break;
            }

            proc.loadPatchFromSvd (src.file.blocks (e.number));
            done = "Loaded " + juce::String (juce::CharPointer_UTF8 (e.name)) + " (" + juce::String (e.where) + ") into Part " + juce::String (part + 1);
            setLoaded (part, "Now loaded:  " + juce::String (e.where) + "  " + juce::String (juce::CharPointer_UTF8 (e.name)));
            if (audition)
                auditionSoon (60, 400);
            break;
        }

        case Kind::pattern:
        case Kind::patternSet:
        case Kind::rpsPattern:
        case Kind::rpsSet:
            juce::SystemClipboard::copyTextToClipboard (juce::String (juce::CharPointer_UTF8 (e.name)));
            done = "Copied \"" + juce::String (juce::CharPointer_UTF8 (e.name)) + "\"";
            break;
    }

    flashStatus (done);
    return done;
}

//==============================================================================
void MC909EditorComponent::handleNoteOn (juce::MidiKeyboardState*, int, int note, float velocity)
{
    if (applyingExternalKeys)
        return;

    proc.playTestNote (note, juce::jlimit (1, 127, (int) (velocity * 127.0f)), true);
}

void MC909EditorComponent::handleNoteOff (juce::MidiKeyboardState*, int, int note, float)
{
    if (applyingExternalKeys)
        return;

    proc.playTestNote (note, 0, false);
}

void MC909EditorComponent::refreshDeviceLists()
{
    midiOutBox.clear (juce::dontSendNotification);
    midiInBox.clear (juce::dontSendNotification);

    const auto outs = proc.midi().availableOutputs();
    for (int i = 0; i < outs.size(); ++i)
        midiOutBox.addItem (outs[i].name, i + 1);

    const auto ins = proc.midi().availableInputs();
    for (int i = 0; i < ins.size(); ++i)
        midiInBox.addItem (ins[i].name, i + 1);

    midiOutBox.setTextWhenNothingSelected ("MIDI Out");
    midiInBox.setTextWhenNothingSelected ("MIDI In");

    for (int i = 0; i < outs.size(); ++i)
        if (outs[i].identifier == proc.midi().currentOutputId())
            midiOutBox.setSelectedId (i + 1, juce::dontSendNotification);

    for (int i = 0; i < ins.size(); ++i)
        if (ins[i].identifier == proc.midi().currentInputId())
            midiInBox.setSelectedId (i + 1, juce::dontSendNotification);
}

void MC909EditorComponent::modelChanged()
{
    needsRefresh = true;
}

void MC909EditorComponent::deviceDetected (const juce::String&)
{
    deviceSeen = true;
}

void MC909EditorComponent::syncKeys()
{
    // Show the notes playing on the selected part's MIDI channel. Changing the shown
    // state must not send test notes back to the unit, hence the guard.
    const int part = proc.getSelectedPart();
    const juce::ScopedValueSetter<bool> guard (applyingExternalKeys, true);

    if (part != shownKeysChannel)
    {
        for (int n = 0; n < 128; ++n)
            if (shownKeys[n])
            {
                keyboardState.noteOff (1, n, 0.0f);
                shownKeys[n] = false;
            }
        shownKeysChannel = part;
    }

    for (int n = 0; n < 128; ++n)
    {
        const bool want = (proc.takeNoteState (part, n, MC909EditorProcessor::strikeKeyboard) & (1 | MC909EditorProcessor::strikeKeyboard)) != 0;

        if (want && ! shownKeys[n])
        {
            keyboardState.noteOn (1, n, 0.8f);
            shownKeys[n] = true;
        }
        else if (! want && shownKeys[n])
        {
            keyboardState.noteOff (1, n, 0.0f);
            shownKeys[n] = false;
        }
    }
}

void MC909EditorComponent::timerCallback()
{
    syncKeys();

    if (needsRefresh)
    {
        needsRefresh = false;
        refreshAll();
    }

    auto& hub = proc.midi();
    const int pending = hub.pendingCount();
    const bool portsOk = hub.isConnected() && hub.isInputOpen();

    juce::String text;
    if (statusFlash.isNotEmpty() && juce::Time::getMillisecondCounter() < statusFlashUntil)
        text = statusFlash;
    else if (pending > 0)
        text = "Sending... " + juce::String (pending);
    else
        text << (deviceSeen ? "909 found  " : "")
             << "Out " << (hub.isConnected() ? "ok" : "CLOSED")
             << "  In " << (hub.isInputOpen() ? "ok" : "CLOSED")
             << "  RX " << hub.rxSysExCount()
             << " (" << proc.rxStored() << " stored)";

    const auto colour = portsOk ? ui::col::textDim : juce::Colour (0xffff6f6f);
    if (statusLabel.findColour (juce::Label::textColourId) != colour)
        statusLabel.setColour (juce::Label::textColourId, colour);

    if (statusLabel.getText() != text)
        statusLabel.setText (text, juce::dontSendNotification);
}

void MC909EditorComponent::updateChannelLabel()
{
    const juce::String part (proc.getSelectedPart() + 1);

    // Remapping must never be silent: when To part is on, every note from the host arrives on the selected
    // part whatever channel it was sent on, so say so in the warning colour.
    const bool remap = proc.getThruToPart();
    channelLabel.setColour (juce::Label::textColourId, remap ? juce::Colour (0xffff6bc4) : ui::col::textDim);
    channelLabel.setText (remap ? "REMAPPING ALL HOST MIDI TO PART " + part + " (To part is on)"
                                : "On-screen keys play on MIDI Ch. " + part + "  (Part " + part + ")",
                          juce::dontSendNotification);
}

void MC909EditorComponent::refreshAll()
{
    updateChannelLabel();
    if (macroBar != nullptr) macroBar->refresh();
    for (auto* p : pages)
        p->refresh();

    for (auto* p : panels)
        p->refresh();

    if (kitPanel != nullptr && kitPanel->isOpen())
        kitPanel->refresh();

    if (! patchNameEditor.hasKeyboardFocus (true))
        patchNameEditor.setText (proc.getPatchName(), juce::dontSendNotification);

    loadedLabel.setText (loadedText[juce::jlimit (0, 15, proc.getSelectedPart())], juce::dontSendNotification);

    partBox.setSelectedId (proc.getSelectedPart() + 1, juce::dontSendNotification);

    for (int i = 0; i < 4; ++i)
        toneButtons[i].setToggleState (i == proc.getSelectedTone(), juce::dontSendNotification);

    updateAccent();
}

void MC909EditorComponent::updateAccent()
{
    const auto c = ui::toneColour (proc.getSelectedTone());
    setColour (ui::accentColourId, c);
    keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, c.withAlpha (0.55f));
    repaint();
}

#ifdef MC909_UI_DEMO
void MC909EditorComponent::seedDemo()
{
    auto set = [this] (const char* id, int raw) { proc.setParameterValue (ui::findParam (id), raw, false); };

    set ("tone.level", 112);  set ("tone.coarse", 64);  set ("tone.fine", 64);
    set ("tone.rnd_pitch", 4); set ("tone.pan", 64);    set ("tone.pan_kf", 64);
    set ("tone.pitch_kf", 74); set ("tone.rnd_pan", 8); set ("tone.alt_pan", 70);

    set ("tone.wave_group", 3); set ("tone.wave_gain", 1);
    set ("tone.wave_gid", 12); set ("tone.wave_l", 1234); set ("tone.wave_r", 1235);
    set ("tone.fxm_sw", 1);    set ("tone.fxm_color", 2); set ("tone.fxm_depth", 6);

    set ("tone.tvf_type", 1);  set ("tone.tvf_cutoff", 82); set ("tone.tvf_reso", 74);
    set ("tone.tvf_cut_kf", 70); set ("tone.tvf_cut_vsens", 70); set ("tone.tvf_reso_vs", 60);
    set ("tone.tvf_env_depth", 92); set ("tone.tvf_env_vsens", 70);
    set ("tone.tvf_t1_vs", 64); set ("tone.tvf_t4_vs", 60); set ("tone.tvf_t_kf", 66);

    const int pT[4] { 18, 40, 60, 44 }, pL[5] { 64, 92, 64, 40, 64 };
    const int fT[4] { 10, 46, 70, 52 }, fL[5] { 20, 118, 70, 55, 8 };
    const int aT[4] { 6, 32, 64, 56 },  aL[3] { 127, 104, 88 };

    for (int i = 0; i < 4; ++i)
    {
        set (("tone.penv_t" + juce::String (i + 1)).toRawUTF8(), pT[i]);
        set (("tone.tvf_t"  + juce::String (i + 1)).toRawUTF8(), fT[i]);
        set (("tone.tva_t"  + juce::String (i + 1)).toRawUTF8(), aT[i]);
    }
    for (int i = 0; i < 5; ++i)
    {
        set (("tone.penv_l" + juce::String (i)).toRawUTF8(), pL[i]);
        set (("tone.tvf_l"  + juce::String (i)).toRawUTF8(), fL[i]);
    }
    for (int i = 0; i < 3; ++i)
        set (("tone.tva_l" + juce::String (i + 1)).toRawUTF8(), aL[i]);

    set ("tone.penv_depth", 70); set ("tone.penv_vsens", 64);
    set ("tone.tva_vsens", 70);  set ("tone.tva_t1_vs", 64); set ("tone.tva_t4_vs", 60);

    set ("tone.lfo1.rate", 62);  set ("tone.lfo1.delay", 26); set ("tone.lfo1.fade_time", 54);
    set ("tone.lfo1.pitch_dep", 74); set ("tone.lfo1.tvf_dep", 88); set ("tone.lfo1.tva_dep", 64);
    set ("tone.lfo1.pan_dep", 64);  set ("tone.lfo1.offset", 2);
    set ("tone.lfo2.rate", 30);  set ("tone.lfo2.delay", 0);  set ("tone.lfo2.fade_time", 20);
    set ("tone.lfo2.pitch_dep", 64); set ("tone.lfo2.tvf_dep", 64); set ("tone.lfo2.tva_dep", 70);
    set ("tone.lfo2.pan_dep", 80);  set ("tone.lfo2.offset", 2);

    set ("tone.dry_send", 127); set ("tone.rev_send", 34); set ("tone.rx_bender", 1);
    set ("tone.rx_expr", 1);    set ("tone.rx_hold", 1);   set ("tone.bias_level", 64);

    // Lets the screenshot script open any tab / tone.
    tabs.setCurrentTabIndex (juce::SystemStats::getEnvironmentVariable ("MC909_TAB", "0").getIntValue());
    if (juce::SystemStats::getEnvironmentVariable ("MC909_TEACH", "0").getIntValue() != 0)
    {
        proc.assignMacro (0, &ui::findParam ("rn.tvf_cutoff"));
        proc.assignMacro (1, &ui::findParam ("rn.tvf_reso"));
        proc.assignMacro (2, &ui::findParam ("rn.pan"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
        macroBar->assignArmed (ui::findParam ("rn.fine"));
    }
    if (juce::SystemStats::getEnvironmentVariable ("MC909_FX", "").isNotEmpty())
    {
        set ("mfx1.type", 6);  set ("mfx2.type", 41);  set ("rev.type", 2);
        set ("mfx1.p3", 32768 + 70); set ("mfx1.p5", 32768 + 6); set ("mfx1.p11", 32768 + 127);
        set ("fx.mfx1_sw", 1); set ("fx.rev_sw", 1);
    }
    if (auto hid = juce::SystemStats::getEnvironmentVariable ("MC909_HELP", ""); hid.isNotEmpty())
    {
        macroBar->setHelp (true);
        if (hid != "none")
        {
            const auto& d = ui::findParam (hid.toRawUTF8());
            helpOverlay->demoHover (d.name, help::rangeLine (d), help::describe (d), { 400, 120 });
        }
    }
    proc.setSelectedTone (juce::SystemStats::getEnvironmentVariable ("MC909_TONE", "0").getIntValue());
}
#endif

void MC909EditorComponent::paint (juce::Graphics& g)
{
    g.fillAll (ui::col::bg);
}

void MC909EditorComponent::zoomBy (float factor)
{
    const int w = juce::jlimit ((int) (kBaseW * 0.7), (int) (kBaseW * 2.0), (int) std::round (getWidth() * factor));
    setSize (w, (int) std::round (w * (double) kBaseH / (double) kBaseW));
}

void MC909EditorComponent::paintContent (juce::Graphics& g)
{
    // Wordmark
    const auto accent = findColour (ui::accentColourId, true);
    g.setColour (accent);
    g.fillRoundedRectangle (10.0f, 12.0f, 4.0f, 22.0f, 2.0f);

    g.setColour (ui::col::text);
    g.setFont (ui::font (20.0f, true).withExtraKerningFactor (0.04f));
    g.drawText ("MC-909", 22, 8, 100, 30, juce::Justification::centredLeft);

    g.setColour (ui::col::textDim);
    g.setFont (ui::font (11.0f, true).withExtraKerningFactor (0.2f));
    g.drawText ("EDITOR", 124, 8, 70, 30, juce::Justification::centredLeft);
}

void MC909EditorComponent::resized()
{
    // Everything is laid out on a fixed virtual canvas and scaled to the window, so text and controls grow together.
    const float s = juce::jmin ((float) getWidth() / (float) kBaseW, (float) getHeight() / (float) kBaseH);
    content.setBounds (0, 0, kBaseW, kBaseH);
    content.setTransform (juce::AffineTransform::scale (s).translated ((getWidth()  - kBaseW * s) * 0.5f,
                                                                      (getHeight() - kBaseH * s) * 0.5f));

    auto r = juce::Rectangle<int> (0, 0, kBaseW, kBaseH).reduced (10, 8);

    auto top = r.removeFromTop (30);
    top.removeFromLeft (200);
    midiOutBox.setBounds  (top.removeFromLeft (166).reduced (2, 2));
    midiInBox.setBounds   (top.removeFromLeft (166).reduced (2, 2));
    deviceIdBox.setBounds (top.removeFromLeft (96).reduced (2, 2));
    detectButton.setBounds (top.removeFromLeft (76).reduced (2, 2));

    auto patch = top.removeFromRight (250);
    statusLabel.setBounds (top.reduced (6, 2));
    patchNameLabel.setBounds (patch.removeFromLeft (44).reduced (2, 2));
    patchNameEditor.setBounds (patch.reduced (2, 2));

    r.removeFromTop (6);
    auto second = r.removeFromTop (34);
    partBox.setBounds (second.removeFromLeft (100).reduced (2, 3));
    second.removeFromLeft (10);

    for (auto& b : toneButtons)
    {
        b.setBounds (second.removeFromLeft (88).reduced (2, 2));
        second.removeFromLeft (2);
    }

    second.removeFromLeft (6);
    searchButton.setBounds (second.removeFromLeft (92).reduced (2, 3));

    auto sendArea = second.removeFromRight (260);
    getButton.setBounds  (sendArea.removeFromLeft (126).reduced (2, 3));
    sendButton.setBounds (sendArea.removeFromLeft (126).reduced (2, 3));

    // Right-aligned "AUTOMATE 1 2 3 4" group, just left of Get/Send.
    second.removeFromRight (14);
    auto leds = second.removeFromRight (40 * 4);
    for (auto& b : toneMaskButtons)
        b.setBounds (leds.removeFromLeft (40).reduced (0, 5));
    automateLabel.setBounds (second.removeFromRight (90).reduced (0, 6));

    r.removeFromTop (6);
    keyboard.setBounds (r.removeFromBottom (68).reduced (0, 2));

    // C1..C7 is 43 white keys. Stretch them to exactly the width of the editor.
    keyboard.setKeyWidth ((float) keyboard.getWidth() / 43.0f);
    keyboard.setLowestVisibleKey (24);
    {
        auto row = r.removeFromBottom (18);
        zoomOutButton.setBounds (row.removeFromLeft (30).reduced (1, 0));
        zoomInButton.setBounds (row.removeFromLeft (30).reduced (1, 0));
        thruButton.setBounds (row.removeFromRight (110));
        followButton.setBounds (row.removeFromRight (110));
        toPartButton.setBounds (row.removeFromRight (90));
        learnButton.setBounds (row.removeFromRight (104).reduced (2, 0));
        loadedLabel.setBounds (row.removeFromLeft (480).reduced (8, 0));
        channelLabel.setBounds (row);
    }
    macroBar->setBounds (r.removeFromBottom (42));
    tabs.setBounds (r);
    teachOverlay->setBounds (r.withTrimmedTop (32));
    helpOverlay->setBounds (r.withTrimmedTop (32));
    learnOverlay->setBounds (juce::Rectangle<int> (panellearn::Overlay::kWidth, panellearn::Overlay::kHeight).withCentre (r.getCentre()));
    kitPanel->setBounds (0, 0, kBaseW, kBaseH);
    searchOverlay->setBounds (0, 0, kBaseW, kBaseH);
}

//==============================================================================
void MacroBar::Cell::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    const auto* d = owner->proc.getMacroDef (slot);
    const bool isArmed = owner->isTeaching() && owner->armedSlot() == slot;
    const auto accent = findColour (ui::accentColourId, true);

    g.setColour (isArmed ? accent.withAlpha (0.25f) : ui::col::card);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (isArmed ? accent : ui::col::cardEdge);
    g.drawRoundedRectangle (r, 5.0f, isArmed ? 2.0f : 1.0f);

    auto t = getLocalBounds().reduced (8, 3);
    t.removeFromRight (34);
    g.setColour (accent);
    g.setFont (ui::font (11.0f, true));
    g.drawText (juce::String (slot + 1), t.removeFromLeft (14), juce::Justification::centredLeft);
    g.setColour (d != nullptr ? ui::col::text : ui::col::textDim);
    g.setFont (ui::font (12.0f, d != nullptr));
    g.drawFittedText (d != nullptr ? d->name : (isArmed ? juce::String ("click a control...") : juce::String ("-")),
                      t, juce::Justification::centredLeft, 1);
}

void MacroBar::Cell::mouseDown (const juce::MouseEvent&)
{
    if (owner->isTeaching())
        owner->setArmed (slot);
}

void MacroBar::Cell::mouseDoubleClick (const juce::MouseEvent&)
{
    owner->proc.assignMacro (slot, nullptr);
}

MacroBar::MacroBar (MC909EditorProcessor& p, std::function<void()> onChanged)
    : proc (p), changed (std::move (onChanged))
{
    teachButton.setClickingTogglesState (true);
    teachButton.setTooltip ("Pick a knob, then click any control to assign it. In Live: Configure mode, click the plugin's Knob, turn the MPK knob.");
    helpButton.setClickingTogglesState (true);
    helpButton.setTooltip ("Hover over any control to read what it does");
    helpButton.onClick = [this]
    {
        if (isHelping())
            stopTeaching();
        if (onHelp) onHelp();
        changed();
    };
    teachButton.onClick = [this]
    {
        if (isTeaching() && isHelping())
        {
            helpButton.setToggleState (false, juce::dontSendNotification);
            if (onHelp) onHelp();
        }
        armed = 0;
        refresh();
        changed();
    };
    clearButton.onClick = [this]
    {
        for (int i = 0; i < MC909EditorProcessor::numMacros; ++i)
            proc.assignMacro (i, nullptr);
    };
    addAndMakeVisible (teachButton);
    addAndMakeVisible (clearButton);
    addAndMakeVisible (helpButton);

    hint.setFont (ui::font (11.0f));
    hint.setColour (juce::Label::textColourId, ui::col::textDim);
    addAndMakeVisible (hint);

    for (int i = 0; i < 8; ++i)
    {
        cells[i].owner = this;
        cells[i].slot = i;
        cells[i].knob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        cells[i].knob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        cells[i].knob.setTooltip ("Knob " + juce::String (i + 1) + ": the one to MIDI-map in Live");
        if (auto* prm = proc.getMacroParameter (i))
            cells[i].attach = std::make_unique<juce::SliderParameterAttachment> (*prm, cells[i].knob);
        cells[i].addAndMakeVisible (cells[i].knob);
        addAndMakeVisible (cells[i]);
    }
    refresh();
}

void MacroBar::resized()
{
    auto r = getLocalBounds().reduced (0, 3);
    helpButton.setBounds (r.removeFromLeft (64).reduced (2, 3));
    teachButton.setBounds (r.removeFromLeft (110).reduced (2, 3));
    clearButton.setBounds (r.removeFromRight (80).reduced (2, 3));
    auto h = r.removeFromRight (0);
    juce::ignoreUnused (h);
    const int w = r.getWidth() / 8;
    for (auto& c : cells)
        c.setBounds (r.removeFromLeft (w));
}

void MacroBar::paint (juce::Graphics&) {}

void MacroBar::setArmed (int slot)
{
    armed = juce::jlimit (0, 7, slot);
    refresh();
}

void MacroBar::stopHelping()
{
    helpButton.setToggleState (false, juce::dontSendNotification);
}

void MacroBar::stopTeaching()
{
    teachButton.setToggleState (false, juce::dontSendNotification);
    refresh();
}

void MacroBar::assignArmed (const mc909::ParamDef& d)
{
    proc.assignMacro (armed, &d);
    armed = (armed + 1) % 8;
    refresh();
}

void MacroBar::refresh()
{
    teachButton.setButtonText (isTeaching() ? "Done teaching" : "Teach knobs");
    for (auto& c : cells)
        c.repaint();
}

//==============================================================================
void TeachOverlay::paint (juce::Graphics& g)
{
    const auto accent = findColour (ui::accentColourId, true);
    g.fillAll (juce::Colours::black.withAlpha (0.18f));
    g.setColour (accent.withAlpha (0.7f));
    g.drawRect (getLocalBounds(), 2);

    if (hover != nullptr)
    {
        g.setFont (ui::font (13.0f, true));
        const auto txt = "Assign: " + hover->name;
        const int w = g.getCurrentFont().getStringWidth (txt) + 16;
        auto box = juce::Rectangle<int> (w, 22).withCentre (pos.translated (0, -26));
        box = box.constrainedWithin (getLocalBounds());
        g.setColour (accent);
        g.fillRoundedRectangle (box.toFloat(), 4.0f);
        g.setColour (juce::Colours::black);
        g.drawText (txt, box, juce::Justification::centred);
    }
}

void TeachOverlay::mouseMove (const juce::MouseEvent& e)
{
    pos = e.getPosition();
    hover = pickFn (pos);
    repaint();
}

void TeachOverlay::mouseDown (const juce::MouseEvent& e)
{
    if (auto* d = pickFn (e.getPosition()))
        assignFn (*d);
    repaint();
}

const ParamDef* MC909EditorComponent::pickAt (juce::Point<int> inOverlay, juce::Component* overlay)
{
    auto* content = tabs.getCurrentContentComponent();
    if (content == nullptr)
        return nullptr;

    const auto pt = content->getLocalPoint (overlay != nullptr ? overlay : teachOverlay.get(), inOverlay);
    auto* hit = content->getComponentAt (pt);

    for (auto* c = hit; c != nullptr && c != content->getParentComponent(); c = c->getParentComponent())
    {
        if (auto* pc = dynamic_cast<ui::ParamControl*> (c))
            return pc->teachDef (pc->getLocalPoint (content, pt));
        if (auto* row = dynamic_cast<ParamRow*> (c))
            return &row->definition();
    }
    return nullptr;
}

bool MC909EditorComponent::helpAt (juce::Point<int> inOverlay, juce::String& title, juce::String& range, juce::String& body)
{
    auto* content = tabs.getCurrentContentComponent();
    if (content == nullptr)
        return false;

    const auto pt = content->getLocalPoint (helpOverlay.get(), inOverlay);
    auto* hit = content->getComponentAt (pt);

    for (auto* c = hit; c != nullptr && c != content->getParentComponent(); c = c->getParentComponent())
    {
        if (auto* pc = dynamic_cast<ui::ParamControl*> (c))
        {
            if (auto text = pc->customHelp (title, range); text.isNotEmpty())
            {
                body = text;
                return true;
            }

            if (auto* d = pc->teachDef (pc->getLocalPoint (content, pt)))
            {
                title = d->name; range = help::rangeLine (*d); body = help::describe (*d);
                return true;
            }
            return false;
        }
        if (auto* row = dynamic_cast<ParamRow*> (c))
        {
            const auto& d = row->definition();
            title = d.name; range = help::rangeLine (d); body = help::describe (d);
            return true;
        }
    }
    return false;
}

void MC909EditorComponent::helpModeChanged()
{
    const bool on = macroBar->isHelping();
    if (on)
    {
        teachOverlay->setVisible (false);
        helpOverlay->setVisible (true);
        helpOverlay->toFront (false);
    }
    else
        helpOverlay->setVisible (false);
    resized();
}

void MC909EditorComponent::teachModeChanged()
{
    if (macroBar->isTeaching())
    {
        macroBar->stopHelping();
        helpOverlay->setVisible (false);
    }
    const bool on = macroBar->isTeaching();
    teachOverlay->setVisible (on);
    if (on)
        teachOverlay->toFront (false);
    resized();
}

//==============================================================================
void HelpOverlay::paint (juce::Graphics& g)
{
    const auto accent = findColour (ui::accentColourId, true);
    g.setColour (accent.withAlpha (0.45f));
    g.drawRect (getLocalBounds(), 2);

    juce::String t = title, r = range, b = body;
    if (! found)
    {
        t = "Help mode";
        r = {};
        b = "Hover over any control to see what it does and which values it takes. Nothing is changed while Help is on. Click Help again to leave.";
    }

    const int w = juce::jmin (getWidth() - 24, 620);
    const int h = r.isNotEmpty() ? 104 : 88;
    const bool top = pos.y > getHeight() / 2;
    auto tile = juce::Rectangle<int> (12, top ? 12 : getHeight() - h - 12, w, h);

    g.setColour (ui::col::card);
    g.fillRoundedRectangle (tile.toFloat(), 8.0f);
    g.setColour (accent);
    g.drawRoundedRectangle (tile.toFloat().reduced (0.5f), 8.0f, 1.5f);

    auto in = tile.reduced (14, 10);
    g.setColour (accent);
    g.setFont (ui::font (14.0f, true));
    g.drawText (t, in.removeFromTop (20), juce::Justification::centredLeft, true);

    if (r.isNotEmpty())
    {
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (11.0f));
        g.drawFittedText (r, in.removeFromTop (16), juce::Justification::centredLeft, 1);
    }

    g.setColour (ui::col::text);
    g.setFont (ui::font (12.5f));
    g.drawFittedText (b, in, juce::Justification::topLeft, 4, 1.0f);
}
