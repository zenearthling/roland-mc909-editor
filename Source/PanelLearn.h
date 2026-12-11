#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <functional>
#include <vector>
#include "RolandSysEx.h"

/**
    "Learn panel": a guided capture of what the MC-909's own knobs and sliders send.

    The wizard names one control at a time ("Turn CUTOFF"). Whatever the unit sends while you move it
    (Roland panel messages, addressed DT1 writes, control changes) is tallied; when the unit has been quiet for a
    moment the busiest message is stored as that control's code and the wizard moves on. The table is written to
    Documents/MC909-panel-map.json after every step, so a half-finished run is still usable.

    While a session is running the editor does not follow the unit (no reads are sent), so every message heard
    comes from the panel.
*/
namespace panellearn
{
    struct Prompt
    {
        juce::String group, name, hint;
    };

    inline const std::vector<Prompt>& prompts()
    {
        static const std::vector<Prompt> p
        {
            { "FILTER", "Cutoff knob",          "Turn it a little, then back." },
            { "FILTER", "Resonance knob",       "Turn it a little, then back." },
            { "FILTER ENVELOPE", "Depth slider", "Move the cap a short way, then back." },
            { "FILTER ENVELOPE", "A slider",     "Attack." },
            { "FILTER ENVELOPE", "D slider",     "Decay." },
            { "FILTER ENVELOPE", "S slider",     "Sustain." },
            { "FILTER ENVELOPE", "R slider",     "Release." },
            { "AMP", "Level slider",             "" },
            { "AMP", "A slider",                 "Attack." },
            { "AMP", "D slider",                 "Decay." },
            { "AMP", "S slider",                 "Sustain." },
            { "AMP", "R slider",                 "Release." },
            { "PITCH", "Tune knob",              "" },
            { "PITCH", "Depth slider",           "" },
            { "PITCH", "A slider",               "Attack." },
            { "PITCH", "D slider",               "Decay." },
            { "LFO 1", "Depth / Rate knob",      "Leave the Depth/Rate button as it is." },
            { "LFO 1", "Waveform knob",          "" },
            { "PERFORMANCE", "Matrix Control 1 knob", "" },
            { "PERFORMANCE", "Random Modify knob",    "" },
            { "PERFORMANCE", "Fat knob",              "" },
            { "MASTERING", "Attack knob",        "Leave BAND on HI." },
            { "MASTERING", "Release knob",       "Leave BAND on HI." },
            { "EFFECTS", "Type knob",            "Move one step and back." },
            { "EFFECTS", "C1 knob",              "" },
            { "EFFECTS", "C2 knob",              "" },
            { "PART MIXER", "Fader 1",           "" },
            { "PART MIXER", "Fader 2",           "" },
            { "PART MIXER", "Fader 3",           "" },
            { "PART MIXER", "Fader 4",           "" },
            { "PART MIXER", "Fader 5",           "" },
            { "PART MIXER", "Fader 6",           "" },
            { "PART MIXER", "Fader 7",           "" },
            { "PART MIXER", "Fader 8",           "" },
            { "TURNTABLE", "Big slider",         "" },
            { "D-BEAM", "D-Beam 1",              "Wave a hand over it for a couple of seconds." },
            { "D-BEAM", "D-Beam 2",              "Wave a hand over it for a couple of seconds." },
            { "VOLUME", "Output knob",           "Probably analogue only: skip it if nothing shows." },
            { "VOLUME", "Input knob",            "Probably analogue only: skip it if nothing shows." }
        };
        return p;
    }

    class Session
    {
    public:
        struct Hit
        {
            juce::String key;
            int count = 0, minV = 0, maxV = 0, firstV = 0, lastV = 0;
        };

        struct Result
        {
            bool done = false, skipped = false;
            Hit best;
            juce::StringArray others;
        };

        struct Snapshot
        {
            bool active = false, finished = false;
            int index = 0, total = 0;
            juce::String group, name, hint, live, last;
        };

        /** Where progress lines go (the MIDI log). Set once by the processor. */
        std::function<void (const juce::String&)> log;

        /** True while a run is in progress. A run whose window has gone (no tick for 5 s) counts as over, so a
            closed editor can never leave Follow switched off. */
        bool isActive() const
        {
            return active.load() && (juce::Time::getMillisecondCounter() - heartbeat.load()) < 5000;
        }

        void start()
        {
            const juce::ScopedLock sl (lock);
            results.assign (prompts().size(), Result());
            index = 0;
            finished = false;
            hits.clear();
            lastMsgMs = 0;
            lastText = {};
            heartbeat = juce::Time::getMillisecondCounter();
            active = true;
            write ("--- LEARN PANEL started ---");
            save();
        }

        void stop()
        {
            const juce::ScopedLock sl (lock);
            if (active.load())
                write ("--- LEARN PANEL stopped at step " + juce::String (index + 1) + " of " + juce::String ((int) prompts().size()) + " ---");
            active = false;
            save();
        }

        //==========================================================================
        // Fed from the MIDI threads / message thread (all guarded by the lock).
        void feedSysEx (const juce::MidiMessage& m)
        {
            if (! isActive() || ! m.isSysEx())
                return;

            const auto* raw = m.getSysExData();
            const int n = m.getSysExDataSize();

            // Roland "quick" panel message: 41 dev 5D 12 <part 0x2P> <param> <value> ..
            if (n >= 7 && raw[0] == 0x41 && raw[2] == 0x5d && raw[3] == 0x12)
            {
                const int part = raw[4] & 0x0f;
                feed ("PANEL part " + juce::String (part + 1) + " param " + hex2 (raw[5]), raw[6]);
                return;
            }

            roland::DT1 dt;
            if (roland::parseDT1 (m, dt) && ! dt.data.empty() && dt.data.size() <= 8)
            {
                int v = dt.data[0];
                juce::String shape = "1 byte";
                const bool nibbles = dt.data.size() == 4 && dt.data[0] < 16 && dt.data[1] < 16 && dt.data[2] < 16 && dt.data[3] < 16;
                if (nibbles)
                {
                    v = (dt.data[0] << 12) | (dt.data[1] << 8) | (dt.data[2] << 4) | dt.data[3];
                    shape = "4 nibbles";
                }
                else if (dt.data.size() != 1)
                    shape = juce::String ((int) dt.data.size()) + " bytes";

                feed ("DT1 " + juce::String::toHexString (dt.address.b.data(), 4, 1) + " (" + shape + ")", v);
            }
        }

        void feedControl (const juce::MidiMessage& m)
        {
            if (! isActive())
                return;

            if (m.isProgramChange())
                feed ("PC ch " + juce::String (m.getChannel()), m.getProgramChangeNumber());
            else if (m.isController())
                feed ("CC" + juce::String (m.getControllerNumber()) + " ch " + juce::String (m.getChannel()), m.getControllerValue());
            else if (m.isPitchWheel())
                feed ("PitchBend ch " + juce::String (m.getChannel()), m.getPitchWheelValue());
            else if (m.isChannelPressure())
                feed ("ChannelPressure ch " + juce::String (m.getChannel()), m.getChannelPressureValue());
        }

        /** Message thread, ~10 Hz: closes the current step once the unit has gone quiet. */
        void tick()
        {
            const juce::ScopedLock sl (lock);
            if (! active.load())
                return;

            const auto now = juce::Time::getMillisecondCounter();
            heartbeat = now;

            if (! finished && ! hits.empty() && now - lastMsgMs >= 1500)
                finishStep (false);
        }

        void skip()
        {
            const juce::ScopedLock sl (lock);
            if (active.load() && ! finished)
                finishStep (true);
        }

        void back()
        {
            const juce::ScopedLock sl (lock);
            if (! active.load())
                return;
            finished = false;
            index = juce::jmax (0, index - 1);
            results[(size_t) index] = Result();
            hits.clear();
            save();
        }

        void redo()
        {
            const juce::ScopedLock sl (lock);
            if (! active.load())
                return;
            finished = false;
            results[(size_t) index] = Result();
            hits.clear();
        }

        Snapshot snapshot() const
        {
            const juce::ScopedLock sl (lock);
            Snapshot s;
            s.active = active.load();
            s.finished = finished;
            s.total = (int) prompts().size();
            s.index = juce::jmin (index, s.total - 1);
            const auto& p = prompts()[(size_t) s.index];
            s.group = p.group;
            s.name = p.name;
            s.hint = p.hint;
            s.last = lastText;

            auto sorted = hits;
            std::sort (sorted.begin(), sorted.end(), [] (const Hit& a, const Hit& b) { return a.count > b.count; });
            for (int i = 0; i < juce::jmin (2, (int) sorted.size()); ++i)
                s.live << (i ? "   |   " : "") << describe (sorted[(size_t) i]);
            return s;
        }

        static juce::File outFile()
        {
            return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MC909-panel-map.json");
        }

    private:
        static juce::String hex2 (int v) { return juce::String::toHexString (v).paddedLeft ('0', 2); }

        static juce::String describe (const Hit& h)
        {
            return h.key + " x" + juce::String (h.count) + "  " + juce::String (h.minV) + " to " + juce::String (h.maxV);
        }

        void write (const juce::String& s) const { if (log) log (s); }

        void feed (const juce::String& key, int value)
        {
            const juce::ScopedLock sl (lock);
            if (! active.load() || finished)
                return;

            lastMsgMs = juce::Time::getMillisecondCounter();

            for (auto& h : hits)
                if (h.key == key)
                {
                    ++h.count;
                    h.minV = juce::jmin (h.minV, value);
                    h.maxV = juce::jmax (h.maxV, value);
                    h.lastV = value;
                    return;
                }

            if (hits.size() < 40)
            {
                Hit h;
                h.key = key; h.count = 1; h.minV = h.maxV = h.firstV = h.lastV = value;
                hits.push_back (h);
            }
        }

        void finishStep (bool skipped)
        {
            const auto& p = prompts()[(size_t) index];
            Result r;
            r.done = true;
            r.skipped = skipped || hits.empty();

            if (! hits.empty())
            {
                std::sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.count > b.count; });
                r.best = hits.front();
                for (size_t i = 1; i < hits.size(); ++i)
                    r.others.add (describe (hits[i]));
            }

            results[(size_t) index] = r;

            lastText = p.name + ":  " + (r.skipped ? juce::String ("skipped") : describe (r.best));
            write ("LEARN " + p.group + " / " + p.name + " = " + (r.skipped ? juce::String ("(nothing heard)") : describe (r.best))
                   + (r.others.isEmpty() ? juce::String() : "   also: " + r.others.joinIntoString ("; ")));

            hits.clear();
            lastMsgMs = 0;
            if (++index >= (int) prompts().size())
            {
                index = (int) prompts().size() - 1;
                finished = true;
                write ("--- LEARN PANEL finished; table saved to " + outFile().getFullPathName() + " ---");
            }
            save();
        }

        void save() const
        {
            juce::Array<juce::var> list;
            for (size_t i = 0; i < results.size(); ++i)
            {
                if (! results[i].done)
                    continue;

                const auto& p = prompts()[i];
                auto* o = new juce::DynamicObject();
                o->setProperty ("group", p.group);
                o->setProperty ("control", p.name);
                o->setProperty ("heard", ! results[i].skipped);
                if (! results[i].skipped)
                {
                    o->setProperty ("message", results[i].best.key);
                    o->setProperty ("count", results[i].best.count);
                    o->setProperty ("min", results[i].best.minV);
                    o->setProperty ("max", results[i].best.maxV);
                    o->setProperty ("first", results[i].best.firstV);
                    o->setProperty ("last", results[i].best.lastV);
                }
                juce::Array<juce::var> others;
                for (auto& s : results[i].others)
                    others.add (s);
                o->setProperty ("also_heard", others);
                list.add (juce::var (o));
            }

            auto* root = new juce::DynamicObject();
            root->setProperty ("tool", "Sporecode MC-909 Editor, Learn panel");
            root->setProperty ("saved", juce::Time::getCurrentTime().toISO8601 (true));
            root->setProperty ("controls", list);
            outFile().getParentDirectory().createDirectory();
            outFile().replaceWithText (juce::JSON::toString (juce::var (root), false));
        }

        mutable juce::CriticalSection lock;
        std::atomic<bool> active { false };
        std::atomic<juce::uint32> heartbeat { 0 };
        bool finished = false;
        int index = 0;
        juce::uint32 lastMsgMs = 0;
        std::vector<Hit> hits;
        std::vector<Result> results;
        juce::String lastText;
    };
}
