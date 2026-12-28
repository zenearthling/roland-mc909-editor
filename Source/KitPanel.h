#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include <array>
#include <functional>
#include <memory>

/** Kit builder: all 16 drums of the selected rhythm part on one screen. Each strip has the drum's name,
    its wave (click to browse and audition), a play button and five knobs: Tune, Decay, Level, Pan, Tone.
    Everything is edited live on the unit over SysEx. "Save kit..." writes the finished kit into a copy
    of a snd909.svd (the file from the unit's USER drive or from the CARD), ready to copy back. */
class KitPanel : public juce::Component,
                 private juce::Timer
{
public:
    struct Host
    {
        /** Open the waveform browser for this pad (0-15), tone 1. */
        std::function<void (int pad)> browseDrum;

        /** A snd909.svd the editor already knows (the USER file), to start the Save dialog from. May be empty. */
        std::function<juce::File()> suggestedFile;

        /** One line for the editor's status bar. */
        std::function<void (const juce::String&)> status;

        /** The panel hid itself. */
        std::function<void()> closed;
    };

    KitPanel (MC909EditorProcessor&, Host);
    ~KitPanel() override;

    void open();
    void close();
    bool isOpen() const { return isVisible(); }

    /** A different kit was selected (search, unit): forget which values counted as "original" for RESET. */
    void newKitLoaded();

    /** Re-read every control from the editor's copy of the kit. */
    void refresh();

    /** Light the PLAY buttons of drums that are sounding (from Live, the keyboard, the unit or the button itself). Runs on a timer. */
    void pulse();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override {}   // swallow clicks on the scrim

    static constexpr int kPads = 16;

private:
    void timerCallback() override { pulse(); }

    class Knob;
    class Strip;
    class HoldButton;

    void readKit();
    void saveKit();
    void chooseSlot (const juce::File& base);
    void writeKit (const juce::File& base, juce::MemoryBlock data, int slot);
    juce::String headerNote() const;

    MC909EditorProcessor& proc;
    Host host;

    juce::Label title { {}, "KIT BUILDER" };
    juce::Label nameLabel { {}, "Kit name" };
    juce::TextEditor nameEditor;
    juce::TextButton readButton  { "Read kit from MC-909" },
                     saveButton  { "Save kit..." },
                     closeButton { "Close" };
    juce::Label note;

    juce::OwnedArray<Strip> strips;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KitPanel)
};
