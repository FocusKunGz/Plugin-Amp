#include "wdlstring.h"
#include "wdlutf8.h"
#include "heapbuf.h"
#include "wdlendian.h"
#include <string>
#include <vector>
#include <fstream>
#include <iterator>
#include <cstdio>
#include "fontinfo.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
int main(int c, char** a) { for (int k = 1; k < c; ++k) { std::ifstream f(a[k], std::ios::binary); std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), {}); printf("%s\n", a[k]);
  for (int i = 0;; ++i) { IFontInfo fi(d.data(), d.size(), i); if (!fi.IsValid()) { printf("  face %d: none\n", i); break; }
    stbtt_fontinfo t; const int o = stbtt_GetFontOffsetForIndex(d.data(), i); const int ok = stbtt_InitFont(&t, d.data(), o); printf("  face %d: '%s' '%s' em ratio %.3f; stb %d, glyph of lo ling %d, A %d\n", i, fi.GetFamily().Get(), fi.GetStyle().Get(), fi.GetHeightEMRatio(), ok, ok ? stbtt_FindGlyphIndex(&t, 0xE25) : -1, ok ? stbtt_FindGlyphIndex(&t, 'A') : -1); } } }
