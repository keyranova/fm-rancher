/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's instruments (firmware/src/engines.h, on Felucca-Engines): each family's cry as a WAV in the instrument
 * the seed gave it (build/host/cry-<family>.wav, to listen to), every monster's instrument one of its family's, its
 * parameters inside the engine's ranges, the same from the same seed, every preset near the same level, a chord of
 * four under full scale, KNOB 1-4 the engine's own and inside their range. */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/engines.h"

static int fails;
static void check(int ok, const char *what) { printf("engines: %-68s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

#define MAXF (44100u * 8u)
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

static const uint8_t TUNES[FAM_COUNT][16] = {    /* one phrase per family (seed_test.c's) */
    {65, 67, 69, 71, 72, 69, 67, 65}, {60, 62, 64, 60, 64, 65, 67, 64, 62, 60}, {62, 64, 65, 67, 69, 71, 72, 69, 65, 62},
    {67, 69, 71, 72, 74, 76, 77, 74, 71, 67}, {57, 59, 60, 62, 64, 65, 67, 64, 60, 57},
    {64, 65, 67, 69, 71, 72, 74, 71, 67, 65, 64}, {59, 60, 62, 64, 65, 67, 69, 65, 62, 60, 59},
    {60, 67, 62, 69, 64, 71, 66, 61, 68, 63, 70, 65}, {60}, {64, 60, 61, 62, 63, 64, 65, 67},
    {60, 62, 64, 66, 68, 66}, {60, 64, 67, 72, 67, 64, 60},
    {60, 62, 64, 65, 67, 69, 71, 72, 71, 69, 67, 65, 64, 62, 60, 60},
    {60, 60, 60, 60},                           /* DRUMMER: one key tapped (the Drone: one note, held 2 s) */
};

static int allowed(uint32_t fam, const mv_patch_t *p)
{
    uint32_t k;
    if (fam == FAM_WILD) return p->engine < MV_NENG && (p->engine == MV_FM || p->preset < MV_ENGINE[p->engine]->npresets);
    for (k = 0; k < 4u && MV_CHOICE[fam][k]; k++)
        if (MV_CHOICE[fam][k] >> 4 == p->engine && (MV_CHOICE[fam][k] & 15u) == p->preset) return 1;
    return 0;
}
static int in_ranges(const mv_patch_t *p)
{
    const engine_t *e = MV_ENGINE[p->engine];
    uint32_t k;
    if (p->engine == MV_FM) return 1;
    for (k = 0; k < 8u; k++)
        if (p->p[P_E0 + k] < e->edit[k].min || p->p[P_E0 + k] > e->edit[k].max) return 0;
    return p->p[P_ATK] >= 0 && p->p[P_ATK] <= 127 && p->p[P_REL] >= 0 && p->p[P_REL] <= 127 && p->sus <= 127u && p->dec <= 127u;
}

int main(void)
{
    uint32_t fam, k, i;
    static cry_play_t cp;

    printf("      family     instrument            cry notes  length   peak\n");
    for (fam = 0; fam < FAM_COUNT; fam++) {     /* the cries */
        summon_t s;
        monster_seed_t m = {0, 0, 0, 0, 0};
        mv_patch_t p;
        cry_t c;
        char name[64], low[16], what[96];
        uint32_t n = 0, f = 0;
        while (n < 16u && TUNES[fam][n]) n++;
        summon_reset(&s);
        for (i = 0; i < n; i++) summon_add(&s, TUNES[fam][i], 1000u + 300u * i);
        if (n == 1u) summon_release(&s, TUNES[fam][0], 3000u);
        summon_read(&s, &m);
        mv_patch_make(&p, &m, 0);
        cry_make(&c, &s, &m);
        memset(&cp, 0, sizeof cp);
        memset(trk, 0, sizeof trk);
        mv_last[0] = mv_last[1] = 0;
        cry_start(&cp, &c, &p.fm, m.root);
        memset(buf, 0, sizeof buf);
        while (f + 256u <= MAXF && (f == 0 || cp.pos < cp.n || cp.v.amp)) {
            mv_cry_render(&cp, &p, buf + 2u * f, 256u, 32767);
            f += 256u;
        }
        for (i = 0; FAMILY_NAME[fam][i]; i++) low[i] = (char)(FAMILY_NAME[fam][i] | 0x20);
        low[i] = 0;
        snprintf(name, sizeof name, "build/host/cry-%s.wav", low);
        write_wav(name, buf, f);
        printf("      %-10s %-6s %-12s   %u          %4u ms %6d\n", FAMILY_NAME[fam], mv_engine_name(&p), mv_preset_name(&p),
               c.n, f * 10u / 441u, peak(buf, f));
        snprintf(what, sizeof what, "%s: its cry in its instrument, audible, under full scale, it ends", FAMILY_NAME[fam]);
        check(m.family == fam && allowed(fam, &p) && peak(buf, f) > 2000 && peak(buf, f) <= 32767 && f < MAXF, what);
    }
    printf("      (the cries: build/host/cry-*.wav)\n");

    {   /* 2000 seeds a family */
        uint32_t ok_fam = 1, ok_rng = 1, same = 1, x = 4242u, used[MV_NENG] = {0}, kinds = 0;
        for (fam = 0; fam < FAM_COUNT; fam++)
            for (k = 0; k < 2000u; k++) {
                monster_seed_t m = {seed_next(&x), (uint8_t)fam, (uint8_t)(k % 12u), 1, 0};
                mv_patch_t a, b;
                mv_patch_make(&a, &m, 0);
                mv_patch_make(&b, &m, 0);
                same &= !memcmp(&a, &b, sizeof a);
                ok_fam &= (uint32_t)allowed(fam, &a);
                ok_rng &= (uint32_t)in_ranges(&a);
                used[a.engine]++;
            }
        for (k = 0; k < MV_NENG; k++) kinds += used[k] != 0u;
        check(same, "the same seed: the same instrument");
        check(ok_fam, "every monster plays one of its family's instruments (Wild: any)");
        check(ok_rng, "every parameter inside its engine's range");
        check(kinds == MV_NENG, "all seven instruments are heard (FM and the six engines)");
    }

    {   /* the level of every preset, one voice and a chord of four */
        int32_t lo = 1 << 30, hi = 0, chord = 0;
        uint32_t e, pr;
        for (e = 1; e < MV_NENG; e++)
            for (pr = 0; pr < MV_ENGINE[e]->npresets; pr++) {
                mv_patch_t p;
                monster_seed_t m = {1, 1, 0, 1, 0};
                const preset_t *x = &MV_ENGINE[e]->presets[pr];
                fm_voice_t v[4];
                static const uint8_t CH[4] = {53, 57, 60, 64};
                int32_t one;
                memset(&p, 0, sizeof p);
                p.engine = (uint8_t)e; p.preset = (uint8_t)pr; p.gain = MV_GAIN[e][pr];
                for (k = 0; k < 8u; k++) p.p[P_E0 + k] = x->e[k];
                p.p[P_ATK] = x->env[0]; p.dec = x->env[1]; p.sus = x->env[2]; p.p[P_REL] = x->env[3]; p.fenv = x->fenv;
                mv_env_set(&p);
                fm_patch_make(&p.fm, &m, 0);
                memset(v, 0, sizeof v); memset(trk, 0, sizeof trk); mv_last[0] = 0;
                fm_note_on(&v[0], 60, 127);
                memset(buf, 0, sizeof buf);
                for (i = 0; i + 256u <= 3u * 44100u; i += 256u) {
                    if (i == 88064u) fm_note_off(&v[0]);
                    mv_render(v, 1, 0, &p, buf + 2u * i, 256u, 65536u, 32767);
                }
                one = peak(buf, 3u * 44100u);
                if (one < lo) lo = one;
                if (one > hi) hi = one;
                memset(v, 0, sizeof v); memset(trk, 0, sizeof trk); mv_last[0] = 0;
                for (k = 0; k < 4u; k++) fm_note_on(&v[k], CH[k], 127);
                memset(buf, 0, sizeof buf);
                for (i = 0; i + 256u <= 2u * 44100u; i += 256u) mv_render(v, 4, 0, &p, buf + 2u * i, 256u, 65536u, 32767);
                if (peak(buf, 2u * 44100u) > chord) chord = peak(buf, 2u * 44100u);
            }
        printf("      one voice at velocity 127: %d .. %d; a chord of four: up to %d\n", lo, hi, chord);
        check(lo > 6000 && hi < 10000, "every preset, one voice: near the FM voice's level (6000 .. 10000)");
        check(chord < 40000, "a chord of four: about full scale at most");
    }

    {   /* KNOB 1-4 */
        uint32_t ok = 1, x = 99u;
        for (k = 0; k < 500u; k++) {
            monster_seed_t m = {seed_next(&x), (uint8_t)(k % FAM_COUNT), 0, 1, 0};
            static const int8_t up[4] = {8, 8, 8, 8}, down[4] = {-8, -8, -8, -8};
            mv_patch_t p0, pu, pd;
            uint32_t j;
            mv_patch_make(&p0, &m, 0); mv_patch_make(&pu, &m, up); mv_patch_make(&pd, &m, down);
            ok &= pu.engine == p0.engine && pu.preset == p0.preset && in_ranges(&pu) && in_ranges(&pd);
            for (j = 0; j < 4u; j++) ok &= mv_knob_name(&p0, j) && mv_knob_name(&p0, j)[0];
            if (p0.engine != MV_FM)
                for (j = 0; j < 4u; j++) {
                    uint32_t id = MV_ENGINE[p0.engine]->knob[j];
                    ok &= pu.p[id] >= p0.p[id] && pd.p[id] <= p0.p[id];
                }
        }
        check(ok, "KNOB 1-4: the engine's own four, named, moving inside their range");
    }
    {   /* turned all the way: each end of the range, the last step the one that gets there */
        uint32_t ok = 1, x = 7u, fixed = 0;
        for (k = 0; k < 1300u; k++) {
            monster_seed_t m = {seed_next(&x), (uint8_t)(k % FAM_COUNT), 0, 1, 0};
            uint32_t j;
            for (j = 0; j < 4u; j++) {
                int8_t ofs[4] = {0, 0, 0, 0};
                int32_t omin, omax, v, lo, hi, step, v1;
                mv_patch_t p;
                mv_knob_limits(&m, j, &omin, &omax);
                ofs[j] = (int8_t)omin; mv_patch_make(&p, &m, ofs); mv_knob_get(&p, j, &v, &lo, &hi, &step);
                if (step <= 0) { fixed++; ok &= omin == 0 && omax == 0; continue; }
                ok &= v == lo && omin >= -32 && omax <= 32;
                ofs[j] = (int8_t)(omin + 1); mv_patch_make(&p, &m, ofs); mv_knob_get(&p, j, &v1, &lo, &hi, &step);
                ok &= omin == 0 || v1 > lo;
                ofs[j] = (int8_t)omax; mv_patch_make(&p, &m, ofs); mv_knob_get(&p, j, &v, &lo, &hi, &step);
                ok &= v == hi;
                ofs[j] = (int8_t)(omax - 1); mv_patch_make(&p, &m, ofs); mv_knob_get(&p, j, &v1, &lo, &hi, &step);
                ok &= omax == 0 || v1 < hi;
            }
        }
        printf("      (%u knobs of 5200 have a range of one value: they stay)\n", fixed);
        check(ok, "every knob turned all the way reaches each end of its range, no dead turns");
    }

    printf(fails ? "engines: %d FAILED\n" : "engines: all ok\n", fails);
    return fails != 0;
}
