/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: a monster's look and name, rebuilt from its seed (nothing of it is stored). A 16 x 16 grid: the seed
 * fills the left half inside a body shape its family sets, the right half mirrors it (mirrored random grids read as
 * creatures), two smoothing passes make noise a body, the largest piece is kept, two eyes go where there is face
 * around them. Colours from the root (the hue) and the family (how bright, how saturated, the eyes).
 *
 *   sprite_make(&s, &m)                 the grid and the eyes
 *   sprite_cell(&s, x, y)               SP_BG, SP_BODY, SP_SHADE, SP_LIGHT, SP_LINE, SP_EYE: what a cell is
 *   sprite_pixel(&s, px, py, scale, blink)   the same with the pupils, at scale pixels a cell
 *   sprite_palette(family, root, rgb)   the 7 colours, 8-bit RGB
 *   monster_name(&m, name)              2-3 syllables, A-Z, 3..8 letters (FONT_L has capitals only)
 *
 * tests/sprite_test.c draws 32 to build/host/sprites.png. Never reorder the draws from the generator: it would
 * change every monster's look (SPRITE_VER says which generator a record was made with). */
#ifndef SPRITE_H
#define SPRITE_H
#include <stdint.h>
#include "seed.h"

#define SPRITE_VER 1u
#define SP_N 16u                                /* cells a side */
enum { SP_BG, SP_BODY, SP_SHADE, SP_LIGHT, SP_LINE, SP_EYE, SP_PUPIL, SP_NCOL };

typedef struct {
    uint16_t row[SP_N];                         /* bit x: cell (x, y) is body */
    uint8_t eye_x, eye_y;                       /* the left eye; the right one at SP_N - 1 - eye_x */
} sprite_t;

/* a family's body: the half-width and half-height of its envelope (cells), its centre row, how full it is (/256),
 * smoothing passes, a ragged foot (legs, tendrils), a box instead of an oval, also mirrored top to bottom */
typedef struct { uint8_t rx, ry, cy, density, passes, ragged, boxy, vmirror; } sp_shape_t;
static const sp_shape_t SP_SHAPE[FAM_COUNT] = {
    {5, 5, 8, 168, 2, 0, 0, 0},                 /* SPRITE   small, round */
    {6, 6, 8, 188, 2, 1, 0, 0},                 /* HOUND    sturdy, on legs */
    {4, 7, 7, 150, 2, 1, 0, 0},                 /* WISP     tall, thin, trailing */
    {7, 5, 9, 172, 2, 1, 0, 0},                 /* ROAMER   long, low */
    {6, 7, 7, 150, 2, 1, 0, 0},                 /* SHADE    a ragged hem */
    {7, 6, 9, 208, 2, 1, 0, 0},                 /* BEAST    wide, heavy */
    {6, 6, 8, 158, 1, 0, 0, 0},                 /* HEX      spiky (one pass) */
    {6, 6, 8, 176, 2, 0, 0, 0},                 /* WILD     (the seed moves it all further) */
    {7, 7, 8, 228, 2, 0, 0, 0},                 /* DRONE    a full round blob */
    {7, 7, 8, 176, 1, 0, 0, 0},                 /* GLITCH   noise, smoothed once */
    {5, 7, 7, 160, 2, 0, 0, 0},                 /* DREAMER  a tall cloud */
    {6, 6, 8, 150, 1, 0, 0, 1},                 /* MIRROR   the same upside down */
    {4, 7, 8, 200, 2, 0, 1, 0},                 /* METRONOME a box */
    {7, 6, 9, 196, 2, 1, 1, 0},                 /* DRUMMER  a drum on legs */
};

static uint32_t sp_rand(uint32_t *rng, uint32_t n) { return ((seed_next(rng) >> 16) * n) >> 16; }   /* 0..n-1 */
static int sp_at(const sprite_t *s, int32_t x, int32_t y)
{
    return x >= 0 && y >= 0 && x < (int32_t)SP_N && y < (int32_t)SP_N && (s->row[y] >> x & 1u);
}
static uint32_t sp_count(const sprite_t *s)
{
    uint32_t y, n = 0, r;
    for (y = 0; y < SP_N; y++)
        for (r = s->row[y]; r; r &= r - 1u) n++;
    return n;
}

/* keep the largest 4-connected piece */
static void sp_largest(sprite_t *s)
{
    static uint8_t mark[SP_N * SP_N], stack[SP_N * SP_N];
    uint32_t i, best = 0, best_id = 0, id = 0;
    for (i = 0; i < SP_N * SP_N; i++) mark[i] = 0;
    for (i = 0; i < SP_N * SP_N; i++) {
        uint32_t sp = 0, size = 0;
        if (mark[i] || !sp_at(s, (int32_t)(i & 15u), (int32_t)(i >> 4))) continue;
        id++;
        mark[i] = (uint8_t)id; stack[sp++] = (uint8_t)i;
        while (sp) {
            uint32_t c = stack[--sp], k;
            int32_t cx = (int32_t)(c & 15u), cy = (int32_t)(c >> 4);
            static const int8_t DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
            size++;
            for (k = 0; k < 4u; k++) {
                int32_t nx = cx + DX[k], ny = cy + DY[k];
                uint32_t ni = (uint32_t)(ny * 16 + nx);
                if (sp_at(s, nx, ny) && !mark[ni]) { mark[ni] = (uint8_t)id; stack[sp++] = (uint8_t)ni; }
            }
        }
        if (size > best) { best = size; best_id = id; }
    }
    for (i = 0; i < SP_N * SP_N; i++)
        if (mark[i] != best_id) s->row[i >> 4] &= (uint16_t)~(1u << (i & 15u));
}

/* the eyes: the highest row where an eye cell has body left, right and above it; nearer the middle first */
static int sp_eyes(sprite_t *s)
{
    static const uint8_t PREF[3] = {2, 1, 3};   /* columns out from the middle */
    uint32_t y, k;
    for (y = 1; y < 11u; y++)
        for (k = 0; k < 3u; k++) {
            int32_t x = 7 - PREF[k];
            if (sp_at(s, x, (int32_t)y) && sp_at(s, x - 1, (int32_t)y) && sp_at(s, x + 1, (int32_t)y) &&
                sp_at(s, x, (int32_t)y - 1) && sp_at(s, x, (int32_t)y + 1)) {
                s->eye_x = (uint8_t)x; s->eye_y = (uint8_t)y;
                return 1;
            }
        }
    return 0;
}

static void sp_mirror(sprite_t *s)              /* the left half onto the right */
{
    uint32_t y, x;
    for (y = 0; y < SP_N; y++) {
        uint16_t r = s->row[y] & 0xFFu;
        for (x = 0; x < 8u; x++)
            if (r >> x & 1u) r |= (uint16_t)(1u << (15u - x));
        s->row[y] = r;
    }
}

static void sp_try(sprite_t *s, const sp_shape_t *sh, uint32_t *rng)
{
    sprite_t t;
    uint32_t x, y, p;
    int32_t rx = sh->rx, ry = sh->ry, cy = sh->cy, dens = sh->density;
    rx += (int32_t)sp_rand(rng, 3u) - 1;        /* each monster its own build */
    ry += (int32_t)sp_rand(rng, 3u) - 1;
    cy += (int32_t)sp_rand(rng, 3u) - 1;
    dens += (int32_t)sp_rand(rng, 33u) - 16;
    rx = rx < 3 ? 3 : rx > 7 ? 7 : rx;
    ry = ry < 3 ? 3 : ry > 7 ? 7 : ry;
    if (cy - ry < 1) cy = ry + 1;
    if (cy + ry > 14) cy = 14 - ry;
    for (y = 0; y < SP_N; y++) {
        s->row[y] = 0;
        for (x = 0; x < 8u; x++) {
            int32_t dx = 2 * (7 - (int32_t)x) + 1, dy = 2 * ((int32_t)y - cy), a = 2 * rx + 1, b = 2 * ry + 1;
            int32_t e = sh->boxy ? (dx * 64 / a > dy * 64 / b ? dx * 64 / a : (dy < 0 ? -dy : dy) * 64 / b)
                                 : (dx * dx * 4096) / (a * a) + (dy * dy * 4096) / (b * b);   /* 0 centre .. 4096 rim */
            int32_t lim = sh->boxy ? 64 : 4096, edge = sh->boxy ? 44 : 2400;
            p = e <= edge ? (uint32_t)dens : e <= lim ? (uint32_t)dens / 2u : 6u;
            if (sp_rand(rng, 256u) < p) s->row[y] |= (uint16_t)(1u << x);
        }
    }
    if (sh->vmirror)
        for (y = 0; y < 8u; y++) s->row[15u - y] = s->row[y];      /* the top half, upside down below */
    sp_mirror(s);
    for (p = 0; p < sh->passes; p++) {           /* a cell lives with 3 neighbours, is born with 5 */
        t = *s;
        for (y = 0; y < SP_N; y++)
            for (x = 0; x < SP_N; x++) {
                int32_t i, j, n = 0, on = sp_at(&t, (int32_t)x, (int32_t)y);
                for (j = -1; j <= 1; j++)
                    for (i = -1; i <= 1; i++)
                        if ((i || j) && sp_at(&t, (int32_t)x + i, (int32_t)y + j)) n++;
                if ((on && n >= 3) || (!on && n >= 5)) s->row[y] |= (uint16_t)(1u << x);
                else s->row[y] &= (uint16_t)~(1u << x);
            }
    }
    if (sh->ragged) {                           /* the lowest rows: legs or tendrils, every other pair of columns */
        uint32_t lo = 15, ph = sp_rand(rng, 2u);
        while (lo && !s->row[lo]) lo--;
        for (y = lo > 1u ? lo - 1u : lo; y <= lo; y++)
            for (x = 0; x < 8u; x++)
                if (((x >> 1) & 1u) == ph) s->row[y] &= (uint16_t)~(1u << x | 1u << (15u - x));
    }
    if (sh->density < 220u && !sh->boxy) {     /* extras, on the left half (mirrored after): ears or an antenna, arms */
        uint32_t top = 0, bot = 15, xl, f = sp_rand(rng, 16u);
        while (top < 15u && !s->row[top]) top++;
        while (bot && !s->row[bot]) bot--;
        if (top >= 3u && (f & 3u) == 1u) {      /* ears: two cells up from the top's outer edge */
            for (xl = 0; xl < 8u && !(s->row[top] >> xl & 1u); xl++) {}
            if (xl < 7u) { s->row[top - 1u] |= (uint16_t)(1u << xl); s->row[top - 2u] |= (uint16_t)(1u << xl); }
        } else if (top >= 3u && (f & 3u) == 2u && (s->row[top] >> 7 & 1u)) {   /* an antenna with a knob */
            s->row[top - 1u] |= 1u << 7;
            s->row[top - 2u] |= 3u << 6;
        }
        if (f & 4u) {                           /* arms: out from the middle row, raised */
            uint32_t ym = (top + bot) >> 1;
            for (xl = 0; xl < 8u && !(s->row[ym] >> xl & 1u); xl++) {}
            if (xl >= 3u && xl < 8u && ym >= 2u) { s->row[ym] |= (uint16_t)(1u << (xl - 1u)); s->row[ym - 1u] |= (uint16_t)(1u << (xl - 2u)); }
        }
        sp_mirror(s);
    }
    for (y = 0; y < SP_N; y++) s->row[y] &= 0x7FFEu;   /* a column of room for the outline each side */
    s->row[0] = s->row[15] = 0;
    sp_largest(s);                              /* (a body split down the middle keeps one half: */
    for (y = 0; y < SP_N; y++) {                /*  only what its mirror image also has stays, then the largest again) */
        uint16_t r = s->row[y], m = 0;
        for (x = 0; x < SP_N; x++)
            if (r >> x & 1u) m |= (uint16_t)(1u << (15u - x));
        s->row[y] = r & m;
    }
    sp_largest(s);
}

static void sprite_make(sprite_t *s, const monster_seed_t *m)
{
    uint32_t rng = m->seed ^ 0x5B17E5A1u, tries;
    sp_shape_t sh = SP_SHAPE[m->family < FAM_COUNT ? m->family : FAM_WILD];
    if (!rng) rng = 1;
    if (m->family == FAM_WILD) {                /* anything: its own shape */
        sh.rx = (uint8_t)(4u + sp_rand(&rng, 4u));
        sh.ry = (uint8_t)(4u + sp_rand(&rng, 4u));
        sh.density = (uint8_t)(140u + sp_rand(&rng, 70u));
        sh.ragged = (uint8_t)sp_rand(&rng, 2u);
    }
    for (tries = 0; tries < 8u; tries++) {
        sp_try(s, &sh, &rng);
        if (sp_count(s) >= 36u && sp_eyes(s)) return;
    }
    {   /* (8 misses: a round body, the eyes in it) */
        static const uint16_t BLOB[SP_N] = {0, 0, 0x03C0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x7FFE, 0x7FFE, 0x7FFE,
                                            0x3FFC, 0x3FFC, 0x1FF8, 0x0FF0, 0x03C0, 0};
        uint32_t y;
        for (y = 0; y < SP_N; y++) s->row[y] = BLOB[y];
        sp_eyes(s);
    }
}

static uint32_t sprite_cell(const sprite_t *s, int32_t x, int32_t y)
{
    if (sp_at(s, x, y)) {
        if (y == s->eye_y && (x == s->eye_x || x == (int32_t)SP_N - 1 - s->eye_x)) return SP_EYE;
        if (!sp_at(s, x, y + 1)) return SP_SHADE;   /* the underside */
        if (!sp_at(s, x, y - 1)) return SP_LIGHT;   /* the top, lit */
        return SP_BODY;
    }
    if (sp_at(s, x - 1, y) || sp_at(s, x + 1, y) || sp_at(s, x, y - 1) || sp_at(s, x, y + 1)) return SP_LINE;
    return SP_BG;
}

/* a pixel at scale (2..16) pixels a cell: the eyes get a pupil, low and toward the middle; shut, a line */
static uint32_t sprite_pixel(const sprite_t *s, uint32_t px, uint32_t py, uint32_t scale, int blink)
{
    uint32_t cx = px / scale, cy = py / scale, lx = px - cx * scale, ly = py - cy * scale;
    uint32_t c = sprite_cell(s, (int32_t)cx, (int32_t)cy);
    if (c != SP_EYE) return c;
    if (blink) return ly >= scale / 2u - 1u && ly <= scale / 2u ? SP_LINE : SP_BODY;
    if (ly >= scale / 2u && (cx < 8u ? lx >= scale / 2u : lx < scale - scale / 2u)) return SP_PUPIL;
    return SP_EYE;
}

/* ---- colours: the root's hue (C red, a twelfth of the wheel a semitone), the family's light and colour */
typedef struct { uint8_t sat, val, eye_r, eye_g, eye_b; } sp_look_t;
static const sp_look_t SP_LOOK[FAM_COUNT] = {
    {120, 250, 255, 255, 255},                  /* SPRITE   pastel */
    {170, 220, 255, 255, 255},                  /* HOUND */
    {100, 235, 200, 240, 255},                  /* WISP     pale, blue-white eyes */
    {190, 215, 255, 255, 230},                  /* ROAMER */
    { 60, 150, 255,  80,  80},                  /* SHADE    grey, red eyes */
    {230, 190, 255, 200,  60},                  /* BEAST    deep, amber eyes */
    {200, 170, 255, 240,  60},                  /* HEX      yellow eyes */
    {255, 230, 255, 255, 255},                  /* WILD     loud */
    { 40, 120, 255, 160,  60},                  /* DRONE */
    {255, 255,  80, 255,  80},                  /* GLITCH   green eyes */
    { 90, 245, 255, 220, 255},                  /* DREAMER */
    { 20, 235, 120, 200, 255},                  /* MIRROR   silver */
    {150, 200, 255, 255, 255},                  /* METRONOME */
    {210, 235, 255, 240, 200},                  /* DRUMMER  bright, warm eyes */
};
static void sp_hsv(uint32_t h, uint32_t s, uint32_t v, uint8_t *rgb)   /* h 0..359, s v 0..255 */
{
    uint32_t sec = h / 60u, f = (h - sec * 60u) * 255u / 60u;
    uint32_t p = v * (255u - s) / 255u, q = v * (255u - s * f / 255u) / 255u, t = v * (255u - s * (255u - f) / 255u) / 255u;
    uint32_t r = v, g = t, b = p;
    switch (sec) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    rgb[0] = (uint8_t)r; rgb[1] = (uint8_t)g; rgb[2] = (uint8_t)b;
}
static void sprite_palette(uint32_t family, uint32_t root, uint8_t rgb[SP_NCOL][3])
{
    const sp_look_t *l = &SP_LOOK[family < FAM_COUNT ? family : FAM_WILD];
    uint32_t h = (root % 12u) * 30u, i;
    for (i = 0; i < 3u; i++) rgb[SP_BG][i] = 0;
    sp_hsv(h, l->sat, l->val, rgb[SP_BODY]);
    sp_hsv(h, l->sat, l->val * 160u / 255u, rgb[SP_SHADE]);
    sp_hsv(h, l->sat * 140u / 255u, l->val + (255u - l->val) / 2u, rgb[SP_LIGHT]);
    sp_hsv(h, l->sat, l->val / 4u, rgb[SP_LINE]);
    rgb[SP_EYE][0] = l->eye_r; rgb[SP_EYE][1] = l->eye_g; rgb[SP_EYE][2] = l->eye_b;
    rgb[SP_PUPIL][0] = rgb[SP_PUPIL][1] = rgb[SP_PUPIL][2] = 16;
}

/* ---- names: 2 or 3 syllables from the family's table (Wild: from all of them), capitals, 3..8 letters */
static const char *const SP_SYL[8][8] = {
    {"LI", "PI", "FEE", "NIM", "SOL", "RIA", "TWI", "VEL"},     /* SPRITE */
    {"BO", "RUF", "GAR", "DUN", "TOK", "BAR", "MUN", "KO"},     /* HOUND */
    {"WI", "SHI", "LO", "FEN", "MIR", "SU", "YAL", "NE"},       /* WISP */
    {"ZAK", "RO", "JIN", "DAZ", "KAI", "VO", "LUK", "TAM"},     /* ROAMER */
    {"MOR", "NYX", "UL", "GRE", "SOM", "VAI", "ESH", "DRA"},    /* SHADE */
    {"GRO", "KRA", "ZUL", "BRU", "TAR", "GOR", "RAK", "DOM"},   /* BEAST */
    {"XA", "VEX", "ZIR", "QOL", "THE", "IX", "KUR", "ORB"},     /* HEX */
    {"MO", "PA", "TI", "NU", "KE", "RA", "SO", "BI"},           /* (the secrets' second syllables) */
};
static const char *const SP_SECRET[5] = {"OMM", "ERR", "SLUM", "", "TIK"};   /* DRONE GLITCH DREAMER (MIRROR) METRONOME */
static const char *const SP_DRUM[8] = {"BA", "DUM", "TSS", "KA", "BOP", "RAT", "TUM", "PAK"};   /* DRUMMER: as it sounds */

static void monster_name(const monster_seed_t *m, char *name)   /* name: 9 bytes at least */
{
    uint32_t rng = m->seed ^ 0xA11CE5EDu, n = 0, k, i, last = 99, fam = m->family < FAM_COUNT ? m->family : FAM_WILD;
    char *p = name;
    if (!rng) rng = 1;
    if (fam == FAM_DRUMMER) {                   /* 2 or 3 drum sounds */
        k = 2u + sp_rand(&rng, 2u);
        for (i = 0; i < k; i++) {
            uint32_t pick = sp_rand(&rng, 8u);
            const char *syl;
            if (pick == last) pick = (pick + 1u) & 7u;
            last = pick;
            syl = SP_DRUM[pick];
            for (n = 0; syl[n]; n++) {}
            if ((uint32_t)(p - name) + n > 8u) break;
            while (*syl) *p++ = *syl++;
        }
        *p = 0;
        return;
    }
    if (fam >= FAM_DRONE && fam != FAM_MIRROR) {               /* a secret: its sound, then a syllable */
        const char *a = SP_SECRET[fam - FAM_DRONE], *b = SP_SYL[7][sp_rand(&rng, 8u)];
        if (fam == FAM_METRONOME) b = "TAK";
        while (*a) *p++ = *a++;
        while (*b) *p++ = *b++;
        *p = 0;
        return;
    }
    if (fam == FAM_MIRROR) {                    /* the same backwards: 2 syllables, then them reversed */
        const char *a = SP_SYL[sp_rand(&rng, 7u)][sp_rand(&rng, 8u)], *b = SP_SYL[sp_rand(&rng, 7u)][sp_rand(&rng, 8u)];
        char half[8];
        uint32_t h = 0;
        while (*a && h < 4u) half[h++] = *a++;
        while (*b && h < 4u) half[h++] = *b++;
        for (i = 0; i < h; i++) *p++ = half[i];
        for (i = h - 1u; i-- > 0u;) *p++ = half[i];
        *p = 0;
        return;
    }
    k = 2u + sp_rand(&rng, 2u);                 /* 2 or 3 syllables */
    for (i = 0; i < k; i++) {
        uint32_t row = fam == FAM_WILD ? sp_rand(&rng, 7u) : fam, pick = sp_rand(&rng, 8u);
        const char *syl;
        if (row * 8u + pick == last) pick = (pick + 1u) & 7u;  /* no syllable twice in a row */
        last = row * 8u + pick;
        syl = SP_SYL[row][pick];
        for (n = 0; syl[n]; n++) {}
        if ((uint32_t)(p - name) + n > 8u) break;
        while (*syl) *p++ = *syl++;
    }
    *p = 0;
}

#endif
