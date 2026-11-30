/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: the monsters' instruments. Felucca's six synthesis engines (firmware/engines: the Felucca-Engines
 * submodule, MIT, as Felucca has it), hosted here as Felucca's voice.c hosts them: a part (track_t) a sound, its
 * voices started (note_on) and rendered 32 samples a block (render) with the block's pitch, amplitude ramp, cutoff and
 * shape; our own ADSR. Plus voice.h's 2-operator FM, as one more instrument.
 *
 * A family has a short list of instruments (an engine and one of its presets) that suit it: the seed picks one and
 * moves its parameters a little, so two monsters of a family are related but never the same. KNOB 1-4 are the
 * engine's own four (engine_t.knob), a 16th of their range a step.
 *
 *   mv_patch_make(&p, &m, ofs)        the monster's instrument
 *   mv_render(v, nv, part, &p, out, n, bend_q16, vol)   in app_audio: the voices' note on / off from fm_voice_t
 *                                     (fm_note_on, fm_note_off), n stereo frames added to out
 *   mv_cry_render(&cp, &p, out, n, vol)   the cry, in the same instrument (part 1)
 *   mv_knob_name(&p, k)               KNOB k's label */
#ifndef ENGINES_H
#define ENGINES_H
#include <stdint.h>                             /* (memset, memcpy: the host's; libc.c on the FM-1) */
#include "voice.h"

/* ---- Felucca-Engines, as its host must have it (felucca_engine.h, "What the host provides") */
#define NVOICE 4                                /* voices a part: the keys' four (part 0), the cry's one (part 1), a track's one (2..4) */
#define NPART 5                                 /* the keys, the cry, the sequencer's three monster tracks */
#ifdef FS                                       /* (platform.c's FS is 44100u; the tables' is 44100: the same rate) */
#undef FS
#endif
#include "../gen/fe_tables.h"                   /* python3 firmware/engines/tools/gen_engine_tables.py firmware/gen/fe_tables.h */
#include "../engines/src/felucca_engine.h"
enum { P_ATK, P_REL, P_FTYPE, P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7, P_COUNT };
typedef struct track { int16_t p[P_COUNT]; voice_t v[NVOICE]; } track_t;
static track_t trk[NPART];
#include "../engines/src/dsp.c"
#include "../engines/src/eng_analog.c"
#include "../engines/src/eng_lofi.c"
#include "../engines/src/eng_trio.c"
#include "../engines/src/eng_wheel.c"
#include "../engines/src/eng_noise.c"
#include "../engines/src/eng_phase.c"
#undef FS
#define FS 44100u

/* the instruments: 0 the FM of voice.h, 1..6 these */
enum { MV_FM, MV_ANALOG, MV_LOFI, MV_TRIO, MV_WHEEL, MV_NOISE, MV_PHASE, MV_NENG };
static const engine_t *const MV_ENGINE[MV_NENG] = {0, &ENG_ANALOG, &ENG_LOFI, &ENG_TRIO, &ENG_WHEEL, &ENG_NOISE, &ENG_PHASE};
#define I(e, p) ((uint8_t)((e) << 4 | (p)))       /* an engine and one of its presets */

/* each family's instruments (0 = the end of the list) */
static const uint8_t MV_CHOICE[FAM_COUNT][4] = {
    {I(MV_PHASE, 4), I(MV_TRIO, 3), I(MV_FM, 0), I(MV_WHEEL, 3)},       /* SPRITE   BELL, RING BELL, FM, SOFT FLUTE */
    {I(MV_ANALOG, 8), I(MV_ANALOG, 9), I(MV_WHEEL, 1), I(MV_ANALOG, 2)},/* HOUND    PLUCK, BRASS, JAZZ PERC, SQR BASS */
    {I(MV_WHEEL, 3), I(MV_ANALOG, 10), I(MV_NOISE, 0), I(MV_ANALOG, 5)},/* WISP     SOFT FLUTE, WIND, WIND (noise), SINE KEY */
    {I(MV_PHASE, 5), I(MV_PHASE, 2), I(MV_ANALOG, 0), I(MV_TRIO, 1)},   /* ROAMER   WIRE, STRING, SAW LEAD, ARP LEAD */
    {I(MV_ANALOG, 1), I(MV_ANALOG, 11), I(MV_PHASE, 3), I(MV_ANALOG, 3)},/* SHADE   SOFT PAD, STRINGS, RESO, PWM STR */
    {I(MV_ANALOG, 4), I(MV_TRIO, 0), I(MV_ANALOG, 7), I(MV_PHASE, 0)},  /* BEAST    ACID, FAT BASS, SUB BASS, BRASS */
    {I(MV_NOISE, 3), I(MV_TRIO, 2), I(MV_TRIO, 3), I(MV_ANALOG, 6)},    /* HEX      METAL, SYNC LEAD, RING BELL, RAVE */
    {0, 0, 0, 0},                                                       /* WILD     any of them */
    {I(MV_WHEEL, 0), I(MV_WHEEL, 4), I(MV_PHASE, 1), I(MV_FM, 0)},      /* DRONE    FULL ORGAN, ROCK DRIVE, ORGAN, FM */
    {I(MV_LOFI, 2), I(MV_LOFI, 4), I(MV_NOISE, 2), I(MV_LOFI, 0)},      /* GLITCH   ARP 8BIT, STEP LEAD, ARCADE, PULSE LD */
    {I(MV_TRIO, 4), I(MV_WHEEL, 2), I(MV_ANALOG, 3), I(MV_ANALOG, 11)}, /* DREAMER  CHIP CHOIR, GOSPEL, PWM STR, STRINGS */
    {I(MV_PHASE, 4), I(MV_LOFI, 3), I(MV_PHASE, 3), 0},                 /* MIRROR   BELL, WAVE LEAD, RESO */
    {I(MV_LOFI, 0), I(MV_LOFI, 1), I(MV_ANALOG, 8), 0},                 /* METRONOME PULSE LD, WAVE BASS, PLUCK */
    {I(MV_NOISE, 2), 0, 0, 0},                                          /* DRUMMER  (it plays drums.h's kit instead) */
};

typedef struct {
    uint8_t engine, preset;                     /* MV_..., the preset it started from */
    uint8_t family;                             /* (KNOB 1-4 on FM: the family's ranges) */
    int16_t p[P_COUNT];                         /* the part's parameters: ATK, REL, FTYPE, E0..E7 */
    uint8_t dec, sus;                           /* the ADSR's decay time and sustain level (0..127) */
    int8_t fenv;                                /* ENV -> cutoff */
    int32_t atk_step, dec_k, rel_k, sus_q24;    /* the ADSR, per block (from p[P_ATK], dec, sus, p[P_REL]) */
    int32_t gain;                               /* Q15: the engine's level, so each voice peaks near Dinghy's */
    fm_patch_t fm;                              /* MV_FM's voice; for every instrument the cry's octave and pace */
} mv_patch_t;

/* the level of each preset (measured: tests/engines_test.c checks it), so 4 voices stay near full scale */
static const int16_t MV_GAIN[MV_NENG][12] = {   /* Q15, each preset: one voice at velocity 127 peaks near 8000 */
    {32767},                                    /* FM: voice.h's own level */
    {7904, 7211, 6164, 11147, 4001, 7680, 8740, 11066, 10372, 8621, 4610, 6527}, /* ANALOG */
    {7340, 11049, 11009, 10997, 7342},             /* LOFI */
    {7998, 6282, 7065, 10239, 4464},               /* TRIO */
    {7946, 7824, 7665, 16090, 10186},              /* WHEEL */
    {12594, 9065, 13419, 15903},                   /* NOISE */
    {5513, 5504, 5618, 8925, 8857, 5510},          /* PHASE */
};

static uint32_t mv_blocks(uint32_t v)           /* an envelope time 0..127: 1 block (0.7 ms) .. ~5 s, square law */
{
    return 1u + ((v * v * 437u) >> 10);
}
static void mv_env_set(mv_patch_t *p)           /* (the main loop: a 32-bit division is fine) */
{
    uint32_t a = mv_blocks((uint32_t)p->p[P_ATK]), d = mv_blocks(p->dec), r = mv_blocks((uint32_t)p->p[P_REL]);
    p->atk_step = (int32_t)((1u << 24) / a);
    p->dec_k = (int32_t)(327680u / d > 65535u ? 65535u : 327680u / d);   /* ~ e^-5 over the time */
    p->rel_k = (int32_t)(327680u / r > 65535u ? 65535u : 327680u / r);
    p->sus_q24 = (int32_t)(((uint32_t)p->sus << 24) / 127u);
}

static int32_t mv_jit(uint32_t *rng, int32_t v, int32_t lo, int32_t hi, int32_t spread)   /* v +- spread, in range */
{
    int32_t d = spread ? (int32_t)((seed_next(rng) >> 16) % (uint32_t)(2 * spread + 1)) - spread : 0;
    v += d;
    return v < lo ? lo : v > hi ? hi : v;
}
static void mv_knob_range(const mv_patch_t *p, uint32_t k, int32_t *lo, int32_t *hi, int *isenum)
{
    const engine_t *e = MV_ENGINE[p->engine];
    uint32_t id = e->knob[k & 3u];
    *lo = 0; *hi = 127; *isenum = 0;
    if (id >= P_E0) {
        const param_desc_t *d = &e->edit[id - P_E0];
        *lo = d->min; *hi = d->max; *isenum = d->fmt == F_ENUM || d->fmt == F_ONOFF;
    }
}

/* the instrument, drawn in a fixed order from the seed (never reorder: it would change every monster's voice) */
static void mv_patch_make(mv_patch_t *p, const monster_seed_t *m, const int8_t *ofs)
{
    uint32_t rng = m->seed ^ 0xE61E5EEDu, fam = m->family < FAM_COUNT ? m->family : FAM_WILD, n, pick, k;
    const engine_t *e;
    const preset_t *pr;
    static const int8_t zero[4];
    if (!rng) rng = 1;
    if (!ofs) ofs = zero;
    memset(p, 0, sizeof *p);
    fm_patch_make(&p->fm, m, ofs);              /* (FM's voice; for every instrument the cry's octave and pace) */
    for (n = 0; n < 4u && MV_CHOICE[fam][n]; n++) {}
    pick = seed_next(&rng) >> 16;
    if (fam == FAM_WILD || !n) {                /* anything: an engine, then one of its presets (FM: its own) */
        p->engine = (uint8_t)((pick * MV_NENG) >> 16);
        p->preset = p->engine ? (uint8_t)(((seed_next(&rng) >> 16) * MV_ENGINE[p->engine]->npresets) >> 16) : 0u;
    } else {
        uint8_t c = MV_CHOICE[fam][(pick * n) >> 16];
        p->engine = c >> 4;
        p->preset = c & 15u;
    }
    p->gain = MV_GAIN[p->engine][p->preset < 12u ? p->preset : 0u];
    p->family = (uint8_t)fam;
    if (p->engine == MV_FM) return;
    e = MV_ENGINE[p->engine];
    if (p->preset >= e->npresets) p->preset = 0;
    pr = &e->presets[p->preset];
    for (k = 0; k < 8u; k++) {                  /* the preset, each value moved by up to a tenth of its range */
        const param_desc_t *d = &e->edit[k];
        int isenum = d->fmt == F_ENUM || d->fmt == F_ONOFF;
        int32_t spread = isenum ? (fam == FAM_WILD && (seed_next(&rng) & 3u) == 0u ? 1 : 0) : (d->max - d->min) / 10;
        p->p[P_E0 + k] = (int16_t)mv_jit(&rng, pr->e[k], d->min, d->max, spread);
    }
    p->p[P_ATK] = (int16_t)mv_jit(&rng, pr->env[0], 0, 127, 12);
    p->dec = (uint8_t)mv_jit(&rng, pr->env[1], 0, 127, 12);
    p->sus = (uint8_t)mv_jit(&rng, pr->env[2], 0, 127, 12);
    p->p[P_REL] = (int16_t)mv_jit(&rng, pr->env[3], 0, 127, 12);
    p->fenv = pr->fenv;
    for (k = 0; k < 4u; k++) {                  /* KNOB 1-4: the engine's own four, a 16th of the range a step */
        int32_t lo, hi, v;
        int isenum;
        uint32_t id = e->knob[k];
        mv_knob_range(p, k, &lo, &hi, &isenum);
        v = p->p[id] + (isenum ? ofs[k] : ofs[k] * ((hi - lo + 15) / 16));
        p->p[id] = (int16_t)(v < lo ? lo : v > hi ? hi : v);
    }
    mv_env_set(p);
    {   /* a slow instrument (a pad, the wind) sings its cry slower: each note outlasts the attack, to 600 ms */
        uint32_t atk_ms = mv_blocks((uint32_t)p->p[P_ATK]) * 743u >> 10, want = atk_ms + 120u;
        if (want > 600u) want = 600u;
        if (p->fm.cry_ms < want) p->fm.cry_ms = (uint16_t)want;
    }
}

/* KNOB k: its value now, its range, and how far one step of it moves the value */
static void mv_knob_get(const mv_patch_t *p, uint32_t k, int32_t *v, int32_t *lo, int32_t *hi, int32_t *step)
{
    k &= 3u;
    if (p->engine == MV_FM) {                   /* voice.h fm_knob: brightness, decay, growl, vibrato */
        const fm_range_t *r = &FM_RANGE[p->family < FAM_COUNT ? p->family : FAM_WILD];
        const uint16_t *lh = k == 0u ? r->peak : k == 1u ? r->decay : k == 2u ? r->fb : r->vib;
        *v = k == 0u ? p->fm.idx_peak : k == 1u ? p->fm.idx_decay : k == 2u ? p->fm.fb : p->fm.vib_depth;
        *lo = lh[0]; *hi = lh[1];
        *step = (*hi - *lo) >> 4;
    } else {
        int isenum;
        mv_knob_range(p, k, lo, hi, &isenum);
        *v = p->p[MV_ENGINE[p->engine]->knob[k]];
        *step = isenum ? 1 : (*hi - *lo + 15) / 16;
    }
}
/* how far KNOB k may turn from the monster's own setting (the patch made with no turns): to each end of its range,
 * and no further, so turning back moves it at once */
static void mv_knob_limits(const monster_seed_t *m, uint32_t k, int32_t *omin, int32_t *omax)
{
    mv_patch_t b;
    int32_t v, lo, hi, step;
    mv_patch_make(&b, m, 0);
    mv_knob_get(&b, k, &v, &lo, &hi, &step);
    *omin = step > 0 ? -((v - lo + step - 1) / step) : 0;
    *omax = step > 0 ? (hi - v + step - 1) / step : 0;
}

static const char *mv_knob_name(const mv_patch_t *p, uint32_t k)
{
    static const char *const FMK[4] = {"BRIGHT", "DECAY", "GROWL", "VIBRATO"};
    const engine_t *e = MV_ENGINE[p->engine];
    uint32_t id;
    if (p->engine == MV_FM) return FMK[k & 3u];
    id = e->knob[k & 3u];
    return id == P_ATK ? "ATTACK" : id == P_REL ? "RELEASE" : e->edit[id - P_E0].label;
}
static const char *mv_engine_name(const mv_patch_t *p) { return p->engine == MV_FM ? "FM" : MV_ENGINE[p->engine]->name; }
static const char *mv_preset_name(const mv_patch_t *p) { return p->engine == MV_FM ? "2-OP" : MV_ENGINE[p->engine]->presets[p->preset].name; }

/* ---- the voices (the audio interrupt). fm_voice_t keeps the note, the gate and the restarts as the main loop sets
 * them (fm_note_on / fm_note_off: the allocator in dinghy.c reads them as before); its amp says the voice sounds */
static uint8_t mv_last[NPART];                  /* the engine each part played last: another one starts afresh */
static uint32_t mv_age;

static void mv_on(track_t *t, const engine_t *e, voice_t *v, uint32_t note, uint32_t vel)   /* fe_host.c's voice_on */
{
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], k;
    int32_t s[8];
    memcpy(s, v->s, sizeof s);
    v->note = (uint8_t)note;
    v->vel = (uint8_t)(vel > 127u ? 127u : vel);
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++mv_age;
    v->pitch16 = v->pitch_cur = (int32_t)note * 16;
    v->fine = 0;
    if (!sounding) v->env = v->env_out = 0;
    e->note_on(t, v);
    if (sounding) {                             /* a retrigger keeps the phases and the engine's keep slots */
        v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2;
        for (k = 0; k < 8u; k++)
            if (k != 2u && k != 3u && (e->keep >> k & 1u)) v->s[k] = s[k];
    }
}

static int32_t mv_env(voice_t *v, const mv_patch_t *p)   /* the ADSR, a block: Q15 */
{
    switch (v->stage) {
    case 1:
        v->env += p->atk_step;
        if (v->env >= 1 << 24) { v->env = 1 << 24; v->stage = 2; }
        break;
    case 2:
        v->env -= ((v->env - p->sus_q24) >> 8) * p->dec_k >> 8;
        break;
    case 3:
        v->env -= (v->env >> 8) * p->rel_k >> 8;
        if (v->env < (1 << 24) / 1000) { v->env = 0; v->stage = 0; v->active = 0; }
        break;
    default:
        break;
    }
    return v->active ? v->env >> 9 : 0;
}

static void mv_render(fm_voice_t *vs, uint32_t nv, uint32_t part, const mv_patch_t *p, int32_t *out, uint32_t n,
                      uint32_t bend_q16, int32_t vol)
{
    const engine_t *e;
    track_t *t = &trk[part < NPART ? part : 0u];
    if (part >= NPART) part = 0;
    uint32_t i, k, j;
    if (p->engine == MV_FM) { fm_render(vs, nv, &p->fm, out, n, bend_q16, vol); return; }
    e = MV_ENGINE[p->engine];
    if (mv_last[part] != p->engine) {           /* another instrument: its voices from silence */
        memset(t->v, 0, sizeof t->v);
        mv_last[part] = p->engine;
    }
    for (k = 0; k < P_COUNT; k++) t->p[k] = p->p[k];
    if (nv > NVOICE) nv = NVOICE;
    for (i = 0; i < n; i += CTL) {
        int32_t mono[CTL];
        uint32_t len = n - i < CTL ? n - i : CTL;
        int any = 0;
        memset(mono, 0, sizeof mono);
        if (e->block) e->block(t);
        for (k = 0; k < nv; k++) {
            fm_voice_t *s = &vs[k];
            voice_t *v = &t->v[k];
            uint32_t trig = s->trig, base;
            int32_t a, amp;
            vmod_t m;
            if (trig != s->seen) { s->seen = trig; mv_on(t, e, v, s->note, (uint32_t)s->gate >> 6); }
            if (!s->gate && v->gate) { v->gate = 0; if (v->stage && v->stage < 3u) v->stage = 3; }
            if (!v->active) { s->amp = 0; continue; }
            a = mv_env(v, p);
            if (e->amp) a = e->amp(t, v, a);
            if (!v->active) { s->amp = 0; continue; }
            amp = (((a * (int32_t)v->vel) >> 7) * p->gain) >> 15;
            base = pitch_inc((uint32_t)clamp(v->pitch16, 0, 2047));
            memset(&m, 0, sizeof m);
            m.pitch16 = v->pitch16;
            m.inc = (uint32_t)(((uint64_t)base * bend_q16) >> 16);
            m.amp0 = v->env_out;
            m.amp1 = amp;
            m.envq15 = a;
            m.cutoff = (p->fenv * a) >> 8;      /* ENV -> cutoff: up to ~32 steps of 127 */
            m.shape = 64 << 8;
            v->env_out = amp;
            e->render(t, v, mono, len, &m);
            s->amp = amp ? amp : 1;
            any = 1;
        }
        if (e->post && (e->post(t, mono, len) || any)) any = 1;
        if (!any) continue;
        for (j = 0; j < len; j++) {
            int32_t smp = (mono[j] * vol) >> 15;
            out[2u * (i + j)] += smp;
            out[2u * (i + j) + 1u] += smp;
        }
    }
}

/* the cry, in the monster's instrument: voice.h's cry_render with mv_render for fm_render */
static void mv_cry_render(cry_play_t *cp, const mv_patch_t *p, int32_t *out, uint32_t n, int32_t vol)
{
    uint32_t done = 0;
    while (done < n) {
        uint32_t len = n - done;
        if (!cp->left && cp->pos < cp->n) {
            fm_note_on(&cp->v, (uint32_t)cp->note[cp->pos], 110);
            cp->left = cp->pos + 1u == cp->n ? 2u * cp->len : cp->len;
            cp->pos++;
        }
        if (cp->left) {
            uint32_t off = cp->left > cp->len >> 2 ? cp->left - (cp->len >> 2) : 0;
            if (off && len > off) len = off;
            if (!off) cp->v.gate = 0;
            if (len > cp->left) len = cp->left;
            cp->left -= len;
        }
        mv_render(&cp->v, 1, 1, p, out + 2u * done, len, 65536u, vol);
        done += len;
    }
}

#endif
