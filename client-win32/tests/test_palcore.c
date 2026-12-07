/* Host test of src/palcore.c: the 8-bit palette rules (D-108). */
#include <stdio.h>
#include <string.h>
#include "palcore.h"

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL: %s\n", what);
    }
}

static int same(const pc_rgb *a, int r, int g, int b)
{
    return a->r == r && a->g == g && a->b == b;
}

int main(void)
{
    pc_rgb st[PC_N], id[PC_N], ht[PC_N], statics[PC_STATIC], sys[PC_N];
    unsigned char raw[PC_N];
    static pc_cache c;
    int i, strict, k;

    /* the stand-in of refclient/splitweb/palette.py */
    pc_standin(st, 0);
    check(same(&st[0], 0, 0, 0) && same(&st[9], 166, 202, 240), "stand-in: low statics");
    check(same(&st[10], 0, 0, 0) && same(&st[11], 0, 0, 51) && same(&st[225], 255, 255, 255), "stand-in: cube");
    check(same(&st[226], 12, 12, 12) && same(&st[245], 244, 244, 244), "stand-in: grays");
    check(same(&st[246], 255, 251, 240) && same(&st[255], 255, 255, 255), "stand-in: high statics");

    /* identity from a halftone palette: its entries, the system's statics */
    for (i = 0; i < PC_N; i++) {
        ht[i].r = (unsigned char)i;
        ht[i].g = (unsigned char)(255 - i);
        ht[i].b = (unsigned char)(i * 3);
    }
    for (i = 0; i < PC_STATIC; i++)
        statics[i].r = statics[i].g = statics[i].b = (unsigned char)(200 + i);
    check(pc_identity(id, ht, PC_N, statics) == 1, "identity: halftone used");
    check(same(&id[0], 200, 200, 200) && same(&id[9], 209, 209, 209), "identity: low statics from the system");
    check(same(&id[246], 210, 210, 210) && same(&id[255], 219, 219, 219), "identity: high statics from the system");
    check(same(&id[10], 10, 245, 30) && same(&id[245], 245, 10, 223), "identity: middle from the halftone");
    /* fallback: no halftone, or not 256 entries */
    check(pc_identity(id, 0, 0, statics) == 0, "identity: fallback without halftone");
    check(same(&id[0], 200, 200, 200) && same(&id[11], 0, 0, 51) && same(&id[255], 219, 219, 219),
          "identity: fallback = stand-in layout with system statics");
    check(pc_identity(id, ht, 20, statics) == 0, "identity: fallback with a short halftone");

    /* nearest: exact, first of duplicates, closest */
    pc_standin(st, 0);
    check(pc_nearest(st, 0, 0, 0) == 0, "nearest: black is entry 0 (first of duplicates)");
    check(pc_nearest(st, 255, 255, 255) == 225, "nearest: white is the cube's (first of duplicates)");
    check(pc_nearest(st, 50, 0, 1) == 46, "nearest: (50,0,1) -> cube (51,0,0)");
    check(pc_nearest(st, 166, 202, 240) == 9, "nearest: a static colour");

    /* cache: misses once per colour, hits afterwards, same answers */
    pc_cache_reset(&c);
    for (k = 0; k < 3; k++)
        for (i = 0; i < 64; i++)
            check(pc_cache_get(&c, st, i * 4, 255 - i * 4, i) == pc_nearest(st, i * 4, 255 - i * 4, i),
                  "cache: same index as the search");
    check(c.misses == 64 && c.hits == 128 && c.n == 64, "cache: 64 misses, 128 hits");
    /* overfill: clears and keeps answering correctly */
    for (i = 0; i < 1000; i++)
        check(pc_cache_get(&c, st, i & 255, (i >> 2) & 255, (i * 7) & 255)
                  == pc_nearest(st, i & 255, (i >> 2) & 255, (i * 7) & 255),
              "cache: correct across clears");
    check(c.clears >= 1 && c.n <= PC_CACHE_FILL, "cache: cleared when full, bounded");
    /* black (key would be 0 without the marker) is cached */
    pc_cache_reset(&c);
    pc_cache_get(&c, st, 0, 0, 0);
    pc_cache_get(&c, st, 0, 0, 0);
    check(c.misses == 1 && c.hits == 1, "cache: black is cached");
    check(c.resets >= 2, "cache: resets counted");

    /* correspondence: identity mapping */
    memcpy(sys, st, sizeof(sys));
    for (i = 0; i < PC_N; i++)
        raw[i] = (unsigned char)i;
    check(pc_correspond(st, sys, raw, &strict) == PC_N && strict == PC_N, "correspond: identity");
    check(pc_same_entries(st, sys) == PC_N, "same entries: identity");
    /* duplicates mapped to an earlier equal colour: colours still right */
    raw[225] = 255;     /* both white */
    check(pc_correspond(st, sys, raw, &strict) == PC_N && strict == PC_N - 1, "correspond: duplicate colour");
    /* a rearranged system palette (middle reversed), indices unchanged */
    for (i = 10; i < 246; i++)
        sys[i] = st[255 - i];
    for (i = 0; i < PC_N; i++)
        raw[i] = (unsigned char)i;
    k = pc_correspond(st, sys, raw, &strict);
    check(k < PC_N, "correspond: rearranged palette detected");
    check(pc_same_entries(st, sys) < PC_N, "same entries: rearranged");
    /* the same rearranged palette with the indices mapped by colour: right */
    for (i = 0; i < PC_N; i++)
        raw[i] = (unsigned char)pc_nearest(sys, st[i].r, st[i].g, st[i].b);
    check(pc_correspond(st, sys, raw, &strict) == PC_N, "correspond: colour-mapped indices");

    /* the table choice */
    check(pc_table(1, 3, 3, 1) == PC_TABLE_INDEX, "table: identity, same generation, verified");
    check(pc_table(1, 3, 3, 0) == PC_TABLE_COLOURS, "table: not verified");
    check(pc_table(1, 2, 3, 1) == PC_TABLE_COLOURS, "table: older generation");
    check(pc_table(0, 3, 3, 1) == PC_TABLE_COLOURS, "table: stand-in session");
    check(pc_table(1, 0, 0, 1) == PC_TABLE_COLOURS, "table: no palette");

    printf("palcore: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
