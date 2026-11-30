/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's voice (firmware/src/voice.h): each family's cry as a WAV (build/host/cry-<family>.wav, to listen to),
 * the patches inside their family's range, the cry made of the phrase with one note off, no clipping, and what the
 * FM costs against Dinghy's sine. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../firmware/src/voice.h"

static int fails;
static void check(int ok, const char *what) { printf("voice: %-70s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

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

static void summon(summon_t *s, monster_seed_t *m, const uint8_t *notes, uint32_t n)
{
    uint32_t i;
    summon_reset(s);
    for (i = 0; i < n; i++) summon_add(s, notes[i], 1000u + 300u * i);
    if (n == 1u) summon_release(s, notes[0], 3000u);   /* (one note: held) */
    summon_read(s, m);
}

/* the cry, rendered until it is silent; returns its frames */
static uint32_t render_cry(const summon_t *s, const monster_seed_t *m, cry_t *c, int32_t *b)
{
    static cry_play_t cp;
    fm_patch_t p;
    uint32_t f = 0;
    fm_patch_make(&p, m, 0);
    cry_make(c, s, m);
    memset(&cp, 0, sizeof cp);
    cry_start(&cp, c, &p, m->root);
    memset(b, 0, sizeof buf);
    while (f + 256u <= MAXF && (cry_busy(&cp) || f == 0)) {
        cry_render(&cp, &p, b + 2u * f, 256u, 32767);
        f += 256u;
    }
    return f;
}

static int32_t peak(const int32_t *b, uint32_t frames)
{
    uint32_t i;
    int32_t pk = 0;
    for (i = 0; i < 2u * frames; i++) { int32_t a = b[i] < 0 ? -b[i] : b[i]; if (a > pk) pk = a; }
    return pk;
}

/* brightness: the energy of the slope against the energy, x100000 (higher = more upper harmonics) */
static uint32_t brightness(const int32_t *b, uint32_t frames)
{
    double e = 0, d = 0;
    uint32_t i;
    for (i = 1; i < frames; i++) {
        double x = b[2u * i], dx = x - b[2u * i - 2u];
        e += x * x; d += dx * dx;
    }
    return e > 0 ? (uint32_t)(100000.0 * d / e) : 0;
}

/* the cry is a run of the phrase moved to another octave or key, with exactly one note 1..3 semitones off */
static int cry_from_phrase(const cry_t *c, const summon_t *s)
{
    uint32_t st, i, j;
    for (st = 0; st + c->n <= s->n; st++) {
        for (j = 0; j < c->n; j++) {            /* take note j as right: count the others that disagree */
            int32_t ofs = c->note[j] - (int32_t)s->note[st + j];
            uint32_t bad = 0, far = 0;
            for (i = 0; i < c->n; i++) {
                int32_t d = c->note[i] - (int32_t)s->note[st + i] - ofs;
                if (d) { bad++; if (d < -3 || d > 3) far = 1; }
            }
            if (bad == 1u && !far) return 1;
        }
    }
    return 0;
}

static const uint8_t TUNES[FAM_COUNT][16] = {    /* one phrase per family (seed_test.c's), 0 = the end */
    {65, 67, 69, 71, 72, 69, 67, 65},
    {60, 62, 64, 60, 64, 65, 67, 64, 62, 60},
    {62, 64, 65, 67, 69, 71, 72, 69, 65, 62},
    {67, 69, 71, 72, 74, 76, 77, 74, 71, 67},
    {57, 59, 60, 62, 64, 65, 67, 64, 60, 57},
    {64, 65, 67, 69, 71, 72, 74, 71, 67, 65, 64},
    {59, 60, 62, 64, 65, 67, 69, 65, 62, 60, 59},
    {60, 67, 62, 69, 64, 71, 66, 61, 68, 63, 70, 65},
    {60},                                       /* DRONE: one note, held 2 s */
    {64, 60, 61, 62, 63, 64, 65, 67},
    {60, 62, 64, 66, 68, 66},
    {60, 64, 67, 72, 67, 64, 60},
    {60, 62, 64, 65, 67, 69, 71, 72, 71, 69, 67, 65, 64, 62, 60, 60},
    {60, 60, 60, 60},                           /* DRUMMER: one key tapped (its cry is drums.h's; this is the FM's) */
};

static int in_range(uint32_t v, const uint16_t *lohi) { return v >= lohi[0] && v <= lohi[1]; }

int main(void)
{
    uint32_t f, i, k, ok_all, fam;
    summon_t s;
    monster_seed_t m;
    cry_t c;
    static int32_t again[2u * MAXF];
    uint32_t bright[FAM_COUNT];

    printf("      family     ratio  peak  growl  vib  cry notes  length   peak\n");
    for (fam = 0; fam < FAM_COUNT; fam++) {
        char name[64], what[96], low[16];
        fm_patch_t p;
        uint32_t n = 0;
        while (n < 16u && TUNES[fam][n]) n++;
        summon(&s, &m, TUNES[fam], n);
        fm_patch_make(&p, &m, 0);
        f = render_cry(&s, &m, &c, buf);
        for (i = 0; FAMILY_NAME[fam][i]; i++) low[i] = (char)(FAMILY_NAME[fam][i] | 0x20);
        low[i] = 0;
        snprintf(name, sizeof name, "build/host/fm-cry-%s.wav", low);
        write_wav(name, buf, f);
        printf("      %-10s %5.2f %5u %6u %4u %3u          %4u ms %6d\n", FAMILY_NAME[fam], p.ratio / 256.0,
               p.idx_peak, p.fb, p.vib_depth, c.n, f * 10u / 441u, peak(buf, f));
        snprintf(what, sizeof what, "%s: the phrase summons it, its cry is 3-5 notes, 0.3-3 s, audible, unclipped",
                 FAMILY_NAME[fam]);
        check(m.family == fam && c.n >= 3u && c.n <= 5u && f >= 13230u && f < 132300u && peak(buf, f) > 4000 &&
              peak(buf, f) <= 32767, what);
        snprintf(what, sizeof what, "%s: the cry is the phrase with one note a step off", FAMILY_NAME[fam]);
        if (fam == FAM_DRONE)                   /* (one note held: it twice, then a step off) */
            check(c.n == 3u && c.note[0] == c.note[1] && c.note[2] != c.note[0] && c.note[2] - c.note[0] <= 2 &&
                  c.note[0] - c.note[2] <= 2, what);
        else check(cry_from_phrase(&c, &s), what);
        memcpy(again, buf, sizeof buf);
        render_cry(&s, &m, &c, buf);
        snprintf(what, sizeof what, "%s: the cry again, sample for sample the same", FAMILY_NAME[fam]);
        check(!memcmp(again, buf, sizeof buf), what);
    }
    printf("      (the FM cries: build/host/fm-cry-*.wav)\n");
    for (fam = 0; fam < FAM_COUNT; fam++) {     /* brightness on one note (C4, 0.5 s), not in each family's register */
        fm_voice_t v;
        fm_patch_t p;
        uint32_t n = 0;
        while (n < 16u && TUNES[fam][n]) n++;
        summon(&s, &m, TUNES[fam], n);
        fm_patch_make(&p, &m, 0);
        memset(&v, 0, sizeof v);
        memset(buf, 0, sizeof buf);
        fm_note_on(&v, 60, 110);
        fm_render(&v, 1, &p, buf, 22050u, 65536u, 32767);
        bright[fam] = brightness(buf, 22050u);
    }
    printf("      brightness on C4:");
    for (fam = 0; fam < FAM_COUNT; fam++) printf(" %s %u", FAMILY_NAME[fam], bright[fam]);
    printf("\n");
    check(bright[FAM_BEAST] > bright[FAM_SHADE] && bright[FAM_HEX] > bright[FAM_WISP] && bright[FAM_SPRITE] > bright[FAM_SHADE],
          "on one note: a Beast brighter than a Shade, a Hex than a Wisp, a Sprite than a Shade");

    ok_all = 1;                                 /* any seed: the patch inside its family's range */
    for (fam = 0; fam < FAM_COUNT; fam++) {
        const fm_range_t *r = &FM_RANGE[fam];
        uint32_t x = 777u + fam, differ = 0;
        fm_patch_t first;
        for (k = 0; k < 2000u; k++) {
            fm_patch_t p;
            int ratio_ok = 0;
            m.seed = seed_next(&x); m.family = (uint8_t)fam;
            fm_patch_make(&p, &m, 0);
            if (!k) first = p;
            differ |= memcmp(&p, &first, sizeof p) != 0;
            for (i = 0; i < 4u; i++) ratio_ok |= r->ratio[i] == p.ratio;
            if (fam == FAM_WILD) for (i = 0; i < 8u; i++) ratio_ok |= FM_WILD_RATIO[i] == p.ratio;
            ok_all &= ratio_ok && in_range(p.idx_peak, r->peak) && p.idx_sus <= p.idx_peak && in_range(p.idx_decay, r->decay) &&
                      in_range(p.fb, r->fb) && in_range(p.attack, r->att) && in_range(p.release, r->rel) &&
                      in_range(p.vib_depth, r->vib) && in_range(p.cry_ms, r->cry_ms);
        }
        if (fam <= FAM_WILD) ok_all &= differ;  /* (a secret's range is mostly one point) */
    }
    check(ok_all, "2000 seeds a family: every patch inside its range, and they differ");

    {   /* KNOB 1-4 move inside the range, and only there */
        fm_patch_t p0, lo, hi;
        static const int8_t up[4] = {8, 8, 8, 8}, down[4] = {-8, -8, -8, -8};
        m.seed = 0x1234567u; m.family = FAM_BEAST;
        fm_patch_make(&p0, &m, 0); fm_patch_make(&lo, &m, down); fm_patch_make(&hi, &m, up);
        check(lo.idx_peak <= p0.idx_peak && hi.idx_peak >= p0.idx_peak && hi.idx_peak <= FM_RANGE[FAM_BEAST].peak[1] &&
              lo.fb <= p0.fb && hi.fb >= p0.fb && lo.ratio == p0.ratio && hi.cry_ms == p0.cry_ms,
              "KNOB 1-4: brightness, decay, growl, vibrato move, inside the range; the rest stays");
    }

    {   /* four notes at full velocity, every family: under full scale */
        int32_t worst = 0;
        for (fam = 0; fam < FAM_COUNT; fam++) {
            fm_voice_t v[4];
            fm_patch_t p;
            static const uint8_t chord[4] = {53, 57, 60, 64};
            memset(v, 0, sizeof v);
            m.seed = 99u + fam; m.family = (uint8_t)fam;
            fm_patch_make(&p, &m, 0);
            for (k = 0; k < 4u; k++) fm_note_on(&v[k], chord[k], 127);
            memset(buf, 0, sizeof buf);
            fm_render(v, 4, &p, buf, 44100u, 65536u, 32767);
            if (peak(buf, 44100u) > worst) worst = peak(buf, 44100u);
        }
        printf("      a 4-note chord at velocity 127: peak %d of 32767\n", worst);
        check(worst <= 32767, "a 4-note chord at velocity 127, every family: never clips");
    }

    {   /* the cost: 4 FM voices against Dinghy's 4 sines (the host's clock: only the ratio means anything) */
        fm_voice_t v[4];
        fm_patch_t p;
        clock_t t0;
        double t_fm, t_sine;
        uint32_t blk, ph[4] = {0}, inc[4];
        int32_t samp[4] = {0};
        volatile int32_t sink = 0, sgate = 11430, vol = 32767;
        memset(v, 0, sizeof v);
        m.seed = 4242u; m.family = FAM_BEAST;
        fm_patch_make(&p, &m, 0);
        for (k = 0; k < 4u; k++) { fm_note_on(&v[k], 53u + 4u * k, 127); inc[k] = fm_inc(53u + 4u * k); }
        t0 = clock();
        for (blk = 0; blk < 20000u; blk++) {
            memset(buf, 0, 2u * 256u * sizeof buf[0]);
            fm_render(v, 4, &p, buf, 256u, 65536u, 32767);
            sink += buf[blk & 255u];
        }
        t_fm = (double)(clock() - t0);
        t0 = clock();
        for (blk = 0; blk < 20000u; blk++) {    /* dinghy.c's voice loop, as it was */
            memset(buf, 0, 2u * 256u * sizeof buf[0]);
            for (k = 0; k < 4u; k++) {          /* (the glide, the bend's step: all of it) */
                uint32_t phk = ph[k], step = (uint32_t)(((uint64_t)inc[k] * 65536u) >> 16);
                int32_t amp = samp[k], g = sgate;
                for (i = 0; i < 256u; i++) {
                    int32_t smp;
                    if (amp < g) { amp += 48; if (amp > g) amp = g; }
                    else if (amp > g) { amp -= 6; if (amp < g) amp = g; }
                    phk += step;
                    smp = (((fm_sine(phk) * amp) >> 15) * vol) >> 15;
                    buf[2u * i] += smp; buf[2u * i + 1u] += smp;
                }
                ph[k] = phk; samp[k] = amp;
            }
            sink += buf[blk & 255u];
        }
        t_sine = (double)(clock() - t0);
        /* (not a check: this computer's out-of-order core waits on the feedback chain, the FM-1's in-order one
         * pays per instruction; the instructions a sample in build/dinghy.dis say more) */
        printf("      4 FM voices take %.1fx the time of Dinghy's 4 sines on this computer\n",
               t_sine > 0 ? t_fm / t_sine : 0.0);
    }

    printf(fails ? "voice: %d FAILED\n" : "voice: all ok\n", fails);
    return fails != 0;
}
