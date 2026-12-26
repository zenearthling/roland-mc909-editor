#include "SvdKit.h"
#include <cstring>

namespace svd
{
namespace
{
    // One row per field of the Rhythm Tone table, in file order (157 rows, 961 bits).
    // addr = linear SysEx offset inside the 193-byte table; width = bits stored in the file;
    // wide fields (16 bits) are four nibble bytes in SysEx; stored = SysEx value - bias.
    struct Field { int addr, width, lo, hi, bias; bool reserve; };

    const Field kFields[] = {
    {   0,  7,  32,   127,   0, false },
    {   1,  7,  32,   127,   0, false },
    {   2,  7,  32,   127,   0, false },
    {   3,  7,  32,   127,   0, false },
    {   4,  7,  32,   127,   0, false },
    {   5,  7,  32,   127,   0, false },
    {   6,  7,  32,   127,   0, false },
    {   7,  7,  32,   127,   0, false },
    {   8,  7,  32,   127,   0, false },
    {   9,  7,  32,   127,   0, false },
    {  10,  7,  32,   127,   0, false },
    {  11,  7,  32,   127,   0, false },
    {  12,  1,   0,     1,   0, false },
    {  13,  5,   0,    31,   0, false },
    {  14,  7,   0,   127,   0, false },
    {  15,  7,   0,   127,   0, false },
    {  16,  7,  14,   114,   0, false },
    {  17,  5,   0,    30,   0, false },
    {  18,  7,   0,   127,   0, false },
    {  19,  6,   0,    63,   0, false },
    {  20,  7,   1,   127,   0, false },
    {  21,  1,   0,     1,   0, false },
    {  22,  7,   0,   127,   0, false },
    {  23,  7,   0,   127,   0, true },
    {  24,  7,   0,   127,   0, false },
    {  25,  7,   0,   127,   0, true },
    {  26,  7,   0,   127,   0, false },
    {  27,  4,   0,     5,   0, false },
    {  28,  6,   0,    48,   0, false },
    {  29,  1,   0,     1,   0, false },
    {  30,  1,   0,     1,   0, false },
    {  31,  1,   0,     1,   0, false },
    {  32,  2,   0,     2,   0, false },
    {  33,  1,   0,     1,   0, false },
    {  34,  2,   0,     3,   0, false },
    {  35, 16,   0, 16384,   0, false },
    {  39, 16,   0, 16384,   0, false },
    {  43, 16,   0, 16384,   0, false },
    {  47,  2,   0,     3,   0, false },
    {  48,  1,   0,     1,   0, false },
    {  49,  2,   0,     3,   0, false },
    {  50,  5,   0,    16,   0, false },
    {  51,  1,   0,     1,   0, false },
    {  52,  7,  16,   112,   0, false },
    {  53,  7,  14,   114,   0, false },
    {  54,  7,   0,   127,   0, false },
    {  55,  1,   0,     1,   0, false },
    {  56,  2,   0,     2,   0, false },
    {  57,  7,   0,   127,   0, false },
    {  58,  7,   1,   127,   0, false },
    {  59,  7,   1,   127,   0, false },
    {  60,  7,   0,   127,   0, false },
    {  61,  7,   0,   127,   0, false },
    {  62,  1,   0,     1,   0, false },
    {  63,  2,   0,     3,   0, false },
    {  64, 16,   0, 16384,   0, false },
    {  68, 16,   0, 16384,   0, false },
    {  72, 16,   0, 16384,   0, false },
    {  76,  2,   0,     3,   0, false },
    {  77,  1,   0,     1,   0, false },
    {  78,  2,   0,     3,   0, false },
    {  79,  5,   0,    16,   0, false },
    {  80,  1,   0,     1,   0, false },
    {  81,  7,  16,   112,   0, false },
    {  82,  7,  14,   114,   0, false },
    {  83,  7,   0,   127,   0, false },
    {  84,  1,   0,     1,   0, false },
    {  85,  2,   0,     2,   0, false },
    {  86,  7,   0,   127,   0, false },
    {  87,  7,   1,   127,   0, false },
    {  88,  7,   1,   127,   0, false },
    {  89,  7,   0,   127,   0, false },
    {  90,  7,   0,   127,   0, false },
    {  91,  1,   0,     1,   0, false },
    {  92,  2,   0,     3,   0, false },
    {  93, 16,   0, 16384,   0, false },
    {  97, 16,   0, 16384,   0, false },
    { 101, 16,   0, 16384,   0, false },
    { 105,  2,   0,     3,   0, false },
    { 106,  1,   0,     1,   0, false },
    { 107,  2,   0,     3,   0, false },
    { 108,  5,   0,    16,   0, false },
    { 109,  1,   0,     1,   0, false },
    { 110,  7,  16,   112,   0, false },
    { 111,  7,  14,   114,   0, false },
    { 112,  7,   0,   127,   0, false },
    { 113,  1,   0,     1,   0, false },
    { 114,  2,   0,     2,   0, false },
    { 115,  7,   0,   127,   0, false },
    { 116,  7,   1,   127,   0, false },
    { 117,  7,   1,   127,   0, false },
    { 118,  7,   0,   127,   0, false },
    { 119,  7,   0,   127,   0, false },
    { 120,  1,   0,     1,   0, false },
    { 121,  2,   0,     3,   0, false },
    { 122, 16,   0, 16384,   0, false },
    { 126, 16,   0, 16384,   0, false },
    { 130, 16,   0, 16384,   0, false },
    { 134,  2,   0,     3,   0, false },
    { 135,  1,   0,     1,   0, false },
    { 136,  2,   0,     3,   0, false },
    { 137,  5,   0,    16,   0, false },
    { 138,  1,   0,     1,   0, false },
    { 139,  7,  16,   112,   0, false },
    { 140,  7,  14,   114,   0, false },
    { 141,  7,   0,   127,   0, false },
    { 142,  1,   0,     1,   0, false },
    { 143,  2,   0,     2,   0, false },
    { 144,  7,   0,   127,   0, false },
    { 145,  7,   1,   127,   0, false },
    { 146,  7,   1,   127,   0, false },
    { 147,  7,   0,   127,   0, false },
    { 148,  7,   0,   127,   0, false },
    { 149,  5,  52,    76,  48, false },
    { 150,  7,   1,   127,   0, false },
    { 151,  7,   1,   127,   0, false },
    { 152,  7,   1,   127,   0, false },
    { 153,  7,   0,   127,   0, false },
    { 154,  7,   0,   127,   0, false },
    { 155,  7,   0,   127,   0, false },
    { 156,  7,   0,   127,   0, false },
    { 157,  7,   1,   127,   0, false },
    { 158,  7,   1,   127,   0, false },
    { 159,  7,   1,   127,   0, false },
    { 160,  7,   1,   127,   0, false },
    { 161,  7,   1,   127,   0, false },
    { 162,  3,   0,     6,   0, false },
    { 163,  7,   0,   127,   0, false },
    { 164,  3,   0,     7,   0, false },
    { 165,  7,   1,   127,   0, false },
    { 166,  7,   0,   127,   0, false },
    { 167,  7,   1,   127,   0, false },
    { 168,  7,   1,   127,   0, false },
    { 169,  3,   0,     7,   0, false },
    { 170,  7,   1,   127,   0, false },
    { 171,  7,   1,   127,   0, false },
    { 172,  7,   1,   127,   0, false },
    { 173,  7,   0,   127,   0, false },
    { 174,  7,   0,   127,   0, false },
    { 175,  7,   0,   127,   0, false },
    { 176,  7,   0,   127,   0, false },
    { 177,  7,   0,   127,   0, false },
    { 178,  7,   0,   127,   0, false },
    { 179,  7,   0,   127,   0, false },
    { 180,  7,   0,   127,   0, false },
    { 181,  7,   0,   127,   0, false },
    { 182,  3,   0,     7,   0, false },
    { 183,  7,   1,   127,   0, false },
    { 184,  7,   1,   127,   0, false },
    { 185,  7,   1,   127,   0, false },
    { 186,  7,   0,   127,   0, false },
    { 187,  7,   0,   127,   0, false },
    { 188,  7,   0,   127,   0, false },
    { 189,  7,   0,   127,   0, false },
    { 190,  7,   0,   127,   0, false },
    { 191,  7,   0,   127,   0, false },
    { 192,  7,   0,   127,   0, false },
    };
    constexpr int kNumFields = (int) (sizeof (kFields) / sizeof (kFields[0]));
    constexpr int kToneBits  = 968;           // 961 bits of fields + 7 bits of padding
    constexpr int kPadBase   = 1280;          // bit offset of pad 1 inside an item
    constexpr int kItemBits  = 16896;

    struct Rhy { size_t start = 0, itemBytes = 0; };

    bool locate (const std::vector<uint8_t>& f, Rhy& r, std::string* err)
    {
        auto fail = [&] (const char* m) { if (err) *err = m; return false; };
        if (f.size() < 0x90) return fail ("file too small");
        for (size_t i = 0x10; i < 0x90; i += 16)
        {
            if (std::memcmp (&f[i], "RHY", 3) != 0) continue;
            auto be = [&] (size_t o) { return (size_t) f[o] << 24 | (size_t) f[o+1] << 16 | (size_t) f[o+2] << 8 | f[o+3]; };
            const size_t off = be (i + 8);
            if (off + 16 > f.size()) return fail ("RHY section outside the file");
            const size_t count = be (off), isz = be (off + 4), doff = be (off + 8);
            if (count != 128 || isz * 8 != (size_t) kItemBits) return fail ("RHY section has an unexpected layout");
            if (off + doff + count * isz > f.size()) return fail ("RHY section runs past the end of the file");
            r.start = off + doff; r.itemBytes = isz;
            return true;
        }
        return fail ("no RHY section in this file");
    }

    uint32_t getBits (const std::vector<uint8_t>& f, size_t baseBit, int pos, int w)
    {
        uint32_t v = 0;
        for (int i = 0; i < w; ++i)
        {
            const size_t b = baseBit + (size_t) (pos + i);
            v = (v << 1) | ((f[b >> 3] >> (7 - (b & 7))) & 1u);
        }
        return v;
    }

    void putBits (std::vector<uint8_t>& f, size_t baseBit, int pos, int w, uint32_t v)
    {
        for (int k = 0; k < w; ++k)
        {
            const size_t b = baseBit + (size_t) (pos + k);
            const unsigned bit = (v >> (w - 1 - k)) & 1u, s = 7 - (b & 7);
            f[b >> 3] = (uint8_t) ((f[b >> 3] & ~(1u << s)) | (bit << s));
        }
    }

    size_t itemBit (const Rhy& r, int slot) { return (r.start + (size_t) (slot - 1) * r.itemBytes) * 8; }

    // Rhythm Common, SysEx offsets: 00-0B name, 0C level, 0D/0E/0F/10 reserve (1, 4+4, 1 bits), 11 output assign.
    constexpr int kCommonLevelBit = 84, kCommonAssignBit = 101;
}

std::string kitName (const std::vector<uint8_t>& file, int slot)
{
    Rhy r;
    if (slot < 1 || slot > kKitSlots || ! locate (file, r, nullptr)) return {};
    std::string s;
    for (int i = 0; i < 12; ++i)
    {
        const int c = (int) getBits (file, itemBit (r, slot), i * 7, 7);
        s += (c >= 32 && c < 127) ? (char) c : ' ';
    }
    while (! s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

bool kitRead (const std::vector<uint8_t>& file, int slot, KitImage& out, std::string* err)
{
    Rhy r;
    if (slot < 1 || slot > kKitSlots) { if (err) *err = "slot must be 1-128"; return false; }
    if (! locate (file, r, err)) return false;
    const size_t base = itemBit (r, slot);

    out = KitImage {};
    for (int i = 0; i < 12; ++i) out.common[(size_t) i] = (uint8_t) getBits (file, base, i * 7, 7);
    out.common[0x0C] = (uint8_t) getBits (file, base, kCommonLevelBit, 7);
    out.common[0x11] = (uint8_t) getBits (file, base, kCommonAssignBit, 4);
    out.common[0x0D] = (uint8_t) getBits (file, base, 91, 1);
    out.common[0x0E] = (uint8_t) getBits (file, base, 92, 4);
    out.common[0x0F] = (uint8_t) getBits (file, base, 96, 4);
    out.common[0x10] = (uint8_t) getBits (file, base, 100, 1);

    for (int p = 0; p < kKitPads; ++p)
    {
        auto& blk = out.pad[(size_t) p];
        int pos = kPadBase + kToneBits * p;
        for (int fi = 0; fi < kNumFields; ++fi)
        {
            const Field& f = kFields[fi];
            const uint32_t v = getBits (file, base, pos, f.width);
            pos += f.width;
            const int value = (int) v + f.bias;
            if (f.width == 16) for (int n = 0; n < 4; ++n) blk[(size_t) (f.addr + n)] = (uint8_t) ((value >> (12 - 4 * n)) & 0xF);
            else               blk[(size_t) f.addr] = (uint8_t) value;
        }
    }
    return true;
}

namespace
{
    // Packs `in` into the item whose first bit is `base`. Nothing is written when it fails
    // part way through only in the sense that the caller works on a copy.
    bool packItem (std::vector<uint8_t>& out, size_t base, const KitImage& in, std::string* err)
    {
        auto fail = [&] (const std::string& m) { if (err) *err = m; return false; };

        for (size_t i = 0; i < 0x0D; ++i)
            if (! in.commonKnown[i]) return fail ("the kit name or level has not been read from the unit");
        if (! in.commonKnown[0x11]) return fail ("the kit output assign has not been read from the unit");

        for (int i = 0; i < 12; ++i)
        {
            const int c = in.common[(size_t) i];
            if (c < 32 || c > 126) return fail ("kit name must be printable ASCII");
            putBits (out, base, i * 7, 7, (uint32_t) c);
        }
        if (in.common[0x0C] > 127) return fail ("kit level out of range");
        if (in.common[0x11] > 6)   return fail ("kit output assign out of range");
        putBits (out, base, kCommonLevelBit, 7, in.common[0x0C]);
        putBits (out, base, kCommonAssignBit, 4, in.common[0x11]);

        // Reserve bits of Rhythm Common are carried through as given (they differ between sets),
        // unless the unit never sent them.
        if (in.commonKnown[0x0D]) { if (in.common[0x0D] > 1)  return fail ("kit reserve byte out of range"); putBits (out, base, 91, 1, in.common[0x0D]); }
        if (in.commonKnown[0x0E] && in.commonKnown[0x0F])
        {
            if ((in.common[0x0E] | in.common[0x0F]) > 15) return fail ("kit reserve byte out of range");
            putBits (out, base, 92, 8, (uint32_t) (in.common[0x0E] << 4 | in.common[0x0F]));
        }
        if (in.commonKnown[0x10]) { if (in.common[0x10] > 1) return fail ("kit reserve byte out of range"); putBits (out, base, 100, 1, in.common[0x10]); }

        for (int p = 0; p < kKitPads; ++p)
        {
            const auto& blk = in.pad[(size_t) p];
            int pos = kPadBase + kToneBits * p;
            for (int fi = 0; fi < kNumFields; ++fi)
            {
                const Field& f = kFields[fi];
                const int at = pos;
                pos += f.width;

                const int nbytes = f.width == 16 ? 4 : 1;
                bool known = true;
                for (int n = 0; n < nbytes; ++n) known = known && in.padKnown[(size_t) p][(size_t) (f.addr + n)];
                if (! known)
                {
                    if (f.reserve) continue;
                    return fail ("pad " + std::to_string (p + 1) + " has not been read from the unit completely (read the kit first)");
                }
                int value;
                if (f.width == 16) { value = 0; for (int n = 0; n < 4; ++n) value = value << 4 | (blk[(size_t) (f.addr + n)] & 0xF); }
                else               value = blk[(size_t) f.addr];

                if (value < f.lo || value > f.hi)
                    return fail ("pad " + std::to_string (p + 1) + ", field at offset " + std::to_string (f.addr)
                                 + ": value " + std::to_string (value) + " outside " + std::to_string (f.lo) + ".." + std::to_string (f.hi));
                putBits (out, base, at, f.width, (uint32_t) (value - f.bias));
            }
        }
        return true;
    }
}

std::string kitCheck (const KitImage& in)
{
    std::vector<uint8_t> scratch (2112, 0);
    std::string err;
    return packItem (scratch, 0, in, &err) ? std::string() : err;
}

bool kitWrite (std::vector<uint8_t>& file, int slot, const KitImage& in, std::string* err)
{
    Rhy r;
    if (slot < 1 || slot > kKitSlots) { if (err) *err = "slot must be 1-128"; return false; }
    if (! locate (file, r, err)) return false;

    // Work on a copy so that a bad value leaves the file untouched.
    std::vector<uint8_t> out = file;
    if (! packItem (out, itemBit (r, slot), in, err)) return false;
    file.swap (out);
    return true;
}

} // namespace svd
