/* fontbake.c - PC tool: bake TTF fonts into one XenonFin font pack (.xfp).
 *
 * Usage: fontbake out.xfp sizes W:font.ttf [W:font.ttf ...]
 *   sizes  comma list of pixel em sizes, e.g. 14,16,18,20,24,28,32,40
 *   W      weight id 0..3 (0 regular, 1 medium, 2 bold, 3 extra bold)
 *
 * Every number in the file is LITTLE-ENDIAN; the console reads it byte by
 * byte (it is big-endian). Layout:
 *   "XFP1" u32 count
 *   per font: u8 weight, u8 size, i16 ascent, i16 descent, i16 lineHeight,
 *             u16 glyphs, u16 kerns, u16 atlasW, u16 atlasH,
 *             glyphs x { u16 cp, u16 x, u16 y, u8 w, u8 h, i8 xoff, i8 yoff,
 *                        i16 advance*16 },
 *             kerns  x { u16 left, u16 right, i16 adjust*16 },
 *             atlasW*atlasH coverage bytes (L8)
 * Glyph rasters come from stb_truetype (public domain, third_party/stb).
 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/stb/stb_truetype.h"

#define MAX_CP 512
#define ATLAS_W 512
#define PAD 2

static int g_cps[MAX_CP];
static int g_symbol;   /* symbol-encoded font (cmap 3,0): glyphs live at 0xF000 + cp */
static int g_cpCount;

static void AddRange(int a, int b) { int c; for (c = a; c <= b && g_cpCount < MAX_CP; ++c) g_cps[g_cpCount++] = c; }

static void Put8(FILE* f, int v) { fputc(v & 255, f); }
static void Put16(FILE* f, int v) { Put8(f, v); Put8(f, v >> 8); }
static void Put32(FILE* f, int v) { Put16(f, v); Put16(f, v >> 16); }

static unsigned char* LoadFile(const char* path)
{
    FILE* f = fopen(path, "rb");
    long n;
    unsigned char* data;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    data = (unsigned char*)malloc(n);
    fread(data, 1, n, f);
    fclose(f);
    return data;
}

typedef struct { int cp, glyph, x, y, w, h, xoff, yoff; float adv; unsigned char* bmp; } Glyph;

static int BakeOne(FILE* out, stbtt_fontinfo* font, int weight, int size)
{
    static Glyph g[MAX_CP];
    int n = 0, i, j, kerns = 0, atlasH, penX = PAD, penY = PAD, rowH = 0;
    int ascent, descent, lineGap;
    unsigned char* atlas;
    float scale = stbtt_ScaleForMappingEmToPixels(font, (float)size);
    long kernPos;
    stbtt_GetFontVMetrics(font, &ascent, &descent, &lineGap);
    for (i = 0; i < g_cpCount; ++i)
    {
        int gi = stbtt_FindGlyphIndex(font, g_symbol && g_cps[i] < 256 ? 0xF000 + g_cps[i] : g_cps[i]);
        int advW, lsb;
        if (gi == 0 && g_cps[i] != 32) continue;          /* font lacks it */
        g[n].cp = g_cps[i];
        g[n].glyph = gi;
        stbtt_GetGlyphHMetrics(font, gi, &advW, &lsb);
        g[n].adv = advW * scale;
        g[n].bmp = stbtt_GetGlyphBitmap(font, scale, scale, gi, &g[n].w, &g[n].h,
                                        &g[n].xoff, &g[n].yoff);
        if (g[n].w > 255 || g[n].h > 255) { fprintf(stderr, "glyph too big\n"); return 0; }
        ++n;
    }
    /* shelf packing, tallest first is not needed at these sizes */
    for (i = 0; i < n; ++i)
    {
        if (penX + g[i].w + PAD > ATLAS_W) { penX = PAD; penY += rowH + PAD; rowH = 0; }
        g[i].x = penX; g[i].y = penY;
        penX += g[i].w + PAD;
        if (g[i].h > rowH) rowH = g[i].h;
    }
    atlasH = penY + rowH + PAD;
    atlasH = (atlasH + 31) & ~31;                       /* LIN textures: 32-row aligned */
    atlas = (unsigned char*)calloc(ATLAS_W, atlasH);
    for (i = 0; i < n; ++i)
    {
        int y;
        for (y = 0; y < g[i].h; ++y)
            memcpy(atlas + (g[i].y + y) * ATLAS_W + g[i].x, g[i].bmp + y * g[i].w, g[i].w);
    }
    Put8(out, weight); Put8(out, size);
    Put16(out, (int)floor(ascent * scale + 0.5f));
    Put16(out, (int)floor(descent * scale - 0.5f));
    Put16(out, (int)floor((ascent - descent + lineGap) * scale + 0.5f));
    Put16(out, n);
    kernPos = ftell(out);
    Put16(out, 0);                                       /* patched below */
    Put16(out, ATLAS_W); Put16(out, atlasH);
    for (i = 0; i < n; ++i)
    {
        Put16(out, g[i].cp); Put16(out, g[i].x); Put16(out, g[i].y);
        Put8(out, g[i].w); Put8(out, g[i].h); Put8(out, g[i].xoff); Put8(out, g[i].yoff);
        Put16(out, (int)floor(g[i].adv * 16.0f + 0.5f));
    }
    for (i = 0; i < n; ++i)
        for (j = 0; j < n; ++j)
        {
            int k = stbtt_GetGlyphKernAdvance(font, g[i].glyph, g[j].glyph);
            int k16 = (int)floor(k * scale * 16.0f + (k < 0 ? -0.5f : 0.5f));
            if (k16 <= -4 || k16 >= 4) { Put16(out, g[i].cp); Put16(out, g[j].cp); Put16(out, k16); ++kerns; }
        }
    fwrite(atlas, 1, ATLAS_W * atlasH, out);
    {
        long end = ftell(out);
        fseek(out, kernPos, SEEK_SET); Put16(out, kerns); fseek(out, end, SEEK_SET);
    }
    printf("  weight %d size %2d: %3d glyphs, %4d kerns, atlas %dx%d\n", weight, size, n, kerns,
           ATLAS_W, atlasH);
    for (i = 0; i < n; ++i) stbtt_FreeBitmap(g[i].bmp, NULL);
    free(atlas);
    return 1;
}

int main(int argc, char** argv)
{
    int sizes[32], sizeCount = 0, a, s, count = 0;
    char* p;
    FILE* out;
    if (argc < 4) { fprintf(stderr, "usage: fontbake out.xfp sizes W:font.ttf ...\n"); return 1; }
    AddRange(32, 126); AddRange(128, 159); AddRange(160, 383); /* ASCII, (symbol-font 0x80-0x9F), Latin-1, Latin Extended-A */
    AddRange(0x2013, 0x2014); AddRange(0x2018, 0x2019); AddRange(0x201C, 0x201D);
    AddRange(0x2022, 0x2022); AddRange(0x2026, 0x2026); AddRange(0x20AC, 0x20AC);
    AddRange(0x2122, 0x2122); AddRange(0x2190, 0x2193); AddRange(0x25B6, 0x25B6);
    for (p = strtok(argv[2], ","); p && sizeCount < 32; p = strtok(NULL, ",")) sizes[sizeCount++] = atoi(p);
    out = fopen(argv[1], "wb");
    if (!out) { fprintf(stderr, "cannot write %s\n", argv[1]); return 1; }
    fwrite("XFP1", 1, 4, out);
    Put32(out, 0);
    for (a = 3; a < argc; ++a)
    {
        stbtt_fontinfo font;
        int weight = argv[a][0] - '0';
        unsigned char* data = LoadFile(argv[a] + 2);
        g_symbol = 0;
        if (!data) { fprintf(stderr, "cannot load %s\n", argv[a] + 2); return 1; }
        if (!stbtt_InitFont(&font, data, stbtt_GetFontOffsetForIndex(data, 0)))
        {
            /* stb_truetype only accepts Unicode cmaps. Symbol fonts such as the
               XDK Convsym.ttf use (platform 3, encoding 0); point index_map at
               that subtable and look glyphs up at 0xF000 + code point. */
            stbtt_uint32 cmap = stbtt__find_table(data, font.fontstart, "cmap");
            int n, k;
            if (!cmap) { fprintf(stderr, "cannot load %s\n", argv[a] + 2); return 1; }
            n = ttUSHORT(data + cmap + 2);
            for (k = 0; k < n; ++k)
            {
                stbtt_uint32 rec = cmap + 4 + 8 * k;
                if (ttUSHORT(data + rec) == 3 && ttUSHORT(data + rec + 2) == 0)
                    font.index_map = cmap + ttULONG(data + rec + 4);
            }
            if (!font.index_map) { fprintf(stderr, "no usable cmap in %s\n", argv[a] + 2); return 1; }
            /* InitFont returns before reading this when no cmap matched. */
            font.indexToLocFormat = ttUSHORT(data + font.head + 50);
            g_symbol = 1;
            printf("symbol cmap (3,0)\n");
        }
        printf("%s\n", argv[a] + 2);
        for (s = 0; s < sizeCount; ++s) { if (!BakeOne(out, &font, weight, sizes[s])) return 1; ++count; }
        free(data);
    }
    fseek(out, 4, SEEK_SET); Put32(out, count);
    fclose(out);
    printf("wrote %s: %d fonts\n", argv[1], count);
    return 0;
}
