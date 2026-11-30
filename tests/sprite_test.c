/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's looks and names (firmware/src/sprite.h): 32 monsters on one sheet (build/host/sprites.ppm, 8 x 4,
 * each family in turn, a row of colours per root under it), and over 2000 seeds a family: one symmetric body in one
 * piece, two eyes with face around them, the same monster from the same seed, names of 3..8 capitals. */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/sprite.h"

static int fails;
static void check(int ok, const char *what) { printf("sprite: %-70s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

#define SC 6u                                   /* pixels a cell: 96 x 96, as on the FM-1 */
#define TILE 120u
#define SW (8u * TILE)
#define SH (4u * TILE)
static uint8_t sheet[SH][SW][3];

static int symmetric(const sprite_t *s)
{
    uint32_t y, x;
    for (y = 0; y < SP_N; y++)
        for (x = 0; x < 8u; x++)
            if (((s->row[y] >> x) & 1u) != ((s->row[y] >> (15u - x)) & 1u)) return 0;
    return 1;
}
static int one_piece(const sprite_t *s)         /* sp_largest leaves one: count again */
{
    sprite_t t = *s;
    sp_largest(&t);
    return !memcmp(&t, s, sizeof t);
}

int main(void)
{
    uint32_t i, fam, k, x, y;
    uint32_t rnd = 2026u;
    char name[16];

    for (i = 0; i < 32u; i++) {                 /* the sheet */
        monster_seed_t m;
        sprite_t s;
        uint8_t pal[SP_NCOL][3];
        uint32_t ox = (i & 7u) * TILE + (TILE - 16u * SC) / 2u, oy = (i >> 3) * TILE + 6u;
        m.seed = seed_next(&rnd); m.family = (uint8_t)(i % FAM_COUNT); m.root = (uint8_t)(seed_next(&rnd) % 12u);
        sprite_make(&s, &m);
        sprite_palette(m.family, m.root, pal);
        monster_name(&m, name);
        printf("      %2u %-10s %-9s root %2u  %3u cells\n", i, FAMILY_NAME[m.family], name, m.root, sp_count(&s));
        for (y = 0; y < 16u * SC; y++)
            for (x = 0; x < 16u * SC; x++) {
                uint32_t c = sprite_pixel(&s, x, y, SC, 0);
                memcpy(sheet[oy + y][ox + x], pal[c], 3);
            }
        for (k = 0; k < 12u; k++) {             /* under it: its body in all 12 roots */
            uint8_t p2[SP_NCOL][3];
            sprite_palette(m.family, k, p2);
            for (y = 0; y < 6u; y++)
                for (x = 0; x < 7u; x++) memcpy(sheet[oy + 16u * SC + 6u + y][ox + k * 8u + x], p2[SP_BODY], 3);
        }
    }
    {
        FILE *f = fopen("build/host/sprites.ppm", "wb");
        if (f) { fprintf(f, "P6 %u %u 255\n", SW, SH); fwrite(sheet, 1, sizeof sheet, f); fclose(f); }
        printf("      (the sheet: build/host/sprites.ppm)\n");
    }

    {   /* every family, 2000 seeds */
        uint32_t sym = 1, piece = 1, eyes = 1, size = 1, names = 1, same = 1, mirror_pal = 1, fallback = 0;
        uint32_t lo = 999, hi = 0;
        static uint16_t seen[FAM_COUNT * 2000u][SP_N];
        uint32_t dup = 0, nseen = 0, fam_dup[FAM_COUNT] = {0}, fam_fb[FAM_COUNT] = {0};
        for (fam = 0; fam < FAM_COUNT; fam++)
            for (k = 0; k < 2000u; k++) {
                monster_seed_t m;
                sprite_t s, s2;
                uint32_t n, len;
                char n2[16];
                m.seed = seed_next(&rnd); m.family = (uint8_t)fam; m.root = (uint8_t)(k % 12u);
                sprite_make(&s, &m);
                sprite_make(&s2, &m);
                monster_name(&m, name);
                monster_name(&m, n2);
                same &= !memcmp(&s, &s2, sizeof s) && !strcmp(name, n2);
                sym &= (uint32_t)symmetric(&s);
                piece &= (uint32_t)one_piece(&s);
                n = sp_count(&s);
                if (n < lo) lo = n;
                if (n > hi) hi = n;
                size &= n >= 36u;
                eyes &= sprite_cell(&s, s.eye_x, s.eye_y) == SP_EYE && sprite_cell(&s, 15 - s.eye_x, s.eye_y) == SP_EYE &&
                        sp_at(&s, s.eye_x, s.eye_y - 1) && sp_at(&s, s.eye_x - 1, s.eye_y) && s.eye_x < 7u;
                for (len = 0; name[len]; len++) names &= name[len] >= 'A' && name[len] <= 'Z';
                names &= len >= 3u && len <= 8u;
                if (fam == FAM_MIRROR)
                    for (x = 0; x < len / 2u; x++) mirror_pal &= name[x] == name[len - 1u - x];
                {
                    uint32_t fb = s.row[2] == 0x03C0u && s.row[7] == 0x7FFEu && s.row[14] == 0x03C0u;
                    fallback += fb; fam_fb[fam] += fb;
                }
                for (x = 0; x < nseen && memcmp(seen[x], s.row, sizeof s.row); x++) {}
                if (x < nseen) { dup++; fam_dup[fam]++; }
                else memcpy(seen[nseen++], s.row, sizeof s.row);
            }
        printf("      26000 monsters: %u to %u cells, %u looks alike, %u from the fallback blob\n", lo, hi, dup, fallback);
        for (fam = 0; fam < FAM_COUNT; fam++)
            printf("      %-10s %4u alike  %4u blob\n", FAMILY_NAME[fam], fam_dup[fam], fam_fb[fam]);
        check(same, "the same seed: the same look and name");
        check(sym, "every body mirrored left to right");
        check(piece, "every body in one piece");
        check(size, "every body 36 cells at least");
        check(eyes, "two eyes each, with face above and beside them");
        check(names, "names: 3..8 letters, A-Z");
        check(mirror_pal, "a Mirror's name reads the same backwards");
        check(dup < 260u, "under 1 % of 26000 look alike");
        check(fallback < 260u, "under 1 % fall back to the round blob");
    }

    printf(fails ? "sprite: %d FAILED\n" : "sprite: all ok\n", fails);
    return fails != 0;
}
