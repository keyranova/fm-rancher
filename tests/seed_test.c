/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's summoning (firmware/src/seed.h): a phrase gives the same monster every time, in any key, at any
 * tempo, with ordinary timing wobble; the mode picks the family; the secret shapes are found. */
#include <stdio.h>
#include "../firmware/src/seed.h"

static int fails;
static void check(int ok, const char *what) { printf("seed: %-72s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

/* a phrase: notes and beats (1 = a short gap, 2 = a long one ...), played at a tempo (ms a beat), transposed,
 * with each gap off by up to +-jitter percent */
static uint32_t rnd = 12345u;
static monster_seed_t play(const uint8_t *notes, const uint8_t *beats, uint32_t n, int32_t transpose,
                           uint32_t ms_beat, uint32_t jitter, int *ok)
{
    summon_t s;
    monster_seed_t m = {0};
    uint32_t i, t = 1000;
    summon_reset(&s);
    for (i = 0; i < n; i++) {
        summon_add(&s, (uint32_t)((int32_t)notes[i] + transpose), t);
        if (i + 1u < n) {
            int32_t g = (int32_t)(beats[i] * ms_beat), j = 0;
            if (jitter) j = (int32_t)(seed_next(&rnd) % (2u * jitter + 1u)) - (int32_t)jitter;
            t += (uint32_t)(g + g * j / 100);
        }
    }
    *ok = summon_read(&s, &m) == 0;
    return m;
}
#define PLAY(nt, bt, tr, ms, jit, okp) play(nt, bt, sizeof nt, tr, ms, jit, okp)

/* C D E C | E F G - (a children's-song shape of our own), ending on C */
static const uint8_t TUNE[]   = {60, 62, 64, 60, 64, 65, 67, 64, 62, 60};
static const uint8_t TUNE_B[] = {1, 1, 1, 1, 1, 1, 2, 1, 1, 1};
static const uint8_t TUNE_B2[] = {1, 2, 1, 1, 1, 1, 1, 1, 2, 1};

static int same(monster_seed_t a, monster_seed_t b)
{
    return a.seed == b.seed && a.family == b.family && a.root == b.root;
}

static uint32_t family_of(const uint8_t *notes, uint32_t n)
{
    static const uint8_t even[SUMMON_MAX] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    int ok;
    monster_seed_t m = play(notes, even, n, 0, 300, 0, &ok);
    return ok ? m.family : 255u;
}

int main(void)
{
    int ok, all;
    uint32_t i, kept, fam_kept;
    monster_seed_t a, b;

    a = PLAY(TUNE, TUNE_B, 0, 300, 0, &ok);
    check(ok, "a 10-note phrase summons");
    b = PLAY(TUNE, TUNE_B, 0, 300, 0, &ok);
    check(same(a, b), "the same phrase again: the same monster");
    printf("      seed %08x  family %s  root %u\n", (unsigned)a.seed, FAMILY_NAME[a.family], a.root);
    check(a.family == FAM_HOUND && a.root == 0, "it is in C major, ending on C: a Hound, root C");

    all = 1;
    for (i = 1; i < 12; i++) {
        b = PLAY(TUNE, TUNE_B, (int32_t)i - 6, 300, 0, &ok);
        all &= ok && b.seed == a.seed && b.family == a.family && b.root == (uint8_t)((i + 6u) % 12u);
    }
    check(all, "transposed to all 12 keys: the same seed and family, the root moves with it");

    all = 1;
    for (i = 120; i <= 900; i += 60) {
        b = PLAY(TUNE, TUNE_B, 0, i, 0, &ok);
        all &= same(a, b);
    }
    check(all, "from 120 to 900 ms a beat: the same monster");

    kept = fam_kept = 0;
    for (i = 0; i < 1000; i++) {
        b = PLAY(TUNE, TUNE_B, 0, 250 + i % 400u, 10, &ok);
        kept += same(a, b);
        fam_kept += b.family == a.family;
    }
    check(kept == 1000, "timing off by up to 10 % on every gap: always the same monster");
    kept = fam_kept = 0;
    for (i = 0; i < 1000; i++) {
        b = PLAY(TUNE, TUNE_B, 0, 250 + i % 400u, 25, &ok);
        kept += same(a, b);
        fam_kept += b.family == a.family;
    }
    printf("      timing off by up to 25 %%: %u of 1000 the same monster, %u the same family\n",
           (unsigned)kept, (unsigned)fam_kept);
    check(fam_kept == 1000, "timing off by up to 25 %: always the same family");

    b = PLAY(TUNE, TUNE_B2, 0, 300, 0, &ok);
    check(b.seed != a.seed && b.family == a.family, "the same notes, the long notes elsewhere: another monster, same family");
    {
        static const uint8_t other[] = {60, 62, 64, 60, 64, 65, 67, 65, 62, 60};
        b = PLAY(other, TUNE_B, 0, 300, 0, &ok);
        check(b.seed != a.seed, "one note changed: another monster");
    }

    {   /* the modes, each scale walked up from its tonic and back to it (the same white keys, mostly) */
        static const uint8_t lyd[] = {65, 67, 69, 71, 72, 69, 67, 65};
        static const uint8_t ion[] = {60, 62, 64, 65, 67, 64, 62, 60};
        static const uint8_t dor[] = {62, 64, 65, 67, 69, 71, 72, 69, 65, 62};
        static const uint8_t mix[] = {67, 69, 71, 72, 74, 76, 77, 74, 71, 67};
        static const uint8_t aeo[] = {57, 59, 60, 62, 64, 65, 67, 64, 60, 57};
        static const uint8_t phr[] = {64, 65, 67, 69, 71, 72, 74, 71, 67, 65, 64};
        static const uint8_t loc[] = {59, 60, 62, 64, 65, 67, 69, 65, 62, 60, 59};
        check(family_of(lyd, sizeof lyd) == FAM_SPRITE, "F Lydian, ending on F: a Sprite");
        check(family_of(ion, sizeof ion) == FAM_HOUND, "C Ionian, ending on C: a Hound");
        check(family_of(dor, sizeof dor) == FAM_WISP, "D Dorian, ending on D: a Wisp");
        check(family_of(mix, sizeof mix) == FAM_ROAMER, "G Mixolydian, ending on G: a Roamer");
        check(family_of(aeo, sizeof aeo) == FAM_SHADE, "A Aeolian, ending on A: a Shade");
        check(family_of(phr, sizeof phr) == FAM_BEAST, "E Phrygian, ending on E: a Beast");
        check(family_of(loc, sizeof loc) == FAM_HEX, "B Locrian, ending on B: a Hex");
    }
    {
        static const uint8_t wild[] = {60, 67, 62, 69, 64, 71, 66, 61, 68, 63, 70, 65};
        check(family_of(wild, sizeof wild) == FAM_WILD, "notes that fit no mode: Wild");
    }

    {   /* the secret shapes */
        static const uint8_t drone[] = {60, 60, 60, 60};
        static const uint8_t glitch[] = {64, 60, 61, 62, 63, 64, 65, 67};
        static const uint8_t dream[] = {60, 62, 64, 66, 68, 66};
        static const uint8_t mirror[] = {60, 64, 67, 72, 67, 64, 60};
        static const uint8_t metro[] = {60, 62, 64, 65, 67, 69, 71, 72, 71, 69, 67, 65, 64, 62, 60, 60};
        check(family_of(drone, sizeof drone) == FAM_DRONE, "one note repeated: a Drone");
        check(family_of(glitch, sizeof glitch) == FAM_GLITCH, "a chromatic run of 6: a Glitch");
        check(family_of(dream, sizeof dream) == FAM_DREAMER, "a whole-tone scale: a Dreamer");
        check(family_of(mirror, sizeof mirror) == FAM_MIRROR, "the same backwards: a Mirror");
        check(family_of(metro, sizeof metro) == FAM_METRONOME, "16 notes, all gaps the same: a Metronome");
        {
            static const uint8_t uneven[] = {1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1};
            b = play(metro, uneven, sizeof metro, 0, 300, 0, &ok);
            check(b.family == FAM_HOUND, "the same 16 notes with one long gap: no Metronome, a Hound");
        }
    }

    {   /* capture */
        summon_t s;
        monster_seed_t m;
        summon_reset(&s);
        summon_add(&s, 60, 0);
        summon_add(&s, 62, 300);
        check(summon_read(&s, &m) == -1, "two notes: the shrine is silent");
        summon_reset(&s);
        summon_add(&s, 67, 1000); summon_add(&s, 60, 1010); summon_add(&s, 64, 1020);   /* a chord */
        summon_add(&s, 62, 1300); summon_add(&s, 64, 1600);
        check(s.n == 3 && s.note[0] == 60, "a chord counts as its lowest note");
        summon_reset(&s);
        for (i = 0; i < 20; i++) summon_add(&s, 60 + i % 5u, i * 200u);
        check(s.n == SUMMON_MAX, "only the first 16 notes count");
    }

    {   /* different tunes, different monsters: 200 random phrases, no two seeds the same */
        static uint32_t seen[200];
        uint32_t j, dup = 0;
        for (i = 0; i < 200; i++) {
            uint8_t nt[12], bt[12];
            for (j = 0; j < 12; j++) { nt[j] = (uint8_t)(53 + seed_next(&rnd) % 27u); bt[j] = (uint8_t)(1 + seed_next(&rnd) % 2u); }
            seen[i] = play(nt, bt, 12, 0, 250, 0, &ok).seed;
            for (j = 0; j < i; j++) dup += seen[j] == seen[i];
        }
        check(dup == 0, "200 random 12-note phrases: 200 different seeds");
    }

    printf(fails ? "seed: %d FAILED\n" : "seed: all ok\n", fails);
    return fails != 0;
}
