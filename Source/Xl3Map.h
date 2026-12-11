#pragma once
#include <cstring>
/*
    Launch Control XL 3 -> MC-909 editor. The XL3 custom mode (tools/xl3 ... MC-909.syx) sends knobs A1..C8 as CC13..36
    and faders D1..D8 as CC5..12. Each knob moves one parameter of the selected tone (patch part) or pad (rhythm
    part); each fader sets one part's level. Parameters are named by their ParamDef id.
*/
namespace xl3
{
    constexpr int numKnobs = 24, numFaders = 8;
    constexpr int knobCC0 = 13, faderCC0 = 5;

    struct Knob { const char* address; const char* label; const char* patchId; const char* rhythmId; int led; unsigned rgb; };   // led = XL3 colour index, rgb = how that LED looks

    inline const Knob* knobs()
    {
        static const Knob k[numKnobs]
        {
            { "A1", "Cutoff",   "tone.tvf_cutoff",    "rn.tvf_cutoff", 37, 0x18D7FF },
            { "A2", "Reso",     "tone.tvf_reso",      "rn.tvf_reso", 37, 0x18D7FF },
            { "A3", "F Depth",  "tone.tvf_env_depth", "rn.tvf_env_depth", 37, 0x18D7FF },
            { "A4", "F Atk",    "tone.tvf_t1",        "rn.tvf_t1", 33, 0x00FFFF },
            { "A5", "F Dec",    "tone.tvf_t2",        "rn.tvf_t2", 33, 0x00FFFF },
            { "A6", "F Sus",    "tone.tvf_l3",        "rn.tvf_l3", 33, 0x00FFFF },
            { "A7", "F Rel",    "tone.tvf_t4",        "rn.tvf_t4", 33, 0x00FFFF },
            { "A8", "Env Vel",  "tone.tvf_env_vsens", "rn.tvf_env_vsens", 33, 0x00FFFF },

            { "B1", "Level",    "tone.level",         "rn.level", 25, 0x4BFD58 },
            { "B2", "A Atk",    "tone.tva_t1",        "rn.tva_t1", 17, 0xACFE29 },
            { "B3", "A Dec",    "tone.tva_t2",        "rn.tva_t2", 17, 0xACFE29 },
            { "B4", "A Sus",    "tone.tva_l3",        "rn.tva_l3", 17, 0xACFE29 },
            { "B5", "A Rel",    "tone.tva_t4",        "rn.tva_t4", 17, 0xACFE29 },
            { "B6", "Pan",      "tone.pan",           "rn.pan", 25, 0x4BFD58 },
            { "B7", "Reverb",   "tone.rev_send",      "rn.rev_send", 29, 0x00FFC2 },
            { "B8", "Rev MFX",  "tone.rev_send_mfx",  "rn.rev_send_mfx", 29, 0x00FFC2 },

            { "C1", "Coarse",   "tone.coarse",        "rn.coarse", 9, 0xFF881B },
            { "C2", "P Depth",  "tone.penv_depth",    "rn.penv_depth", 9, 0xFF881B },
            { "C3", "P Atk",    "tone.penv_t1",       "rn.penv_t1", 13, 0xFAFF06 },
            { "C4", "P Dec",    "tone.penv_t2",       "rn.penv_t2", 13, 0xFAFF06 },
            { "C5", "LFO Wave", "tone.lfo1.morph",    nullptr, 49, 0x9635FF },
            { "C6", "LFO Rate", "tone.lfo1.rate",     nullptr, 49, 0x9635FF },
            { "C7", "LFO Dep",  "tone.lfo1.pitch_dep", nullptr, 53, 0xF226FE },
            { "C8", "Porta",    "patch.porta_time",   nullptr, 53, 0xF226FE },
        };
        return k;
    }

    /** The XL3 knob that edits this parameter (tone / rhythm-pad id), or nullptr. */
    inline const Knob* find (const char* id)
    {
        for (int i = 0; i < numKnobs; ++i)
        {
            const auto& k = knobs()[i];
            if ((k.patchId != nullptr && std::strcmp (k.patchId, id) == 0) || (k.rhythmId != nullptr && std::strcmp (k.rhythmId, id) == 0))
                return &k;
        }
        return nullptr;
    }
}
