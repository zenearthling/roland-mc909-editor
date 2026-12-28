#pragma once
#include "SearchIndex.h"
#include "SvdFile.h"

namespace svd
{
/** Search entry for one patch of a snd909.svd: name, "USER 201", searchable wave names, and the
    detail pane text (tones, filter, levels). `bank` is "USER" or "CARD". */
mc909search::DynamicEntry makeSearchEntry (const File&, int slot, const char* bank);

/** Search entry for one rhythm set (kit) of a snd909.svd: name, "User Rhythm 005", the 16 pad names as
    searchable text (so "kick" finds kits that contain one) and the detail pane text. Empty name when the
    slot is empty (INIT RHYTHM) or unreadable. */
mc909search::DynamicEntry makeKitSearchEntry (const File&, int slot, bool card);

constexpr int kSlotCount = 256;
}
