// Test for SvdKit: round trips and a byte-for-byte comparison against rhytool.py's output.
//   test_svdkit identity FILE...                   read then write every slot: file must not change
//   test_svdkit copy IN OUT SRC DST                kit copy (compare OUT with `rhytool.py copy`)
//   test_svdkit spore IN OUT                       the "SPORE KIT 1" edit in slot 3 (compare with rhytool.py set)
#include "SvdKit.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

using Bytes = std::vector<uint8_t>;
static Bytes slurp (const char* fn) { std::ifstream f (fn, std::ios::binary); return Bytes (std::istreambuf_iterator<char> (f), {}); }
static void spit (const char* fn, const Bytes& b) { std::ofstream f (fn, std::ios::binary); f.write ((const char*) b.data(), (std::streamsize) b.size()); }
static void setName (uint8_t* p, const char* s) { for (int i = 0; i < 12; ++i) p[i] = (uint8_t) (i < (int) strlen (s) ? s[i] : ' '); }

int main (int argc, char** argv)
{
    std::string err;
    if (argc >= 3 && ! strcmp (argv[1], "identity"))
    {
        int bad = 0;
        for (int a = 2; a < argc; ++a)
        {
            Bytes f = slurp (argv[a]), g = f;
            for (int s = 1; s <= 128; ++s)
            {
                svd::KitImage k;
                if (! svd::kitRead (g, s, k, &err) || ! svd::kitWrite (g, s, k, &err)) { printf ("%s slot %d: %s\n", argv[a], s, err.c_str()); ++bad; break; }
            }
            printf ("%-45s %s\n", argv[a], g == f ? "identical" : "CHANGED"); bad += g != f;
        }
        return bad != 0;
    }
    if (argc == 6 && ! strcmp (argv[1], "copy"))
    {
        Bytes f = slurp (argv[2]); svd::KitImage k;
        if (! svd::kitRead (f, atoi (argv[4]), k, &err) || ! svd::kitWrite (f, atoi (argv[5]), k, &err)) { puts (err.c_str()); return 1; }
        spit (argv[3], f); return 0;
    }
    if (argc == 4 && ! strcmp (argv[1], "spore"))
    {
        Bytes f = slurp (argv[2]); svd::KitImage k;
        if (! svd::kitRead (f, 2, k, &err)) { puts (err.c_str()); return 1; }   // "909 Techno 1"
        setName (k.common.data(), "SPORE KIT 1");
        setName (k.pad[0].data(), "SPORE KICK");
        k.pad[0][0x0F] = 52; k.pad[0][0x0E] = 120;     // coarse tune, level
        k.pad[3][0x0F] = 64; k.pad[3][0x12] = 50;      // pad 4 coarse, pan
        if (! svd::kitWrite (f, 3, k, &err)) { puts (err.c_str()); return 1; }
        spit (argv[3], f); return 0;
    }
    puts ("bad arguments"); return 2;
}
