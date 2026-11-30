/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: the ranch, up to 8 monsters in one blob (4 KB). A monster is 32 bytes: the seed rebuilds its look, its
 * name and its voice, so only the seed is kept, with what changes over its life (where its knobs were left, how often
 * it was summoned again, its stats once raising comes). tests/ranch_test.c checks it.
 *
 *   ranch_find(&r, &m)        the monster summoned before (the same seed, the same key), or -1
 *   ranch_add(&r, &m, &cry)   a new one in the next place; -1 = full
 *   ranch_again(&r, i)        summoned again: counted (stats from it once raising comes)
 *   ranch_remove(&r, i)       let go: the others move up
 *   ranch_check(&r)           after a load: anything out of range, a fresh ranch
 *   ranch_found(&r, fam)      a secret shape (or a Drummer) has been kept before
 * A Drummer (seed.h: a rhythm on one key) is kept as any monster; its cry is coded hits (drums.h cry_make_drum). */
#ifndef RANCH_H
#define RANCH_H
#include <stdint.h>
#include "seed.h"
#include "voice.h"

#define RANCH_MAX 8u
#define RANCH_VER 1u
#define AGAIN_MAX 9u                            /* summoned again: counted to 9 (one song is not to be farmed) */

typedef struct {
    uint32_t seed;
    uint8_t family, root, mode_family, gen;     /* gen: the generators it was made with (SPRITE_VER) */
    int8_t cry[CRY_MAX];                        /* its cry, from the root (the phrase is not kept) */
    uint8_t cry_n;
    int8_t ofs[4];                              /* KNOB 1-4: steps from its own setting, to each end of the range */
    uint16_t born;                              /* the summons so far when it came: the ranch's order */
    uint8_t again, flags;
    uint8_t stats[8];                           /* (raising: 0 for now) */
    uint8_t spare[2];
} monster_rec_t;

typedef struct {
    uint8_t ver, count, active, spare0;
    uint32_t secrets;                           /* bit k: FAM_DRONE + k kept once (the secrets; bit 5: a Drummer) */
    uint16_t born, spare1;
    monster_rec_t m[RANCH_MAX];
} ranch_t;

typedef char ranch_rec_is_32[sizeof(monster_rec_t) == 32u ? 1 : -1];

static void ranch_clear(ranch_t *r)
{
    uint8_t *p = (uint8_t *)r;
    uint32_t i;
    for (i = 0; i < sizeof *r; i++) p[i] = 0;
    r->ver = RANCH_VER;
}

static void ranch_check(ranch_t *r)
{
    uint32_t i, k;
    if (r->ver != RANCH_VER || r->count > RANCH_MAX) { ranch_clear(r); return; }
    for (i = 0; i < r->count; i++) {
        monster_rec_t *m = &r->m[i];
        if (m->family >= FAM_COUNT || m->root > 11u || m->cry_n < SUMMON_MIN || m->cry_n > CRY_MAX) { ranch_clear(r); return; }
        for (k = 0; k < 4u; k++) if (m->ofs[k] < -32 || m->ofs[k] > 32) m->ofs[k] = 0;   /* (a knob reaches each end in 16 steps or so) */
        if (m->again > AGAIN_MAX) m->again = AGAIN_MAX;
    }
    if (r->active >= r->count) r->active = 0;
}

static void rec_seed(const monster_rec_t *rec, monster_seed_t *m)
{
    m->seed = rec->seed;
    m->family = rec->family;
    m->root = rec->root;
    m->mode_family = rec->mode_family;
    m->out_of_scale = 0;
}
static void rec_cry(const monster_rec_t *rec, cry_t *c)
{
    uint32_t i;
    for (i = 0; i < CRY_MAX; i++) c->note[i] = rec->cry[i];
    c->n = rec->cry_n;
}

static int ranch_find(const ranch_t *r, const monster_seed_t *m)
{
    uint32_t i;
    for (i = 0; i < r->count; i++)
        if (r->m[i].seed == m->seed && r->m[i].root == m->root && r->m[i].family == m->family) return (int)i;
    return -1;
}

static int ranch_add(ranch_t *r, const monster_seed_t *m, const cry_t *c, uint32_t gen)
{
    monster_rec_t *rec;
    uint32_t i;
    if (r->count >= RANCH_MAX) return -1;
    rec = &r->m[r->count];
    {
        uint8_t *p = (uint8_t *)rec;
        for (i = 0; i < sizeof *rec; i++) p[i] = 0;
    }
    rec->seed = m->seed;
    rec->family = m->family;
    rec->root = m->root;
    rec->mode_family = m->mode_family;
    rec->gen = (uint8_t)gen;
    for (i = 0; i < CRY_MAX; i++) rec->cry[i] = i < c->n ? c->note[i] : 0;
    rec->cry_n = c->n;
    rec->born = ++r->born;
    if (m->family >= FAM_DRONE) r->secrets |= 1u << (m->family - FAM_DRONE);
    return (int)r->count++;
}

static int ranch_found(const ranch_t *r, uint32_t fam)
{
    return fam >= FAM_DRONE && fam < FAM_COUNT && (r->secrets >> (fam - FAM_DRONE) & 1u);
}

static void ranch_again(ranch_t *r, uint32_t i)
{
    if (i < r->count && r->m[i].again < AGAIN_MAX) r->m[i].again++;
}

static void ranch_remove(ranch_t *r, uint32_t i)
{
    uint32_t k;
    if (i >= r->count) return;
    for (k = i; k + 1u < r->count; k++) r->m[k] = r->m[k + 1u];
    r->count--;
    if (r->active > i || r->active >= r->count) r->active = r->active ? (uint8_t)(r->active - 1u) : 0u;
}

#endif
