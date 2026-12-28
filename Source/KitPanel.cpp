#include "KitPanel.h"
#include "UiKit.h"
#include "SearchIndex.h"
#include "SvdKit.h"
#include <cmath>

namespace
{
    const mc909::ParamDef& def (const char* id) { return ui::findParam (id); }

    juce::String keyName (int pad)
    {
        return juce::MidiMessage::getMidiNoteName (59 + pad, true, true, 4);
    }

    juce::String waveText (MC909EditorProcessor& proc, int pad)
    {
        if (proc.getPadValue (pad, def ("rn.t.wave_group")) != 0)
            return "Card / expansion wave";

        const int n = proc.getPadValue (pad, def ("rn.t.wave_l"));
        const char* s = mc909search::waveformName (n);
        return s != nullptr ? juce::String (juce::CharPointer_UTF8 (s)) : juce::String ("wave ") + juce::String (n);
    }
}

//==============================================================================
/** A dial with a caption, not bound to one ParamDef: the strip decides what it reads and writes. */
class KitPanel::Knob : public juce::Component, public juce::SettableTooltipClient, private juce::Slider::Listener
{
public:
    Knob (const juce::String& caption, double lo, double hi, double home, juce::Colour ring)
    {
        slider.setColour (ui::accentColourId, ring);
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 56, 15);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setRange (lo, hi, 1.0);
        slider.setMouseDragSensitivity (220);
        slider.setNumDecimalPlacesToDisplay (0);
        slider.setDoubleClickReturnValue (true, home);
        slider.addListener (this);
        addAndMakeVisible (slider);

        label.setText (caption, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centred);
        label.setFont (ui::font (11.0f));
        label.setColour (juce::Label::textColourId, ui::col::textDim);
        label.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (label);
    }

    void setFormatter (std::function<juce::String (int)> f)
    {
        slider.textFromValueFunction = [f] (double v) { return f ((int) std::lround (v)); };
        slider.updateText();
    }

    /** Where double-click sends the knob: the drum's own value, not a fixed default. */
    void setHome (int v) { slider.setDoubleClickReturnValue (true, v); }

    void setValue (int v)
    {
        const juce::ScopedValueSetter<bool> guard (updating, true);
        slider.setValue (v, juce::dontSendNotification);
        slider.updateText();
    }

    std::function<void (int)> onChange;

    void resized() override
    {
        auto r = getLocalBounds();
        label.setBounds (r.removeFromBottom (14));
        slider.setBounds (r);
    }

private:
    void sliderValueChanged (juce::Slider*) override
    {
        if (! updating && onChange)
            onChange ((int) std::lround (slider.getValue()));
    }

    juce::Slider slider;
    juce::Label  label;
    bool updating = false;
};

//==============================================================================
/** A button that reports press and release: the audition plays for as long as it is held. */
class KitPanel::HoldButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<void (bool)> onHold;

    /** 0 = idle, 1 = fully lit (the drum is sounding); the glow fades as the value falls. */
    void setFlash (float f)
    {
        if (std::abs (f - flash) < 0.02f && (f > 0.0f) == (flash > 0.0f))
            return;
        flash = f;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        juce::TextButton::paintButton (g, highlighted, down);
        if (flash <= 0.0f)
            return;

        const auto r = getLocalBounds().toFloat().reduced (1.5f);
        g.setColour (juce::Colour (0xff6bffb8).withAlpha (0.92f * flash));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (juce::Colour (0xff04140c).withAlpha (flash));
        g.setFont (ui::font (12.5f, true));
        g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
    }

private:
    void buttonStateChanged() override
    {
        const bool d = isDown();
        if (d != wasDown)
        {
            wasDown = d;
            if (onHold) onHold (d);
        }
    }
    bool wasDown = false;
    float flash = 0.0f;
};

//==============================================================================
class KitPanel::Strip : public juce::Component, private juce::TextEditor::Listener
{
public:
    Strip (MC909EditorProcessor& p, int padIndex, std::function<void (int)> browse)
        : proc (p), pad (padIndex),
          tune  ("Tune",  -36, 36,  0,   juce::Colour (0xffff9a3c)),    // orange
          decay ("Decay",   0, 127, 127, juce::Colour (0xffffe14d)),    // yellow
          level ("Level",   0, 127, 127, juce::Colour (0xff4dff9f)),    // green
          pan   ("Pan",   -64, 63,  0,   juce::Colour (0xffff62d4)),    // fuchsia
          tone  ("Tone",    0, 127, 127, juce::Colour (0xff4fcfff))     // sky blue
    {
        keyLabel.setText (juce::String (pad + 1) + "   " + keyName (pad), juce::dontSendNotification);
        keyLabel.setFont (ui::font (12.5f, true));
        keyLabel.setColour (juce::Label::textColourId, ui::col::text);
        addAndMakeVisible (keyLabel);

        nameEditor.setFont (ui::font (12.0f));
        nameEditor.setInputRestrictions (12);
        nameEditor.setColour (juce::TextEditor::backgroundColourId, ui::col::well);
        nameEditor.setColour (juce::TextEditor::textColourId, ui::col::text);
        nameEditor.setColour (juce::TextEditor::outlineColourId, ui::col::cardEdge);
        nameEditor.setTooltip ("Name of this drum (up to 12 characters, as shown on the unit)");
        nameEditor.addListener (this);
        addAndMakeVisible (nameEditor);

        play.setTooltip ("Hold to hear this drum on the unit. Lights whenever the drum plays, from any source");
        play.onHold = [this] (bool down)
        {
            proc.playTestNote (59 + pad, 110, down);
            proc.noteSeen (proc.getSelectedPart(), 59 + pad, down);   // so the button lights like every other source
        };
        addAndMakeVisible (play);

        waveButton.setTooltip ("Click to browse all waveforms; Up / Down audition them, Enter keeps one, Esc goes back");
        waveButton.onClick = [this, browse] { browse (pad); };
        addAndMakeVisible (waveButton);

        for (auto* k : { &tune, &decay, &level, &pan, &tone })
            addAndMakeVisible (k);

        const auto signed_ = [] (int v) { return (v > 0 ? "+" : "") + juce::String (v); };
        tune.setFormatter (signed_);
        pan.setFormatter (signed_);
        decay.setFormatter ([] (int v) { return v >= 127 ? juce::String ("Off") : juce::String (v); });
        tune.setTooltip ("Pitch in semitones from the drum's normal pitch");
        decay.setTooltip ("Shortens the drum: lower = shorter. Off leaves the drum's own envelope as it is");
        level.setTooltip ("Drum level");
        pan.setTooltip ("Stereo position");
        tone.setTooltip ("Brightness (filter cutoff). Turning it switches the filter on if it was off");

        tune.onChange  = [this] (int v) { remember(); proc.setPadValue (pad, def ("rn.coarse"), 60 + v); };
        level.onChange = [this] (int v) { remember(); proc.setPadValue (pad, def ("rn.level"), v); };
        pan.onChange   = [this] (int v) { remember(); proc.setPadValue (pad, def ("rn.pan"), 64 + v); };
        tone.onChange  = [this] (int v)
        {
            remember();
            if (proc.getPadValue (pad, def ("rn.tvf_type")) == 0)
                proc.setPadValue (pad, def ("rn.tvf_type"), 1);     // LPF
            proc.setPadValue (pad, def ("rn.tvf_cutoff"), v);
        };
        decay.onChange = [this] (int v) { remember(); setDecay (v); };

        resetButton.setTooltip ("Put all five knobs back to how this drum was when the kit was read. "
                                "Double-click a single knob to reset just that one");
        resetButton.onClick = [this] { resetAll(); };
        addAndMakeVisible (resetButton);
    }

    /** The kit was read again or a different kit was selected: what the drum "was" is no longer known. */
    void forgetDecay()
    {
        decayOn = false;
        touched = false;
    }

    /** Before the first knob move the drum's current values ARE its originals; after it they are frozen. */
    void captureOriginal()
    {
        if (touched)
            return;
        orig.coarse = proc.getPadValue (pad, def ("rn.coarse"));
        orig.level  = proc.getPadValue (pad, def ("rn.level"));
        orig.pan    = proc.getPadValue (pad, def ("rn.pan"));
        orig.type   = proc.getPadValue (pad, def ("rn.tvf_type"));
        orig.cutoff = proc.getPadValue (pad, def ("rn.tvf_cutoff"));
        tune.setHome (juce::jlimit (-36, 36, orig.coarse - 60));
        level.setHome (orig.level);
        pan.setHome (orig.pan - 64);
        tone.setHome (orig.cutoff);
        decay.setHome (127);                  // Off = the drum's own envelope
    }

    void resetAll()
    {
        if (! touched)
            return;
        setDecay (127);
        proc.setPadValue (pad, def ("rn.coarse"), orig.coarse);
        proc.setPadValue (pad, def ("rn.level"),  orig.level);
        proc.setPadValue (pad, def ("rn.pan"),    orig.pan);
        proc.setPadValue (pad, def ("rn.tvf_type"),   orig.type);
        proc.setPadValue (pad, def ("rn.tvf_cutoff"), orig.cutoff);
        refresh();
    }

    /** Called ~30 times a second: light the PLAY button while this drum's key is held, and let it fade after. */
    void pulse()
    {
        const auto s = proc.takeNoteState (proc.getSelectedPart(), 59 + pad, MC909EditorProcessor::strikeKit);
        if ((s & (1 | MC909EditorProcessor::strikeKit)) != 0)
            flashLevel = 1.0f;
        else
            flashLevel = juce::jmax (0.0f, flashLevel - 0.1f);

        play.setFlash (flashLevel);
    }

    void refresh()
    {
        captureOriginal();
        if (! nameEditor.hasKeyboardFocus (true))
            nameEditor.setText (proc.getPadName (pad), juce::dontSendNotification);

        waveButton.setButtonText (waveText (proc, pad));
        tune.setValue (juce::jlimit (-36, 36, proc.getPadValue (pad, def ("rn.coarse")) - 60));
        level.setValue (proc.getPadValue (pad, def ("rn.level")));
        pan.setValue (proc.getPadValue (pad, def ("rn.pan")) - 64);
        tone.setValue (proc.getPadValue (pad, def ("rn.tvf_cutoff")));
        decay.setValue (decayOn ? proc.getPadValue (pad, def ("rn.tva_t2")) : 127);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 6);

        auto top = r.removeFromTop (24);
        keyLabel.setBounds (top.removeFromLeft (62));
        play.setBounds (top.removeFromRight (52));
        top.removeFromRight (4);
        resetButton.setBounds (top.removeFromRight (50));
        top.removeFromRight (6);
        nameEditor.setBounds (top);

        r.removeFromTop (5);
        waveButton.setBounds (r.removeFromTop (24));

        r.removeFromTop (4);
        const int w = r.getWidth() / 5;
        for (auto* k : { &tune, &decay, &level, &pan, &tone })
            k->setBounds (r.removeFromLeft (w).withHeight (juce::jmin (r.getHeight(), 86)));
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (ui::col::card);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (ui::col::cardEdge);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
    }

private:
    // "Decay" gives the drum a plain percussive amp envelope: instant attack, falling to silence over
    // the knob's time. The drum's own envelope is kept and put back when the knob returns to Off.
    void setDecay (int v)
    {
        static const char* ids[] = { "rn.tva_t1", "rn.tva_t2", "rn.tva_t3", "rn.tva_t4", "rn.tva_l1", "rn.tva_l2", "rn.tva_l3" };

        if (v >= 127)
        {
            if (decayOn)
                for (int i = 0; i < 7; ++i)
                    proc.setPadValue (pad, def (ids[i]), original[i]);
            decayOn = false;
            return;
        }

        if (! decayOn)
        {
            for (int i = 0; i < 7; ++i)
                original[i] = proc.getPadValue (pad, def (ids[i]));
            decayOn = true;
        }

        proc.setPadValue (pad, def ("rn.tva_t1"), 0);
        proc.setPadValue (pad, def ("rn.tva_l1"), 127);
        proc.setPadValue (pad, def ("rn.tva_t2"), v);
        proc.setPadValue (pad, def ("rn.tva_l2"), 0);
        proc.setPadValue (pad, def ("rn.tva_t3"), 0);
        proc.setPadValue (pad, def ("rn.tva_l3"), 0);
    }

    void textEditorReturnKeyPressed (juce::TextEditor& e) override { commitName (e); }
    void textEditorFocusLost (juce::TextEditor& e) override        { commitName (e); }
    void commitName (juce::TextEditor& e)
    {
        if (e.getText().trimEnd() != proc.getPadName (pad))
            proc.setPadName (pad, e.getText());
    }

    MC909EditorProcessor& proc;
    const int pad;

    juce::Label keyLabel;
    juce::TextEditor nameEditor;
    HoldButton play { "PLAY" };
    juce::TextButton waveButton;
    Knob tune, decay, level, pan, tone;

    /** Called before every knob move: from now on the values captured so far are "the original". */
    void remember() { captureOriginal(); touched = true; }

    struct Orig { int coarse = 60, level = 127, pan = 64, type = 0, cutoff = 127; } orig;
    bool touched = false;
    juce::TextButton resetButton { "RESET" };

    bool decayOn = false;
    int  original[7] {};
    float flashLevel = 0.0f;
};

//==============================================================================
KitPanel::KitPanel (MC909EditorProcessor& p, Host h) : proc (p), host (std::move (h))
{
    setWantsKeyboardFocus (true);

    title.setFont (ui::font (16.0f, true).withExtraKerningFactor (0.1f));
    title.setColour (juce::Label::textColourId, ui::col::text);
    addAndMakeVisible (title);

    nameLabel.setFont (ui::font (11.5f));
    nameLabel.setColour (juce::Label::textColourId, ui::col::textDim);
    nameLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (nameLabel);

    nameEditor.setFont (ui::font (13.0f));
    nameEditor.setInputRestrictions (12);
    nameEditor.setColour (juce::TextEditor::backgroundColourId, ui::col::well);
    nameEditor.setColour (juce::TextEditor::textColourId, ui::col::text);
    nameEditor.setColour (juce::TextEditor::outlineColourId, ui::col::cardEdge);
    nameEditor.onReturnKey = nameEditor.onFocusLost = [this]
    {
        if (nameEditor.getText().trimEnd() != proc.getKitName())
            proc.setKitName (nameEditor.getText());
    };
    addAndMakeVisible (nameEditor);

    readButton.setTooltip ("Ask the unit for the kit on the selected part (all 16 drums). Do this first, and again after changing kit on the unit");
    readButton.onClick = [this] { readKit(); };
    addAndMakeVisible (readButton);

    saveButton.setTooltip ("Write this kit into a copy of a snd909.svd, in the rhythm set slot you choose");
    saveButton.onClick = [this] { saveKit(); };
    addAndMakeVisible (saveButton);

    closeButton.onClick = [this] { close(); };
    addAndMakeVisible (closeButton);

    note.setFont (ui::font (11.5f));
    note.setColour (juce::Label::textColourId, ui::col::textDim);
    note.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (note);

    for (int i = 0; i < kPads; ++i)
    {
        auto* s = new Strip (proc, i, [this] (int pad) { if (host.browseDrum) host.browseDrum (pad); });
        strips.add (s);
        addAndMakeVisible (s);
    }

    setVisible (false);
}

KitPanel::~KitPanel() = default;

void KitPanel::pulse()
{
    for (auto* s : strips)
        s->pulse();
}

void KitPanel::open()
{
    startTimerHz (30);
    setVisible (true);
    toFront (true);
    grabKeyboardFocus();
    refresh();

    if (proc.selectedPartIsRhythm() && ! proc.kitImage().padKnown[15][0x0E])
        readKit();
}

void KitPanel::close()
{
    if (! isVisible())
        return;
    chooser.reset();
    stopTimer();
    setVisible (false);
    if (host.closed) host.closed();
}

juce::String KitPanel::headerNote() const
{
    if (! proc.selectedPartIsRhythm())
        return "Part " + juce::String (proc.getSelectedPart() + 1) + " is not a rhythm part. Pick the rhythm part (usually Part 10) in the part box first.";

    const auto why = svd::kitCheck (proc.kitImage());
    if (! why.empty())
        return "Part " + juce::String (proc.getSelectedPart() + 1) + ": kit still loading from the unit ("
               + juce::String (why) + ")";

    return "Part " + juce::String (proc.getSelectedPart() + 1)
           + ": every change goes to the unit as you make it. Save kit... stores it in a snd909.svd.";
}

void KitPanel::refresh()
{
    if (! isVisible())
        return;

    if (! nameEditor.hasKeyboardFocus (true))
        nameEditor.setText (proc.getKitName(), juce::dontSendNotification);

    for (auto* s : strips)
        s->refresh();

    note.setText (headerNote(), juce::dontSendNotification);
}

void KitPanel::newKitLoaded()
{
    for (auto* s : strips)
        s->forgetDecay();
}

void KitPanel::readKit()
{
    for (auto* s : strips)
        s->forgetDecay();

    proc.requestRhythm (100);
    if (host.status) host.status ("Reading the kit from the unit (takes a few seconds)...");
}

//==============================================================================
void KitPanel::saveKit()
{
    const auto why = svd::kitCheck (proc.kitImage());
    if (! why.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Kit not ready to save",
            "The kit has not been read from the unit completely yet:\n\n" + juce::String (why)
            + "\n\nPress \"Read kit from MC-909\", wait a few seconds for the drums to appear, then try again.");
        return;
    }

    juce::File start = host.suggestedFile ? host.suggestedFile() : juce::File();
    if (! start.existsAsFile())
        start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);

    chooser = std::make_unique<juce::FileChooser> (
        "Choose the snd909.svd to put this kit into (a copy of the file on your unit's USER drive, or on the CARD)",
        start, "*.svd");

    juce::Component::SafePointer<KitPanel> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (safe != nullptr && f.existsAsFile())
            safe->chooseSlot (f);
    });
}

void KitPanel::chooseSlot (const juce::File& base)
{
    juce::MemoryBlock mb;
    if (! base.loadFileAsData (mb))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Cannot read file", "Could not read " + base.getFullPathName());
        return;
    }

    const std::vector<uint8_t> bytes ((const uint8_t*) mb.getData(), (const uint8_t*) mb.getData() + mb.getSize());
    svd::KitImage probe;
    std::string err;
    if (! svd::kitRead (bytes, 1, probe, &err))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Not an MC-909 snd909.svd",
                                                base.getFileName() + ": " + juce::String (err));
        return;
    }

    juce::StringArray items;
    int firstEmpty = 0;
    for (int s = 1; s <= svd::kKitSlots; ++s)
    {
        const auto name = juce::String (svd::kitName (bytes, s));
        items.add (juce::String (s).paddedLeft ('0', 3) + "   " + name);
        if (firstEmpty == 0 && name == "INIT RHYTHM")
            firstEmpty = s;
    }

    auto* aw = new juce::AlertWindow ("Save kit \"" + proc.getKitName() + "\"",
                                      "Which rhythm set slot should it go into? Slots called INIT RHYTHM are empty.\n"
                                      "Whatever is in the slot you pick is replaced in the new file only.",
                                      juce::MessageBoxIconType::QuestionIcon);
    aw->addComboBox ("slot", items, "Slot in " + base.getFileName());
    aw->getComboBoxComponent ("slot")->setSelectedItemIndex (juce::jmax (0, firstEmpty - 1));
    aw->addButton ("Next", 1, juce::KeyPress (juce::KeyPress::returnKey));
    aw->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<KitPanel> safe (this);
    aw->enterModalState (true, juce::ModalCallbackFunction::create ([safe, aw, base, mb] (int r)
    {
        if (r != 1 || safe == nullptr)
            return;

        const int slot = aw->getComboBoxComponent ("slot")->getSelectedItemIndex() + 1;
        safe->writeKit (base, mb, slot);
    }), true);
}

void KitPanel::writeKit (const juce::File& base, juce::MemoryBlock mb, int slot)
{
    auto cleanName = proc.getKitName().retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_ ").trim().replaceCharacter (' ', '_');
    if (cleanName.isEmpty()) cleanName = "kit";

    const auto suggested = base.getParentDirectory().getChildFile ("snd909_" + cleanName + ".svd");

    chooser = std::make_unique<juce::FileChooser> ("Save the new snd909.svd as (your original is never changed)", suggested, "*.svd");

    juce::Component::SafePointer<KitPanel> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe, base, mb, slot] (const juce::FileChooser& fc)
    {
        auto out = fc.getResult();
        if (safe == nullptr || out == juce::File())
            return;

        if (out.getFullPathName().equalsIgnoreCase (base.getFullPathName()))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Pick a different file name",
                "That is the file you started from. The editor never overwrites it: save the new version under another name.");
            return;
        }

        if (out.getFileExtension().isEmpty())
            out = out.withFileExtension ("svd");

        std::vector<uint8_t> bytes ((const uint8_t*) mb.getData(), (const uint8_t*) mb.getData() + mb.getSize());
        const auto image = safe->proc.kitImage();
        std::string err;

        if (! svd::kitWrite (bytes, slot, image, &err))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not write the kit", juce::String (err));
            return;
        }

        // Check what was written by reading it back.
        svd::KitImage back;
        if (! svd::kitRead (bytes, slot, back, &err) || back.pad[0][0x0E] != image.pad[0][0x0E]
            || juce::String (svd::kitName (bytes, slot)) != safe->proc.getKitName().trimEnd())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Check failed", "The kit read back differently from what was written. Nothing was saved.");
            return;
        }

        if (! out.replaceWithData (bytes.data(), bytes.size()))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save", "Could not write " + out.getFullPathName());
            return;
        }

        if (safe->host.status)
            safe->host.status ("Saved kit \"" + safe->proc.getKitName() + "\" as rhythm set " + juce::String (slot) + " in " + out.getFileName());

        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Kit saved",
            "Kit \"" + safe->proc.getKitName() + "\" is in slot " + juce::String (slot).paddedLeft ('0', 3) + " of\n" + out.getFullPathName()
            + "\n\nTo use it on the unit:\n"
              "1. Menu > USB > Internal (or Card). Copy the unit's current snd909.svd somewhere safe first.\n"
              "2. On the drive, Shift+Delete the old snd909.svd, copy this file in and rename it to exactly snd909.svd.\n"
              "3. Eject, leave USB mode and power-cycle the unit.\n"
              "4. The kit is User Rhythm " + juce::String (slot).paddedLeft ('0', 3) + " (or Card Rhythm for the CARD file).");
    });
}

//==============================================================================
void KitPanel::paint (juce::Graphics& g)
{
    g.fillAll (ui::col::bg.withAlpha (0.97f));
}

bool KitPanel::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    return false;
}

void KitPanel::resized()
{
    auto r = getLocalBounds().reduced (16, 12);

    auto head = r.removeFromTop (34);
    title.setBounds (head.removeFromLeft (190));
    closeButton.setBounds (head.removeFromRight (80));
    head.removeFromRight (8);
    saveButton.setBounds (head.removeFromRight (110));
    head.removeFromRight (8);
    readButton.setBounds (head.removeFromRight (190));
    head.removeFromRight (16);
    nameEditor.setBounds (head.removeFromRight (170).reduced (0, 3));
    nameLabel.setBounds (head.removeFromRight (80));

    note.setBounds (r.removeFromTop (22));
    r.removeFromTop (6);

    const int gap = 10;
    const int w = (r.getWidth() - 3 * gap) / 4, h = (r.getHeight() - 3 * gap) / 4;
    for (int i = 0; i < kPads; ++i)
        strips[i]->setBounds (r.getX() + (i % 4) * (w + gap), r.getY() + (i / 4) * (h + gap), w, h);
}
