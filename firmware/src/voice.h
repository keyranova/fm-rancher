/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: every monster is a patch. A 2-operator FM voice (a modulator with feedback into a carrier), whose
 * settings the seed picks inside a range its family sets, and the cry: a few notes of the summoning phrase, sung
 * back in that voice, one of them a scale step off. tests/voice_test.c renders each family's cry to a WAV.
 *
 *   fm_patch_make(&p, &m, ofs)       the monster's patch; ofs[4] = KNOB 1-4's steps from its own, inside its range
 *   fm_render(v, nv, &p, out, n, bend_q16, vol_q15)   in app_audio: n stereo frames added to out
 *   fm_note_on(&v, note, vel), fm_note_off(&v)        from the main loop
 *   cry_make(&c, &s, &m), cry_start(&cp, &c, &p, root), cry_render(...)   the cry, in its own voice
 *
 * The chip's rules: integers only, 64-bit multiplies but no 64-bit division; the work per frame is two sine()
 * calls per voice, the envelopes run once every 32 frames. */
#ifndef VOICE_H
#define VOICE_H
#include <stdint.h>
#include "seed.h"

#define FM_SUB 32u                              /* frames between envelope steps (0.73 ms) */

static int32_t fm_sine(uint32_t ph)            /* a full cycle over 2^32 -> -32767..32767 (dinghy.c's parabola) */
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y, ay;
    y = (x * (32768 - ax)) >> 13;
    ay = y < 0 ? -y : y;
    y += ((((y * ay) >> 15) - y) * 7373) >> 15;
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}

/* phase steps for MIDI 120..131 (C9..B9) at 44.1 kHz; lower octaves shift right */
static const uint32_t FM_INC_C9[12] = {
    815363807u, 863847862u, 915214929u, 969636441u, 1027294024u, 1088380105u,
    1153098554u, 1221665363u, 1294309365u, 1371273005u, 1452813141u, 1539201906u};
static uint32_t fm_inc(uint32_t note)
{
    uint32_t oct = 0;
    if (note > 131u) note = 131u;
    while (note >= 12u) { note -= 12u; oct++; }  /* (no division) */
    return FM_INC_C9[note] >> (10u - oct);
}

typedef struct {
    uint16_t ratio;                             /* modulator / carrier, Q8 (256 = 1:1) */
    uint16_t idx_peak, idx_sus;                 /* modulation index at the attack and where it settles: Q12 cycles */
    uint16_t idx_decay;                         /* Q15 factor toward idx_sus every FM_SUB frames (nearer 32768: slower) */
    uint16_t fb;                                /* the modulator's feedback, Q12 cycles: growl */
    uint16_t attack, release;                   /* the level's step per frame (Q15 of full scale) */
    uint16_t vib_depth;                         /* Q16 of the pitch (655 = 1 %, ~17 cents) */
    uint32_t vib_inc;                           /* the vibrato's phase step every FM_SUB frames */
    int8_t octave;                              /* the cry's register, semitones */
    uint16_t cry_ms;                            /* a note of the cry */
} fm_patch_t;

typedef struct {
    volatile uint32_t inc;                      /* carrier step per frame (unbent); main loop */
    volatile int32_t gate;                      /* target level, Q15; 0 = released; main loop */
    volatile uint32_t trig;                     /* counts note ons: the envelope restarts; main loop */
    uint32_t seen, ph_c, ph_m, vib_ph, age;     /* audio */
    int32_t amp, idx, m1, m2;                   /* audio */
    uint8_t note;
} fm_voice_t;

/* ---- the families' ranges: the seed picks inside them, KNOB 1-4 move inside them */
typedef struct {
    uint16_t ratio[4];                          /* choices, Q8; 0 = none */
    uint16_t peak[2], sus[2], decay[2], fb[2], att[2], rel[2], vib[2], vrate[2];   /* lo, hi; vrate in 0.1 Hz */
    int8_t octave;
    uint16_t cry_ms[2];
} fm_range_t;

static const fm_range_t FM_RANGE[FAM_COUNT] = {
    /* SPRITE   Lydian: bell, slow shimmer */
    {{768, 896, 1024, 0},  {500, 1000},  {150, 300},  {32600, 32700}, {0, 0},      {30, 60}, {1, 2}, {150, 300}, {40, 60},   12, {130, 150}},
    /* HOUND    Ionian: round, sturdy */
    {{256, 512, 0, 0},     {1200, 1800}, {400, 700},  {32300, 32500}, {100, 250},  {40, 60}, {4, 6}, {0, 0},     {0, 0},      0, {140, 160}},
    /* WISP     Dorian: soft, airy, wavering */
    {{384, 512, 0, 0},     {500, 900},   {300, 500},  {32550, 32680}, {0, 0},      {8, 16},  {2, 3}, {250, 450}, {50, 70},   12, {170, 190}},
    /* ROAMER   Mixolydian: twangy, restless */
    {{256, 768, 0, 0},     {1200, 1800}, {300, 600},  {32300, 32500}, {100, 300},  {40, 60}, {3, 5}, {200, 400}, {50, 65},    0, {120, 140}},
    /* SHADE    Aeolian: hollow, slow, wide vibrato */
    {{128, 256, 0, 0},     {400, 800},   {200, 400},  {32700, 32740}, {0, 0},      {2, 4},   {1, 2}, {500, 900}, {30, 45},    0, {240, 280}},
    /* BEAST    Phrygian: low, bright bite, growl */
    {{128, 256, 0, 0},     {2800, 3600}, {500, 900},  {31600, 32100}, {600, 1100}, {48, 80}, {5, 8}, {0, 0},     {0, 0},    -12, {100, 120}},
    /* HEX      Locrian: inharmonic, metallic, fast tremble */
    {{361, 707, 0, 0},     {2000, 3000}, {600, 1000}, {32300, 32500}, {300, 600},  {20, 40}, {3, 5}, {300, 500}, {80, 110},   0, {140, 160}},
    /* WILD     anything */
    {{0, 0, 0, 0},         {300, 3600},  {100, 1000}, {31600, 32740}, {0, 1100},   {2, 80},  {1, 8}, {0, 900},   {30, 110},   0, {100, 280}},
    /* DRONE    one held growl */
    {{256, 0, 0, 0},       {1500, 2000}, {1200, 1600},{32700, 32740}, {800, 1200}, {3, 6},   {1, 1}, {0, 0},     {0, 0},    -12, {280, 320}},
    /* GLITCH   inharmonic chirps */
    {{707, 361, 0, 0},     {2500, 3600}, {0, 200},    {31000, 31600}, {900, 1200}, {80, 80}, {8, 8}, {900, 900}, {110, 110}, 12, {60, 80}},
    /* DREAMER  floating, out of focus */
    {{384, 512, 0, 0},     {600, 900},   {300, 500},  {32700, 32700}, {0, 0},      {3, 5},   {1, 1}, {400, 600}, {30, 40},   12, {230, 250}},
    /* MIRROR   pure, with its octave above */
    {{256, 1024, 0, 0},    {900, 1300},  {400, 400},  {32550, 32650}, {100, 100},  {20, 20}, {2, 2}, {300, 300}, {55, 55},    0, {160, 180}},
    /* METRONOME clicks in time */
    {{512, 0, 0, 0},       {1600, 2000}, {0, 100},    {31400, 31800}, {0, 0},      {80, 80}, {6, 6}, {0, 0},     {0, 0},      0, {120, 120}},
    /* DRUMMER  (plays its drums, drums.h; this only paces nothing) */
    {{256, 0, 0, 0},       {1600, 2000}, {0, 100},    {31400, 31800}, {0, 0},      {80, 80}, {6, 6}, {0, 0},     {0, 0},      0, {120, 120}},
};
static const uint16_t FM_WILD_RATIO[8] = {128, 256, 361, 384, 512, 707, 768, 1024};

static uint32_t fm_pick(uint32_t *rng, const uint16_t *lohi)   /* lo..hi, inclusive */
{
    uint32_t span = (uint32_t)lohi[1] - lohi[0] + 1u, r = seed_next(rng) >> 16;   /* 0..65535 */
    return lohi[0] + ((r * span) >> 16);
}
static uint32_t fm_knob(uint32_t home, const uint16_t *lohi, int32_t steps)       /* a 16th of the range a step */
{
    int32_t v = (int32_t)home + steps * (((int32_t)lohi[1] - (int32_t)lohi[0]) >> 4);
    return (uint32_t)(v < lohi[0] ? lohi[0] : v > lohi[1] ? lohi[1] : v);
}

/* the patch, drawn in a fixed order from the seed (never reorder: it would change every monster's voice) */
static void fm_patch_make(fm_patch_t *p, const monster_seed_t *m, const int8_t *ofs)
{
    const fm_range_t *r = &FM_RANGE[m->family < FAM_COUNT ? m->family : FAM_WILD];
    uint32_t rng = m->seed ^ 0x5EEDF00Du, n = 0, vrate, i;
    static const int8_t zero[4];
    if (!rng) rng = 1;
    if (!ofs) ofs = zero;
    for (i = 0; i < 4u && r->ratio[i]; i++) n++;
    i = seed_next(&rng) >> 16;
    p->ratio = n ? r->ratio[(i * n) >> 16] : FM_WILD_RATIO[(i * 8u) >> 16];
    p->idx_peak = (uint16_t)fm_knob(fm_pick(&rng, r->peak), r->peak, ofs[0]);      /* KNOB 1: brightness */
    p->idx_sus = (uint16_t)fm_pick(&rng, r->sus);
    p->idx_decay = (uint16_t)fm_knob(fm_pick(&rng, r->decay), r->decay, ofs[1]);   /* KNOB 2: decay */
    p->fb = (uint16_t)fm_knob(fm_pick(&rng, r->fb), r->fb, ofs[2]);                /* KNOB 3: growl */
    p->attack = (uint16_t)fm_pick(&rng, r->att);
    p->release = (uint16_t)fm_pick(&rng, r->rel);
    p->vib_depth = (uint16_t)fm_knob(fm_pick(&rng, r->vib), r->vib, ofs[3]);       /* KNOB 4: vibrato */
    vrate = fm_pick(&rng, r->vrate);
    p->vib_inc = vrate * 311654u;               /* 0.1 Hz -> 2^32 * f / 10 / (44100 / 32), as a constant */
    p->octave = r->octave;
    if (m->family == FAM_WILD) p->octave = (int8_t)(((int32_t)(seed_next(&rng) >> 30) - 1) * 12);   /* -12, 0, +12, +24 */
    if (p->octave > 12) p->octave = 12;
    p->cry_ms = (uint16_t)fm_pick(&rng, r->cry_ms);
    if (p->idx_sus > p->idx_peak) p->idx_sus = p->idx_peak;
}

/* ---- the voices (fm_render runs in the audio interrupt) */
static uint32_t fm_ages;
static void fm_note_on(fm_voice_t *v, uint32_t note, uint32_t vel)
{
    v->note = (uint8_t)note;
    v->age = ++fm_ages;
    v->inc = fm_inc(note);                      /* the pitch, then the restart, then the gate: safe to see half done */
    v->trig++;
    v->gate = (int32_t)(vel * 64u);             /* 127 -> 8128: four voices in step stay under full scale */
}
static void fm_note_off(fm_voice_t *v) { v->gate = 0; }

static void fm_render(fm_voice_t *vs, uint32_t nv, const fm_patch_t *p, int32_t *out, uint32_t n,
                      uint32_t bend_q16, int32_t vol)
{
    uint32_t v, i, j;
    for (i = 0; i < n; i += FM_SUB) {
        uint32_t len = n - i < FM_SUB ? n - i : FM_SUB;
        for (v = 0; v < nv; v++) {
            fm_voice_t *s = &vs[v];
            uint32_t ph_c, ph_m, inc_c, inc_m, scale, trig = s->trig;
            int32_t amp, g = s->gate, idx, m1, m2;
            if (trig != s->seen) {              /* a note on: the index from its peak; a silent voice from phase 0 */
                s->seen = trig;
                s->idx = p->idx_peak;
                if (!s->amp) s->ph_c = s->ph_m = s->vib_ph = 0, s->m1 = s->m2 = 0;
            }
            amp = s->amp;
            if (!amp && !g) continue;           /* silent: costs nothing */
            idx = s->idx;
            s->idx = p->idx_sus + (((idx - (int32_t)p->idx_sus) * (int32_t)p->idx_decay) >> 15);
            s->vib_ph += p->vib_inc;            /* its own vibrato, from its note on */
            scale = (uint32_t)(((uint64_t)bend_q16 * (uint32_t)(65536 + ((fm_sine(s->vib_ph) * (int32_t)p->vib_depth) >> 15))) >> 16);
            inc_c = (uint32_t)(((uint64_t)s->inc * scale) >> 16);
            inc_m = (uint32_t)(((uint64_t)inc_c * p->ratio) >> 8);
            ph_c = s->ph_c; ph_m = s->ph_m; m1 = s->m1; m2 = s->m2;
            for (j = 0; j < len; j++) {
                int32_t mod, smp;
                if (amp < g) { amp += p->attack; if (amp > g) amp = g; }
                else if (amp > g) { amp -= p->release; if (amp < g) amp = g; }
                mod = fm_sine(ph_m + ((uint32_t)(((m1 + m2) >> 1) * (int32_t)p->fb) << 5));
                m2 = m1; m1 = mod;
                smp = (((fm_sine(ph_c + ((uint32_t)(mod * idx) << 5)) * amp) >> 15) * vol) >> 15;
                out[2u * (i + j)] += smp;
                out[2u * (i + j) + 1u] += smp;
                ph_c += inc_c; ph_m += inc_m;
            }
            s->ph_c = ph_c; s->ph_m = ph_m; s->m1 = m1; s->m2 = m2; s->amp = amp;
        }
    }
}

/* ---- the cry: 3 to 5 notes of the phrase that summoned it, one a scale step off */
#define CRY_MAX 5u
typedef struct {
    int8_t note[CRY_MAX];                       /* semitones from the root (0..11 = the octave above it) */
    uint8_t n;
} cry_t;

static int32_t cry_step(int32_t rel, int32_t dir, uint32_t mode)   /* the next note of the mode up or down */
{
    uint32_t k;
    for (k = 0; k < 3u; k++) {
        rel += dir;
        if (mode >= 7u || (MODE_MASK[mode] >> pc_of((uint32_t)(rel + 48))) & 1u) return rel;
    }
    return rel;
}

static void cry_make(cry_t *c, const summon_t *s, const monster_seed_t *m)
{
    uint32_t rng = m->seed ^ 0xC0FFEE11u, cnt, start, i, first;
    int32_t rel0;
    if (!rng) rng = 1;
    c->n = 0;
    if (m->family == FAM_DRONE && s->n && s->n < SUMMON_MIN) {   /* one held note: it, again, then a step off */
        c->note[0] = c->note[1] = (int8_t)pc_of(s->note[0] + 12u - m->root);
        c->note[2] = (int8_t)cry_step(c->note[0], seed_next(&rng) & 1u ? 1 : -1, m->mode_family);
        c->n = 3;
        return;
    }
    if (s->n < SUMMON_MIN) return;
    cnt = 3u + ((seed_next(&rng) >> 16) * 3u >> 16);                 /* 3..5 */
    if (cnt > s->n) cnt = s->n;
    start = (seed_next(&rng) >> 16) * (s->n - cnt + 1u) >> 16;
    first = s->note[start];
    rel0 = (int32_t)pc_of(first + 12u - m->root);                    /* the first note in the octave above the root */
    for (i = 0; i < cnt; i++) {
        int32_t r = rel0 + (int32_t)s->note[start + i] - (int32_t)first;
        c->note[i] = (int8_t)(r < -36 ? -36 : r > 36 ? 36 : r);
    }
    c->n = (uint8_t)cnt;
    i = (seed_next(&rng) >> 16) * cnt >> 16;                          /* the wrong note */
    c->note[i] = (int8_t)cry_step(c->note[i], seed_next(&rng) & 1u ? 1 : -1, m->mode_family);
}

typedef struct {
    fm_voice_t v;                               /* the cry's own voice: audio only */
    int8_t note[CRY_MAX];
    uint8_t n, pos;
    uint32_t left, len;                         /* frames left of this note, a note's length */
} cry_play_t;

static void cry_start(cry_play_t *cp, const cry_t *c, const fm_patch_t *p, uint32_t root)   /* (audio, or silent) */
{
    uint32_t i;
    for (i = 0; i < c->n; i++) {
        int32_t note = 60 + (int32_t)root + c->note[i] + p->octave;
        cp->note[i] = (int8_t)(note < 24 ? 24 : note > 108 ? 108 : note);
    }
    cp->n = c->n;
    cp->pos = 0;
    cp->len = (uint32_t)p->cry_ms * 441u / 10u;  /* ms -> frames (32-bit) */
    cp->left = 0;
}

static int cry_busy(const cry_play_t *cp) { return cp->pos < cp->n || cp->v.amp; }

static void cry_render(cry_play_t *cp, const fm_patch_t *p, int32_t *out, uint32_t n, int32_t vol)
{
    uint32_t done = 0;
    while (done < n) {
        uint32_t len = n - done;
        if (!cp->left && cp->pos < cp->n) {     /* the next note: the last one twice as long */
            fm_note_on(&cp->v, (uint32_t)cp->note[cp->pos], 110);
            cp->left = cp->pos + 1u == cp->n ? 2u * cp->len : cp->len;
            cp->pos++;
        }
        if (cp->left) {
            uint32_t off = cp->left > cp->len >> 2 ? cp->left - (cp->len >> 2) : 0;   /* the gate: 3/4 of the note */
            if (off && len > off) len = off;
            if (!off) cp->v.gate = 0;
            if (len > cp->left) len = cp->left;
            cp->left -= len;
        }
        fm_render(&cp->v, 1, p, out + 2u * done, len, 65536u, vol);
        done += len;
    }
}

#endif
