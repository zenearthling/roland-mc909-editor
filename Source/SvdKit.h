#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

/** Reads and writes rhythm sets ("kits") in the MC-909's snd909.svd. No JUCE, so it can be tested
    on its own (see tools/svdkit/test_svdkit.cpp). Layout: docs / mc909-rhy-format-notes.
    A kit is passed as the same byte images the unit's SysEx blocks hold: Rhythm Common (18 bytes)
    and 16 Rhythm Tone tables (193 bytes each, key 59-74), addressed by linear offset (hi*128 + lo).
    Writing sets every decoded field, reserve bits included (they differ between sets, so they travel with
    the kit); the 1175 + 128 undecoded bits of the target slot and the 7 padding bits per pad stay as they are. */
namespace svd
{

constexpr int kKitSlots       = 128;
constexpr int kKitPads        = 16;
constexpr int kKitCommonBytes = 0x12;
constexpr int kKitPadBytes    = 0xC1;

struct KitImage
{
    std::array<uint8_t, kKitCommonBytes> common {};
    std::array<std::array<uint8_t, kKitPadBytes>, kKitPads> pad {};

    /** Which bytes really came from the unit (all true when read from a file). A reserve field with an
        unknown byte is left as it is in the target slot; any other field with an unknown byte makes
        kitWrite fail, so a half-read kit can never be written. */
    std::array<bool, kKitCommonBytes> commonKnown;
    std::array<std::array<bool, kKitPadBytes>, kKitPads> padKnown;

    KitImage() { commonKnown.fill (true); for (auto& p : padKnown) p.fill (true); }
};

/** Name of kit slot 1-128, trailing spaces removed; empty when the file has no RHY section. */
std::string kitName (const std::vector<uint8_t>& file, int slot);

/** Unpacks slot 1-128 into SysEx block images. */
bool kitRead (const std::vector<uint8_t>& file, int slot, KitImage& out, std::string* error = nullptr);

/** Empty when `kit` could be written (every needed byte known, every value in range), else why not. */
std::string kitCheck (const KitImage& kit);

/** Packs a kit into slot 1-128 of `file`, in place. Fails (file untouched) if a value is out of range. */
bool kitWrite (std::vector<uint8_t>& file, int slot, const KitImage& in, std::string* error = nullptr);

} // namespace svd
