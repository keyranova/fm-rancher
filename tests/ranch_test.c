/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's ranch (firmware/src/ranch.h): 32 bytes a monster, 8 to a blob; a monster summoned again is found and
 * counted, not added twice; full is full; letting one go keeps the active one; a broken load starts fresh. */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/ranch.h"
#include "../firmware/src/store.h"

static int fails;
static void check(int ok, const char *what) { printf("ranch: %-70s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

static monster_seed_t mk(uint32_t seed, uint32_t fam, uint32_t root)
{
    monster_seed_t m = {seed, (uint8_t)fam, (uint8_t)root, (uint8_t)(fam < 7u ? fam : 1u), 0};
    return m;
}

int main(void)
{
    ranch_t r;
    cry_t c = {{0, 2, 4, 5, 7}, 4};
    monster_seed_t a = mk(0x1234u, FAM_HOUND, 0), b = mk(0x1234u, FAM_HOUND, 4), s = mk(0x99u, FAM_MIRROR, 2);
    uint32_t i;

    check(sizeof(monster_rec_t) == 32u && sizeof(ranch_t) <= SECTOR_MAX, "a monster is 32 bytes; the ranch fits a blob");
    ranch_clear(&r);
    check(ranch_add(&r, &a, &c, 1) == 0 && r.count == 1u && r.m[0].cry_n == 4u && r.m[0].born == 1u, "the first one: in place 0");
    check(ranch_find(&r, &a) == 0, "summoned again: found");
    check(ranch_find(&r, &b) == -1, "the same tune in another key: another monster");
    for (i = 0; i < 20u; i++) ranch_again(&r, 0);
    check(r.m[0].again == AGAIN_MAX, "summoned again 20 times: counted to 9");
    check(ranch_add(&r, &s, &c, 1) == 1 && (r.secrets >> (FAM_MIRROR - FAM_DRONE) & 1u), "a secret: kept, and marked found");
    while (r.count < RANCH_MAX) { monster_seed_t x = mk(0x1000u + r.count, FAM_SHADE, r.count); ranch_add(&r, &x, &c, 1); }
    {
        monster_seed_t x = mk(0xFFFFu, FAM_BEAST, 3);
        check(ranch_add(&r, &x, &c, 1) == -1 && r.count == RANCH_MAX, "the ninth: the ranch is full");
    }
    r.active = 5;
    {
        uint32_t seed5 = r.m[5].seed;
        ranch_remove(&r, 2);
        check(r.count == 7u && r.active == 4u && r.m[r.active].seed == seed5, "letting one go before the active one: still the same one active");
        ranch_remove(&r, 4);
        check(r.active == 4u && r.count == 6u, "letting the active one go: the next one moves into its place");
        r.active = 5;
        ranch_remove(&r, 5);
        check(r.active == 4u && r.count == 5u, "letting the last one go while active: the one before it");
    }
    {
        ranch_t t = r;
        ranch_check(&t);
        check(!memcmp(&t, &r, sizeof t), "a good ranch passes the check unchanged");
        t.m[1].family = 77;
        ranch_check(&t);
        check(t.count == 0u && t.ver == RANCH_VER, "a broken one: a fresh ranch");
        t = r; t.ver = 9;
        ranch_check(&t);
        check(t.count == 0u, "another version: a fresh ranch");
        t = r; t.m[0].ofs[2] = 40; t.active = 7;
        ranch_check(&t);
        check(t.m[0].ofs[2] == 0 && t.active == 0u && t.count == r.count, "a knob out of range, an active past the end: fixed, the rest kept");
    }
    {
        monster_seed_t m;
        cry_t c2;
        rec_seed(&r.m[0], &m);
        rec_cry(&r.m[0], &c2);
        check(m.seed == a.seed && m.family == a.family && m.root == a.root && c2.n == c.n && !memcmp(c2.note, c.note, c.n),
              "a record gives back its seed and its cry");
    }
    printf(fails ? "ranch: %d FAILED\n" : "ranch: all ok\n", fails);
    return fails != 0;
}
