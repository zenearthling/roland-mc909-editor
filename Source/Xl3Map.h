#pragma once
/*
    Launch Control XL 3 -> MC-909 editor. The XL3 custom mode (tools/xl3 ... MC-909.syx) sends knobs A1..C8 as CC13..36
    and faders D1..D8 as CC5..12. Each knob moves one parameter of the selected tone (patch part) or pad (rhythm
    part); each fader sets one part's level. Parameters are named by their ParamDef id.
*/
namespace xl3
{
    constexpr int numKnobs = 24, numFaders = 8;
    constexpr int knobCC0 = 13, faderCC0 = 5;

    struct Knob { const char* address; const char* label; const char* patchId; const char* rhythmId; };

    inline const Knob* knobs()
    {
        static const Knob k[numKnobs]
        {
            { "A1", "Cutoff",   "tone.tvf_cutoff",    "rn.tvf_cutoff" },
            { "A2", "Reso",     "tone.tvf_reso",      "rn.tvf_reso" },
            { "A3", "F Depth",  "tone.tvf_env_depth", "rn.tvf_env_depth" },
            { "A4", "F Atk",    "tone.tvf_t1",        "rn.tvf_t1" },
            { "A5", "F Dec",    "tone.tvf_t2",        "rn.tvf_t2" },
            { "A6", "F Sus",    "tone.tvf_l3",        "rn.tvf_l3" },
            { "A7", "F Rel",    "tone.tvf_t4",        "rn.tvf_t4" },
            { "A8", "Env Vel",  "tone.tvf_env_vsens", "rn.tvf_env_vsens" },

            { "B1", "Level",    "tone.level",         "rn.level" },
            { "B2", "A Atk",    "tone.tva_t1",        "rn.tva_t1" },
            { "B3", "A Dec",    "tone.tva_t2",        "rn.tva_t2" },
            { "B4", "A Sus",    "tone.tva_l3",        "rn.tva_l3" },
            { "B5", "A Rel",    "tone.tva_t4",        "rn.tva_t4" },
            { "B6", "Pan",      "tone.pan",           "rn.pan" },
            { "B7", "Reverb",   "tone.rev_send",      "rn.rev_send" },
            { "B8", "Rev MFX",  "tone.rev_send_mfx",  "rn.rev_send_mfx" },

            { "C1", "Coarse",   "tone.coarse",        "rn.coarse" },
            { "C2", "P Depth",  "tone.penv_depth",    "rn.penv_depth" },
            { "C3", "P Atk",    "tone.penv_t1",       "rn.penv_t1" },
            { "C4", "P Dec",    "tone.penv_t2",       "rn.penv_t2" },
            { "C5", "LFO Wave", "tone.lfo1.morph",    nullptr },
            { "C6", "LFO Rate", "tone.lfo1.rate",     nullptr },
            { "C7", "LFO Dep",  "tone.lfo1.pitch_dep", nullptr },
            { "C8", "Porta",    "patch.porta_time",   nullptr },
        };
        return k;
    }
}
