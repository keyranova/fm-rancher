/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: the band's patterns. Four tracks of 16 steps: the drums (the starter kit, or a Drummer's) and three
 * monsters picked from the ranch, each in its own instrument. A track keeps who plays it (the seed, so it plays on
 * even if that monster is let go) and its KNOB 1-4. 8 patterns, all in one flash slot. Pure: tests/pattern_test.c; the band on the host: tests/seq_test.py.
 *
 *   seq_clear(&b), seq_check(&b)        a fresh bank; after a load, anything out of range mended (or fresh)
 *   seq_who_set(&w, &m, ofs)            who plays a track (seq_who_get: back to a monster_seed_t)
 *   seq_step_has(&p, t, step)           anything on that step of track t
 *   seq_toggle(&p, t, step, what, vel)  the drums: hit what (DR_...) on or off; a monster: note what, or off if there
 *   seq_quant(tick, &step)              the 16th nearest to a clock tick (24 a quarter); 1 if it is the next one
 *   seq_level / seq_set_level / seq_hit_vel   a drum hit's level on a step: SOFT, NORM, LOUD
 *   seq_move(&p, t, from, to)           a monster's note to another step (its velocity and length with it)
 * A monster's note lasts len steps (1..16: its gate closes half a step before the end). */
#ifndef SEQ_H
#define SEQ_H
#include <stdint.h>
#include "seed.h"

#define SEQ_STEPS 16u
#define SEQ_TRK 4u                              /* 0 the drums, 1..3 monsters */
#define SEQ_MON 3u
#define SEQ_PATS 8u
#define SEQ_VER 2u                              /* 2: note lengths, drum levels */
#define SEQ_VEL 110u                            /* a step entered by hand */
#define SEQ_HITS 0x1Fu                          /* the five hits (drums.h DR_N) */
enum { SEQ_SOFT, SEQ_NORM, SEQ_LOUD };
static const uint8_t SEQ_LEVEL_VEL[3] = {70, SEQ_VEL, 127};

typedef struct {
    uint32_t seed;
    uint8_t family, root, mode_family, on;      /* on 0: none (the drums: the starter kit) */
    int8_t ofs[4];                              /* its KNOB 1-4 on this track */
} seq_who_t;

typedef struct {
    seq_who_t who[SEQ_TRK];
    uint8_t drum[SEQ_STEPS];                    /* bit k: hit k */
    uint8_t note[SEQ_MON][SEQ_STEPS];           /* 0: a rest */
    uint8_t vel[SEQ_MON][SEQ_STEPS];
    uint8_t len[SEQ_MON][SEQ_STEPS];            /* steps a note lasts (0 counts as 1) */
    uint8_t soft[SEQ_STEPS], loud[SEQ_STEPS];   /* bit k: hit k played soft, loud (else as entered: NORM) */
} seq_pat_t;

typedef struct {
    uint8_t ver, cur, spare[2];
    seq_pat_t pat[SEQ_PATS];
} seq_bank_t;

static void seq_clear(seq_bank_t *b)
{
    uint8_t *p = (uint8_t *)b;
    uint32_t i;
    for (i = 0; i < sizeof *b; i++) p[i] = 0;
    b->ver = SEQ_VER;
}

static void seq_check(seq_bank_t *b)
{
    uint32_t i, t, k;
    if (b->ver != SEQ_VER) { seq_clear(b); return; }
    if (b->cur >= SEQ_PATS) b->cur = 0;
    for (i = 0; i < SEQ_PATS; i++) {
        seq_pat_t *p = &b->pat[i];
        for (t = 0; t < SEQ_TRK; t++) {
            seq_who_t *w = &p->who[t];
            if (w->on > 1u || w->family >= FAM_COUNT || w->root > 11u || (w->on && (t == 0u) != (w->family == FAM_DRUMMER)))
                w->on = 0;
            for (k = 0; k < 4u; k++) if (w->ofs[k] < -32 || w->ofs[k] > 32) w->ofs[k] = 0;
        }
        for (k = 0; k < SEQ_STEPS; k++) {
            p->drum[k] &= SEQ_HITS;
            p->loud[k] &= p->drum[k];
            p->soft[k] &= p->drum[k] & ~p->loud[k];
            for (t = 0; t < SEQ_MON; t++) {
                if (p->note[t][k] > 127u) p->note[t][k] = 0;
                if (p->note[t][k] && (!p->vel[t][k] || p->vel[t][k] > 127u)) p->vel[t][k] = SEQ_VEL;
                if (p->len[t][k] > SEQ_STEPS) p->len[t][k] = 1;   /* (0 counts as 1) */
            }
        }
    }
}

static void seq_who_set(seq_who_t *w, const monster_seed_t *m, const int8_t *ofs)
{
    uint32_t k;
    w->seed = m->seed; w->family = m->family; w->root = m->root; w->mode_family = m->mode_family; w->on = 1;
    for (k = 0; k < 4u; k++) w->ofs[k] = ofs ? ofs[k] : 0;
}
static void seq_who_get(const seq_who_t *w, monster_seed_t *m)
{
    m->seed = w->seed; m->family = w->family; m->root = w->root; m->mode_family = w->mode_family; m->out_of_scale = 0;
}
static int seq_who_is(const seq_who_t *w, uint32_t seed, uint32_t family, uint32_t root)
{
    return w->on && w->seed == seed && w->family == family && w->root == root;
}

static int seq_step_has(const seq_pat_t *p, uint32_t t, uint32_t step)
{
    step &= SEQ_STEPS - 1u;
    return t == 0u ? p->drum[step] != 0u : t <= SEQ_MON ? p->note[t - 1u][step] != 0u : 0;
}

static void seq_toggle(seq_pat_t *p, uint32_t t, uint32_t step, uint32_t what, uint32_t vel)
{
    step &= SEQ_STEPS - 1u;
    if (t == 0u) {
        if (what < 5u) {
            p->drum[step] ^= (uint8_t)(1u << what);
            p->soft[step] &= p->drum[step]; p->loud[step] &= p->drum[step];
        }
        return;
    }
    if (t > SEQ_MON || what > 127u) return;
    if (p->note[t - 1u][step] == what) p->note[t - 1u][step] = 0;
    else {
        if (!p->note[t - 1u][step]) p->len[t - 1u][step] = 1;   /* (a note put in another's place keeps its length) */
        p->note[t - 1u][step] = (uint8_t)what; p->vel[t - 1u][step] = (uint8_t)(vel && vel <= 127u ? vel : SEQ_VEL);
    }
}
/* live: set, never take away (an overdub) */
static void seq_put(seq_pat_t *p, uint32_t t, uint32_t step, uint32_t what, uint32_t vel)
{
    step &= SEQ_STEPS - 1u;
    if (t == 0u) { if (what < 5u) p->drum[step] |= (uint8_t)(1u << what); return; }
    if (t > SEQ_MON || what > 127u || !what) return;
    if (!p->note[t - 1u][step]) p->len[t - 1u][step] = 1;
    p->note[t - 1u][step] = (uint8_t)what;
    p->vel[t - 1u][step] = (uint8_t)(vel && vel <= 127u ? vel : SEQ_VEL);
}

static uint32_t seq_level(const seq_pat_t *p, uint32_t step, uint32_t hit)
{
    step &= SEQ_STEPS - 1u;
    return p->loud[step] >> hit & 1u ? SEQ_LOUD : p->soft[step] >> hit & 1u ? SEQ_SOFT : SEQ_NORM;
}
static void seq_set_level(seq_pat_t *p, uint32_t step, uint32_t hit, uint32_t lvl)   /* (a hit that is off: stays off) */
{
    uint8_t b = (uint8_t)(1u << hit);
    step &= SEQ_STEPS - 1u;
    if (!(p->drum[step] & b)) return;
    p->soft[step] = (uint8_t)(lvl == SEQ_SOFT ? p->soft[step] | b : p->soft[step] & ~b);
    p->loud[step] = (uint8_t)(lvl == SEQ_LOUD ? p->loud[step] | b : p->loud[step] & ~b);
}
static uint32_t seq_hit_vel(const seq_pat_t *p, uint32_t step, uint32_t hit) { return SEQ_LEVEL_VEL[seq_level(p, step, hit)]; }

static void seq_move(seq_pat_t *p, uint32_t t, uint32_t from, uint32_t to)   /* (the note there before is replaced) */
{
    uint32_t i;
    from &= SEQ_STEPS - 1u; to &= SEQ_STEPS - 1u;
    if (t == 0u || t > SEQ_MON || from == to || !p->note[t - 1u][from]) return;
    i = t - 1u;
    p->note[i][to] = p->note[i][from]; p->vel[i][to] = p->vel[i][from]; p->len[i][to] = p->len[i][from];
    p->note[i][from] = 0;
}
static void seq_clear_track(seq_pat_t *p, uint32_t t)
{
    uint32_t k;
    for (k = 0; k < SEQ_STEPS; k++) {
        if (t == 0u) p->drum[k] = p->soft[k] = p->loud[k] = 0;
        else if (t <= SEQ_MON) p->note[t - 1u][k] = 0;
    }
}

/* a clock tick (6 a 16th) -> the 16th it is nearest; 1 when that is the one coming (it has not sounded yet) */
static int seq_quant(uint32_t tick, uint32_t *step)
{
    uint32_t s = tick / 6u, r = tick - s * 6u;
    if (r >= 3u) { *step = (s + 1u) & (SEQ_STEPS - 1u); return 1; }
    *step = s & (SEQ_STEPS - 1u);
    return 0;
}

#endif
