#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PanelLearn.h"
#include "UiKit.h"

namespace panellearn
{
    /** The wizard's prompt card. Sits over the tabs while a Learn panel run is going. */
    class Overlay : public juce::Component, private juce::Timer
    {
    public:
        static constexpr int kWidth = 700, kHeight = 262;

        Overlay (Session& s, std::function<void()> onClosed)
            : session (s), closed (std::move (onClosed))
        {
            for (auto* b : { &skipButton, &backButton, &redoButton, &stopButton })
                addAndMakeVisible (*b);

            skipButton.onClick = [this] { session.skip(); repaint(); };
            backButton.onClick = [this] { session.back(); repaint(); };
            redoButton.onClick = [this] { session.redo(); repaint(); };
            stopButton.onClick = [this] { finish(); };
            setVisible (false);
        }

        ~Overlay() override { stopTimer(); }

        void begin()
        {
            session.start();
            setVisible (true);
            toFront (false);
            startTimerHz (10);
            repaint();
        }

        void finish()
        {
            session.stop();
            stopTimer();
            setVisible (false);
            if (closed)
                closed();
        }

        bool running() const { return isVisible(); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            auto row = r.removeFromBottom (30);
            stopButton.setBounds (row.removeFromRight (120));
            row.removeFromRight (8);
            skipButton.setBounds (row.removeFromLeft (110));
            row.removeFromLeft (8);
            backButton.setBounds (row.removeFromLeft (110));
            row.removeFromLeft (8);
            redoButton.setBounds (row.removeFromLeft (110));
        }

        void paint (juce::Graphics& g) override
        {
            const auto accent = ui::toneColour (0);
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.88f));
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (accent.withAlpha (0.8f));
            g.drawRoundedRectangle (r, 10.0f, 1.5f);

            const auto s = session.snapshot();
            auto area = getLocalBounds().reduced (20, 14);

            g.setColour (ui::col::textDim);
            g.setFont (ui::font (11.0f, true));
            g.drawText ("LEARN PANEL   " + juce::String (s.index + 1) + " / " + juce::String (s.total) + "   " + s.group,
                        area.removeFromTop (16), juce::Justification::centredLeft);

            g.setColour (ui::col::text);
            g.setFont (ui::font (28.0f, true));
            if (s.finished)
                g.drawText ("All done. Press Finish.", area.removeFromTop (44), juce::Justification::centredLeft);
            else
                g.drawText ("Turn:  " + s.name.toUpperCase(), area.removeFromTop (44), juce::Justification::centredLeft);

            g.setColour (ui::col::textDim);
            g.setFont (ui::font (12.0f));
            g.drawText (s.finished ? juce::String ("The table is in Documents / MC909-panel-map.json.")
                                   : (s.hint.isNotEmpty() ? s.hint : juce::String ("Move it a little, then back. It moves on by itself when the unit goes quiet.")),
                        area.removeFromTop (18), juce::Justification::centredLeft);

            area.removeFromTop (8);
            g.setColour (accent);
            g.setFont (ui::font (12.0f, true));
            g.drawText ("Hearing:", area.removeFromTop (16), juce::Justification::centredLeft);
            g.setColour (ui::col::text);
            g.setFont (ui::font (12.0f));
            g.drawFittedText (s.live.isNotEmpty() ? s.live : juce::String ("nothing yet"),
                              area.removeFromTop (34), juce::Justification::topLeft, 2);

            g.setColour (ui::col::textDim);
            g.setFont (ui::font (11.5f));
            g.drawFittedText (s.last.isNotEmpty() ? "Last:  " + s.last : juce::String(),
                              area.removeFromTop (30), juce::Justification::topLeft, 2);
        }

    private:
        void timerCallback() override
        {
            session.tick();
            if (! session.isActive())
            {
                stopTimer();
                setVisible (false);
                if (closed)
                    closed();
                return;
            }
            repaint();
        }

        Session& session;
        std::function<void()> closed;
        juce::TextButton skipButton { "Skip" }, backButton { "Back" }, redoButton { "Redo" }, stopButton { "Finish" };
    };
}
