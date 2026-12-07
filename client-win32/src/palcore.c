/* Splitweb Win32 client: 8-bit palette rules without Windows (palcore.h). */
#include <string.h>
#include "palcore.h"

static const unsigned char ref_lo[10][3] = {
    { 0, 0, 0 }, { 128, 0, 0 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 0, 128 },
    { 128, 0, 128 }, { 0, 128, 128 }, { 192, 192, 192 }, { 192, 220, 192 }, { 166, 202, 240 } };
static const unsigned char ref_hi[10][3] = {
    { 255, 251, 240 }, { 160, 160, 164 }, { 128, 128, 128 }, { 255, 0, 0 }, { 0, 255, 0 },
    { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 } };

static void set(pc_rgb *e, int r, int g, int b)
{
    e->r = (unsigned char)r;
    e->g = (unsigned char)g;
    e->b = (unsigned char)b;
}

void pc_standin(pc_rgb out[PC_N], const pc_rgb *statics)
{
    int i, n = 0, r, g, b;
    for (i = 0; i < 10; i++, n++)
        set(&out[n], ref_lo[i][0], ref_lo[i][1], ref_lo[i][2]);
    for (r = 0; r < 6; r++)
        for (g = 0; g < 6; g++)
            for (b = 0; b < 6; b++, n++)
                set(&out[n], 51 * r, 51 * g, 51 * b);
    for (i = 1; i <= 20; i++, n++) {
        int v = (i * 512 + 21) / 42;   /* round(i * 256 / 21) */
        set(&out[n], v, v, v);
    }
    for (i = 0; i < 10; i++, n++)
        set(&out[n], ref_hi[i][0], ref_hi[i][1], ref_hi[i][2]);
    if (statics) {
        for (i = 0; i < 10; i++) {
            out[i] = statics[i];
            out[246 + i] = statics[10 + i];
        }
    }
}

int pc_identity(pc_rgb out[PC_N], const pc_rgb *halftone, int n_halftone, const pc_rgb statics[PC_STATIC])
{
    int i;
    if (!halftone || n_halftone != PC_N) {
        pc_standin(out, statics);
        return 0;
    }
    memcpy(out, halftone, sizeof(pc_rgb) * PC_N);
    for (i = 0; i < 10; i++) {
        out[i] = statics[i];
        out[246 + i] = statics[10 + i];
    }
    return 1;
}

int pc_nearest(const pc_rgb pal[PC_N], int r, int g, int b)
{
    long best = 0x7FFFFFFFL, d;
    int i, k = 0;
    for (i = 0; i < PC_N; i++) {
        int dr = pal[i].r - r, dg = pal[i].g - g, db = pal[i].b - b;
        d = (long)dr * dr + (long)dg * dg + (long)db * db;
        if (d < best) {
            best = d;
            k = i;
            if (!d)
                break;
        }
    }
    return k;
}

void pc_cache_reset(pc_cache *c)
{
    unsigned long resets = c->resets;
    memset(c, 0, sizeof(*c));
    c->resets = resets + 1;
}

int pc_cache_get(pc_cache *c, const pc_rgb pal[PC_N], int r, int g, int b)
{
    unsigned long key = 0x01000000UL | ((unsigned long)(r & 255) << 16) | ((unsigned)(g & 255) << 8)
                        | (unsigned)(b & 255);
    unsigned h = (unsigned)((key * 2654435761UL) >> 16) & (PC_CACHE_SLOTS - 1);
    int k;
    while (c->key[h]) {
        if (c->key[h] == key) {
            c->hits++;
            return c->idx[h];
        }
        h = (h + 1) & (PC_CACHE_SLOTS - 1);
    }
    c->misses++;
    k = pc_nearest(pal, r & 255, g & 255, b & 255);
    if (c->n >= PC_CACHE_FILL) {
        /* full: start again (the slot found is free after the clear) */
        memset(c->key, 0, sizeof(c->key));
        c->n = 0;
        c->clears++;
    }
    c->key[h] = key;
    c->idx[h] = (unsigned char)k;
    c->n++;
    return k;
}

static int same(const pc_rgb *a, const pc_rgb *b)
{
    return a->r == b->r && a->g == b->g && a->b == b->b;
}

int pc_correspond(const pc_rgb decl[PC_N], const pc_rgb sys[PC_N], const unsigned char raw[PC_N], int *strict)
{
    int i, ok = 0, st = 0;
    for (i = 0; i < PC_N; i++) {
        ok += same(&sys[raw[i]], &decl[i]);
        st += raw[i] == i;
    }
    if (strict)
        *strict = st;
    return ok;
}

int pc_same_entries(const pc_rgb decl[PC_N], const pc_rgb sys[PC_N])
{
    int i, n = 0;
    for (i = 0; i < PC_N; i++)
        n += same(&decl[i], &sys[i]);
    return n;
}

int pc_table(int session_identity, unsigned long session_gen, unsigned long palette_gen, int verified)
{
    return session_identity && session_gen == palette_gen && palette_gen != 0 && verified ? PC_TABLE_INDEX
                                                                                        : PC_TABLE_COLOURS;
}
