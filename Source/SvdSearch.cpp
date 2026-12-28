#include "SvdSearch.h"
#include "SvdKit.h"
#include <cstdio>
#include <string>

namespace svd
{

namespace
{
    const char* filterTypeName (int v)
    {
        static const char* n[] = { "OFF", "LPF", "BPF", "HPF", "PKG", "LPF2", "LPF3" };
        return (v >= 0 && v < 7) ? n[v] : "?";
    }
}

mc909search::DynamicEntry makeSearchEntry (const File& f, int slot, const char* bank)
{
    using S = Section;
    mc909search::DynamicEntry d;
    d.number = slot;
    d.name = f.name (slot);

    char where[32];
    std::snprintf (where, sizeof where, "%s %03d", bank, slot);
    d.where = where;

    const bool mono = f.value (slot, S::common, 0, "mono_poly") == 0;
    d.detail = "# Patch\n";
    d.detail += std::string ("Slot\t") + where + "\n";
    d.detail += std::string ("Voice\t") + (mono ? "Mono" : "Poly")
              + (f.value (slot, S::common, 0, "legato_switch") == 1 ? ", legato" : "")
              + (f.value (slot, S::common, 0, "portamento_switch") == 1 ? ", portamento" : "") + "\n";
    d.detail += "Level\t" + std::to_string (f.value (slot, S::common, 0, "patch_level")) + "\n";

    d.extra = mono ? "mono" : "poly";
    for (int t = 0; t < 4; ++t)
    {
        const std::string sw = "tmt" + std::to_string (t + 1) + "_tone_switch";
        if (f.value (slot, S::tmt, 0, sw.c_str()) != 1)
            continue;

        const int group = f.value (slot, S::tone, t, "wave_group_type");
        const int wave  = f.value (slot, S::tone, t, "wave_number_l");
        std::string waveText;
        if (group == 0)
        {
            const char* wn = mc909search::waveformName (wave);
            waveText = wn != nullptr ? std::string (wn) + " (" + std::to_string (wave) + ")"
                                     : "waveform " + std::to_string (wave);
            if (wn != nullptr)
                d.extra += std::string ("|") + wn;
        }
        else
            waveText = "wave group " + std::to_string (group) + ", " + std::to_string (wave);

        d.detail += "# Tone " + std::to_string (t + 1) + "\n";
        d.detail += "Wave\t" + waveText + "\n";
        d.detail += std::string ("Filter\t") + filterTypeName (f.value (slot, S::tone, t, "tvf_filter_type"))
                  + "  cutoff " + std::to_string (f.value (slot, S::tone, t, "tvf_cutoff_frequency"))
                  + "  reso " + std::to_string (f.value (slot, S::tone, t, "tvf_resonance")) + "\n";
        d.detail += "Level\t" + std::to_string (f.value (slot, S::tone, t, "tone_level")) + "\n";
    }

    d.detail += "# Note\nLoads the tones, TMT and common settings. The patch's effects are not read from the file yet, "
                "so the Part's effects stay as they are.\n";
    return d;
}

mc909search::DynamicEntry makeKitSearchEntry (const File& f, int slot, bool card)
{
    mc909search::DynamicEntry d;
    d.number = slot;
    d.bank = card ? 2 : 1;

    const auto name = kitName (f.raw(), slot);
    KitImage kit;
    if (name.empty() || name == "INIT RHYTHM" || ! kitRead (f.raw(), slot, kit))
        return d;                                   // empty name: the caller leaves it out

    d.name = name;
    char where[40];
    std::snprintf (where, sizeof where, "%s Rhythm %03d", card ? "Card" : "User", slot);
    d.where = where;

    d.detail = "# Rhythm set\n";
    d.detail += std::string ("Slot\t") + where + "\n";
    d.detail += "# Pads (note 59 to 74)\n";
    d.extra = "rhythm kit";
    for (int p = 0; p < kKitPads; ++p)
    {
        std::string pad;
        for (int i = 0; i < 12; ++i)
        {
            const uint8_t c = kit.pad[(size_t) p][(size_t) i];
            pad += (c >= 32 && c <= 126) ? (char) c : ' ';
        }
        while (! pad.empty() && pad.back() == ' ')
            pad.pop_back();

        char line[64];
        std::snprintf (line, sizeof line, "Pad %d (note %d)\t", p + 1, 59 + p);
        d.detail += std::string (line) + pad + "\n";
        if (! pad.empty())
            d.extra += "|" + pad;
    }

    d.detail += "# Note\nSelects this slot on the Part. The names come from the file you loaded, so the unit must hold "
                "the same snd909.svd, or you will get whatever the unit has in that slot.\n";
    return d;
}

} // namespace svd
