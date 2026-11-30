/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's drums (firmware/src/drums.h): each hit of the starter kit, and of a kit with each extra, as a WAV
 * (build/host/drum-*.wav, to listen to); every hit of every kit at the level the instruments' voices have (one voice
 * at velocity 127 peaks 6000 .. 10000: tests/engines_test.c's range), ending; the same seed the same kit, another
 * seed another; KNOB 1-4; the closed hat chokes the open one; a Drummer's cry is a fill from its rhythm. */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/drums.h"

static int fails;
static void check(int ok, const char *what) { printf("drums: %-70s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

#define MAXF (44100u * 4u)
static int32_t buf[2u * MAXF];

static void write_wav(const char *name, const int32_t *b, uint32_t frames)
{
    FILE *f = fopen(name, "wb");
    uint32_t i, bytes = frames * 4u, v[] = {16, 0x00020001u, 44100u, 44100u * 4u, 0x00100004u};
    if (!f) return;
    fwrite("RIFF", 1, 4, f); i = 36u + bytes; fwrite(&i, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); fwrite(v, 4, 5, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (i = 0; i < 2u * frames; i++) {
        int32_t s = b[i] > 32767 ? 32767 : b[i] < -32767 ? -32767 : b[i];
        int16_t h = (int16_t)s;
        fwrite(&h, 2, 1, f);
    }
    fclose(f);
}
static int32_t peak(const int32_t *b, uint32_t frames)
{
    uint32_t i;
    int32_t pk = 0;
    for (i = 0; i < 2u * frames; i++) { int32_t a = b[i] < 0 ? -b[i] : b[i]; if (a > pk) pk = a; }
    return pk;
}

/* one hit of a kit at vel, rendered until it ends (or MAXF); its frames */
static uint32_t hit(const dr_kit_t *k, uint32_t s, uint32_t vel, int32_t *b)
{
    static dr_voice_t v[DR_N];
    uint32_t f = 0;
    memset(v, 0, sizeof v);
    memset(b, 0, sizeof buf);
    dr_hit(&v[s], vel);
    while (f + 256u <= MAXF && (f == 0 || dr_busy(v))) {
        dr_render(v, k, b + 2u * f, 256u, 32767);
        f += 256u;
    }
    return f;
}

static uint32_t seed_with_extra(uint32_t want)
{
    uint32_t x = 1u;
    for (;;) {
        dr_kit_t k;
        uint32_t s = seed_next(&x);
        dr_kit_make(&k, s, 0, 0);
        if (k.extra == want) return s;
    }
}

int main(void)
{
    static const char *const FILE_NAME[DR_N] = {"kick", "snare", "hat", "openhat", "extra"};
    dr_kit_t kit;
    uint32_t s, f, i, e;
    char name[96], what[128];

    dr_kit_make(&kit, 0, 0, 0);                 /* the starter kit */
    printf("      starter kit   hit       peak   length\n");
    for (s = 0; s < DR_N; s++) {
        f = hit(&kit, s, 127, buf);
        snprintf(name, sizeof name, "build/host/drum-starter-%s.wav", FILE_NAME[s]);
        write_wav(name, buf, f);
        printf("                    %-8s %6d  %4u ms\n", s == DR_EXTRA ? DR_EXTRA_NAME[kit.extra] : DR_NAME[s], peak(buf, f), f * 10u / 441u);
        snprintf(what, sizeof what, "starter %s: at an instrument's level (6000 .. 10000), it ends in 2 s", DR_NAME[s]);
        check(peak(buf, f) >= 6000 && peak(buf, f) <= 10000 && f <= 2u * 44100u, what);
    }
    check(kit.extra == 0u, "the starter kit's extra hit is a clap");
    for (e = 0; e < 3u; e++) {                  /* a kit with each extra */
        uint32_t sd = seed_with_extra(e);
        dr_kit_make(&kit, sd, 7, 0);
        f = hit(&kit, DR_EXTRA, 127, buf);
        snprintf(name, sizeof name, "build/host/drum-%s.wav", DR_EXTRA_NAME[e]);
        for (i = 0; name[i]; i++) if (name[i] >= 'A' && name[i] <= 'Z') name[i] = (char)(name[i] | 0x20);
        write_wav(name, buf, f);
        printf("      %-9s     peak %6d  %4u ms\n", DR_EXTRA_NAME[e], peak(buf, f), f * 10u / 441u);
        snprintf(what, sizeof what, "a %s kit's extra hit: at an instrument's level, it ends", DR_EXTRA_NAME[e]);
        check(peak(buf, f) >= 6000 && peak(buf, f) <= 10000 && f <= 2u * 44100u, what);
    }
    {   /* a groove on the starter kit, to listen to: kick, hat, snare, hat ... and the open hat choked */
        static dr_voice_t v[DR_N];
        static const uint8_t GROOVE[16] = {0x05, 0x04, 0x04, 0x04, 0x06, 0x04, 0x01, 0x08, 0x05, 0x04, 0x01, 0x04, 0x16, 0x04, 0x10, 0x08};
        uint32_t step, sixteenth = 5512u;
        dr_kit_make(&kit, 0, 0, 0);
        memset(v, 0, sizeof v);
        memset(buf, 0, sizeof buf);
        for (step = 0; step < 32u; step++) {
            for (s = 0; s < DR_N; s++) if (GROOVE[step & 15u] >> s & 1u) dr_hit(&v[s], 110);
            for (f = 0; f < sixteenth; f += 256u) {
                uint32_t n = sixteenth - f < 256u ? sixteenth - f : 256u;
                dr_render(v, &kit, buf + 2u * (step * sixteenth + f), n, 32767);
            }
        }
        write_wav("build/host/drum-groove.wav", buf, 32u * sixteenth);
        printf("      a groove on the starter kit: peak %d (build/host/drum-groove.wav)\n", peak(buf, 32u * sixteenth));
        check(peak(buf, 32u * sixteenth) < 32767, "a groove on the starter kit never clips");
    }

    {   /* 600 seeds x every root: every hit at the level, ending; the same seed the same kit, others differ */
        uint32_t x = 99u, ok = 1, same = 1, differ = 0, kinds = 0;
        int32_t lo = 1 << 30, hi = 0;
        dr_kit_t first;
        for (i = 0; i < 600u; i++) {
            uint32_t sd = seed_next(&x);
            dr_kit_t a, b;
            dr_kit_make(&a, sd, i % 12u, 0);
            dr_kit_make(&b, sd, i % 12u, 0);
            same &= !memcmp(&a, &b, sizeof a);
            if (!i) first = a;
            differ += memcmp(&a.snd[DR_SNARE], &first.snd[DR_SNARE], sizeof a.snd[0]) != 0;
            kinds |= 1u << a.extra;
            for (s = 0; s < DR_N; s++) {
                int32_t pk;
                f = hit(&a, s, 127, buf);
                pk = peak(buf, f);
                if (pk < lo) lo = pk;
                if (pk > hi) hi = pk;
                ok &= pk >= 6000 && pk <= 10000 && f <= 2u * 44100u;
            }
        }
        printf("      600 kits, every hit at velocity 127: peaks %d .. %d\n", lo, hi);
        check(ok, "600 seeded kits: every hit at an instrument's level, and it ends");
        check(same, "the same seed: the same kit");
        check(differ >= 590u && kinds == 7u, "other seeds: other kits, with all three extras");
    }
    {   /* the kick is tuned to the root: C below G */
        dr_kit_t c, g;
        dr_kit_make(&c, 1234u, 0, 0);
        dr_kit_make(&g, 1234u, 7, 0);
        check(c.snd[DR_KICK].inc_lo < g.snd[DR_KICK].inc_lo, "a Drummer's kick is tuned to its root");
    }
    {   /* KNOB 1-4 all the way, both ways: still at the level; TUNE up is higher, DECAY up is longer */
        static const int8_t K[8][4] = {{16, 0, 0, 0}, {-16, 0, 0, 0}, {0, 16, 0, 0}, {0, -16, 0, 0},
                                       {0, 0, 16, 0}, {0, 0, -16, 0}, {0, 0, 0, 16}, {0, 0, 0, -16}};
        dr_kit_t k0, k;
        uint32_t ok = 1, j, f0;
        dr_kit_make(&k0, 0, 0, 0);
        for (j = 0; j < 8u; j++) {
            dr_kit_make(&k, 777u, 3, K[j]);
            for (s = 0; s < DR_N; s++) { f = hit(&k, s, 127, buf); ok &= peak(buf, f) >= 6000 && peak(buf, f) <= 10000; }
        }
        check(ok, "KNOB 1-4 turned all the way either way: every hit still at the level");
        dr_kit_make(&k, 0, 0, K[0]);
        check(k.snd[DR_KICK].inc_lo > k0.snd[DR_KICK].inc_lo, "KNOB 1 (TUNE) up: the kick higher");
        f0 = hit(&k0, DR_OHAT, 127, buf);
        dr_kit_make(&k, 0, 0, K[2]);
        f = hit(&k, DR_OHAT, 127, buf);
        check(f > f0, "KNOB 2 (DECAY) up: the open hat longer");
    }
    {   /* the closed hat chokes the open one */
        static dr_voice_t v[DR_N];
        int32_t open_tail, choked_tail;
        dr_kit_make(&kit, 0, 0, 0);
        memset(v, 0, sizeof v); memset(buf, 0, sizeof buf);
        dr_hit(&v[DR_OHAT], 127);
        for (f = 0; f < 44100u; f += 256u) dr_render(v, &kit, buf + 2u * f, 256u, 32767);
        open_tail = peak(buf + 2u * 13230u, 4410u);   /* 300..400 ms */
        memset(v, 0, sizeof v); memset(buf, 0, sizeof buf);
        dr_hit(&v[DR_OHAT], 127);
        for (f = 0; f < 44100u; f += 256u) {
            if (f == 4352u) dr_hit(&v[DR_CHAT], 1);   /* ~100 ms in, a closed hat (barely heard) */
            dr_render(v, &kit, buf + 2u * f, 256u, 32767);
        }
        choked_tail = peak(buf + 2u * 13230u, 4410u);
        check(open_tail > 500 && choked_tail < open_tail / 20, "a closed hat chokes the open hat");
    }
    {   /* a Drummer's cry: a fill from the rhythm tapped */
        static dr_voice_t v[DR_N];
        static dr_cry_t cp;
        summon_t sm;
        monster_seed_t m;
        cry_t c;
        static const uint16_t T[7] = {0, 250, 500, 625, 750, 1000, 1500};   /* a rhythm on one key */
        uint32_t hits = 0, seen = 0;
        summon_reset(&sm);
        for (i = 0; i < 7u; i++) { summon_add(&sm, 62, 1000u + T[i]); summon_release(&sm, 62, 1060u + T[i]); }
        check(summon_read(&sm, &m) == 0 && m.family == FAM_DRUMMER, "a rhythm on one key: a Drummer");
        cry_make_drum(&c, &sm, &m);
        dr_kit_make(&kit, m.seed, m.root, 0);
        memset(v, 0, sizeof v); memset(&cp, 0, sizeof cp); memset(buf, 0, sizeof buf);
        dr_cry_start(&cp, &c, 2756u);           /* a 32nd at 120 BPM */
        for (f = 0; f + 256u <= MAXF && (f == 0 || dr_cry_busy(&cp, v)); f += 256u) {
            dr_cry_render(&cp, v, &kit, buf + 2u * f, 256u, 32767);
            if (cp.trig != seen) { hits += cp.trig - seen; seen = cp.trig; }
        }
        write_wav("build/host/drum-cry.wav", buf, f);
        printf("      a Drummer's cry: %u taps of its rhythm, %u hits, %u ms, peak %d\n", c.n, hits, f * 10u / 441u, peak(buf, f));
        check(c.n >= 3u && c.n <= CRY_MAX && hits > 2u * c.n && peak(buf, f) > 6000 && peak(buf, f) < 32767 && f < MAXF,
              "its cry: a fill of its taps, twice and an ending, audible, unclipped, ending");
        {
            uint8_t q[SUMMON_MAX];
            uint32_t ok = 1, st;
            summon_gaps(&sm, q);
            for (st = 0; st + c.n <= sm.n; st++) {   /* the cry's gaps are a run of the phrase's (the last may end it) */
                ok = 1;
                for (i = 0; i + 1u < c.n; i++) ok &= ((uint8_t)c.note[i] & 15u) == q[st + i];
                if (ok) break;
            }
            check(ok, "its cry's gaps are the tapped rhythm's");
        }
    }

    printf(fails ? "drums: %d FAILED\n" : "drums: all ok\n", fails);
    return fails != 0;
}
