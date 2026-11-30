/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's ranch (firmware/src/ranch.h): 32 bytes a monster, 8 to a blob; a monster summoned again is found and
 * counted, not added twice; full is full; letting one go keeps the active one; a broken load starts fresh. */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/ranch.h"
#include "../firmware/src/store.h"
#include "../firmware/src/drums.h"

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
    {   /* a Drummer: summoned from a rhythm, kept with its cry (a fill's taps), found again, not a secret */
        ranch_t d;
        summon_t s;
        monster_seed_t m, back;
        cry_t dc, c2;
        static const uint16_t T[6] = {0, 250, 500, 625, 750, 1000};
        int i0;
        summon_reset(&s);
        for (i = 0; i < 6u; i++) summon_add(&s, 67, 2000u + T[i]);
        summon_read(&s, &m);
        cry_make_drum(&dc, &s, &m);
        ranch_clear(&d);
        check(m.family == FAM_DRUMMER && !ranch_found(&d, FAM_DRUMMER), "a rhythm: a Drummer, the first (none kept before)");
        i0 = ranch_add(&d, &m, &dc, 1);
        check(i0 == 0 && ranch_found(&d, FAM_DRUMMER) && !ranch_found(&d, FAM_DRONE), "kept: a Drummer has been found (and nothing else)");
        {
            ranch_t t = d;
            ranch_check(&t);
            check(!memcmp(&t, &d, sizeof t), "a ranch with a Drummer passes the check");
        }
        rec_seed(&d.m[0], &back);
        rec_cry(&d.m[0], &c2);
        check(back.seed == m.seed && back.family == FAM_DRUMMER && c2.n == dc.n && !memcmp(c2.note, dc.note, dc.n),
              "its record gives back its seed and its cry, hit for hit");
        summon_reset(&s);                       /* the same rhythm on another key, a little faster */
        for (i = 0; i < 6u; i++) summon_add(&s, 62, 9000u + T[i] * 9u / 10u);
        summon_read(&s, &back);
        check(ranch_find(&d, &back) == -1 && back.seed == m.seed, "on another key: the same rhythm, another root, another Drummer");
        summon_reset(&s);
        for (i = 0; i < 6u; i++) summon_add(&s, 79, 9000u + T[i] * 9u / 10u);   /* G an octave up: the same one */
        summon_read(&s, &back);
        check(ranch_find(&d, &back) == 0, "on G an octave up: the same Drummer again, found");
        {
            summon_t h;
            monster_seed_t dr;
            cry_t hc;
            summon_reset(&h); summon_add(&h, 60, 0); summon_release(&h, 60, 2600);
            summon_read(&h, &dr);
            cry_make(&hc, &h, &dr);
            check(dr.family == FAM_DRONE && ranch_add(&d, &dr, &hc, 1) == 1 && d.m[1].cry_n == 3u && ranch_found(&d, FAM_DRONE),
                  "a Drone from one held note: kept, its cry 3 notes (the check keeps it)");
            ranch_check(&d);
            check(d.count == 2u, "... and the ranch passes the check with it");
        }
    }
    printf(fails ? "ranch: %d FAILED\n" : "ranch: all ok\n", fails);
    return fails != 0;
}
