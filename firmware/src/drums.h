/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: the drums. Five synthesized hits, no samples: a kick (a sine whose pitch drops, a click on top), a
 * snare (a tone and band-passed noise), a closed and an open hat (high-passed noise; the closed one chokes the open
 * one) and one more, which the seed picks (a clap, a tom or a clave). A kit is the five, each one's settings moved by
 * a seed (seed 0: the starter kit, always there, as it is). tests/drums_test.c renders each to build/host/drum-*.wav.
 *
 *   dr_kit_make(&k, seed, root, ofs)  a kit; root tunes a percussion monster's kick and tom; ofs = KNOB 1-4 (TUNE,
 *                                     DECAY, TONE, PUNCH: -16..16). The main loop (it renders each hit once to set
 *                                     its level: one hit at velocity 127 peaks where an instrument's voice does)
 *   dr_hit(&v[DR_KICK], vel)          a hit (one writer per voice set)
 *   dr_render(v, &k, out, n, vol)     in app_audio: the five voices, n stereo frames added to out
 *   dr_of_note(note)                  which hit a key plays: C kick, D snare, E the extra, F# hat, A# open hat
 *   cry_make_drum(&c, &s, &m)         a percussion monster's cry: up to 5 taps of its rhythm (cry_t, coded)
 *   dr_cry_start(&cp, &c, unit), dr_cry_render(&cp, v, &k, out, n, vol)   the cry played: a fill from that rhythm
 *
 * The chip's rules: integers only, no 64-bit division; per frame a sine and a noise step per sounding hit, the
 * envelopes once every 16 frames. */
#ifndef DRUMS_H
#define DRUMS_H
#include <stdint.h>
#include "seed.h"
#include "voice.h"

#define DR_N 5u
#define DR_SUB 16u                              /* frames between envelope steps */
#define DR_MEASURE 3072u                        /* frames rendered to find a hit's peak (70 ms: every peak is in it) */
enum { DR_KICK, DR_SNARE, DR_CHAT, DR_OHAT, DR_EXTRA };
enum { DK_KICK, DK_SNARE, DK_HAT, DK_CLAP, DK_TOM, DK_CLAVE };
static const char *const DR_NAME[DR_N] = {"KICK", "SNARE", "HAT", "OPEN HAT", "EXTRA"};
static const char *const DR_EXTRA_NAME[3] = {"CLAP", "TOM", "CLAVE"};
static const char *const DR_KIT_NAME[3] = {"CLAP KIT", "TOM KIT", "CLAVE KIT"};
static const char *const DR_KNOB[4] = {"TUNE", "DECAY", "TONE", "PUNCH"};

typedef struct {
    uint8_t kind;                               /* DK_... */
    uint8_t bursts;                             /* the noise starts again this many times (a clap: 3) */
    uint16_t burst_len;                         /* frames between them */
    uint32_t inc_hi, inc_lo;                    /* the tone's phase step at the hit, and where it falls to */
    uint16_t sweep_k, tone_k, noise_k, tail_k;  /* Q16 a DR_SUB step: the pitch's fall, the levels' decay */
    uint16_t tone_lvl, noise_lvl;               /* Q15 */
    uint16_t a1, a2;                            /* Q15 one-pole: the noise low-passed by a1, minus that low-passed by a2 */
    int32_t gain;                               /* Q12: one hit at velocity 127 peaks at its target */
} dr_snd_t;

typedef struct {
    dr_snd_t snd[DR_N];
    uint8_t extra;                              /* the fifth: 0 clap, 1 tom, 2 clave */
} dr_kit_t;

typedef struct {
    volatile uint32_t trig;                     /* +1: a hit (vel first) */
    volatile uint32_t vel;
    uint32_t seen, ph, rng, sweep, t;           /* audio */
    int32_t tone, noise, y1, y2, g;
    uint8_t burst, on, choked;
} dr_voice_t;

static void dr_hit(dr_voice_t *v, uint32_t vel)
{
    v->vel = vel > 127u ? 127u : vel;
    v->trig++;
}

/* which hit a note plays, by its pitch class: C C# kick, D D# snare, E F the extra, F# G G# hat, A A# B open hat */
static uint32_t dr_of_note(uint32_t note)
{
    static const uint8_t PC[12] = {DR_KICK, DR_KICK, DR_SNARE, DR_SNARE, DR_EXTRA, DR_EXTRA,
                                   DR_CHAT, DR_CHAT, DR_CHAT, DR_OHAT, DR_OHAT, DR_OHAT};
    return PC[pc_of(note & 127u)];
}

/* ---- the sound (audio) */
static void dr_start(dr_voice_t *d, const dr_snd_t *p, uint32_t s)
{
    d->ph = 0;
    d->rng = 0x9E3779B9u ^ (s * 0x01000193u);   /* (the same noise each hit: its level is the one measured) */
    d->sweep = 65536u;
    d->tone = p->tone_lvl;
    d->noise = p->noise_lvl;
    d->y1 = d->y2 = 0;
    d->t = 0;
    d->burst = 1;
    d->g = (p->gain * (int32_t)d->vel) >> 7;
    d->choked = 0;
    d->on = 1;
}

static void dr_run(dr_voice_t *d, const dr_snd_t *p, int32_t *out, uint32_t n, int32_t vol)
{
    uint32_t i, j;
    for (i = 0; i < n && d->on; i += DR_SUB) {
        uint32_t len = n - i < DR_SUB ? n - i : DR_SUB, ph = d->ph, rng = d->rng;
        uint32_t inc = p->inc_lo + (uint32_t)(((uint64_t)(p->inc_hi - p->inc_lo) * d->sweep) >> 16);
        int32_t tone = d->tone, noise = d->noise, y1 = d->y1, y2 = d->y2, g = (d->g * vol) >> 15;
        for (j = 0; j < len; j++) {
            int32_t s = 0, x;
            if (tone) { ph += inc; s = (fm_sine(ph) * tone) >> 15; }
            if (noise) {
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                x = (int32_t)rng >> 16;
                y1 += ((x - y1) * (int32_t)p->a1) >> 15;
                y2 += ((y1 - y2) * (int32_t)p->a2) >> 15;
                s += ((y1 - y2) * noise) >> 15;
            }
            s = ((s >> 2) * g) >> 10;
            out[2u * (i + j)] += s;
            out[2u * (i + j) + 1u] += s;
        }
        d->ph = ph; d->rng = rng; d->y1 = y1; d->y2 = y2;
        d->sweep = (d->sweep * p->sweep_k) >> 16;
        d->tone = (int32_t)(((uint32_t)tone * p->tone_k) >> 16);
        d->t += len;
        if (d->burst < p->bursts && d->t >= (uint32_t)p->burst_len * d->burst) { d->burst++; d->noise = p->noise_lvl; }
        else d->noise = (int32_t)(((uint32_t)noise * (d->burst < p->bursts ? p->noise_k : p->tail_k)) >> 16);
        if (d->choked) { d->tone = (d->tone * 40000) >> 16; d->noise = (d->noise * 40000) >> 16; }
        if (d->tone < 4 && d->noise < 4 && d->burst >= p->bursts) d->on = 0;
    }
}

static void dr_render(dr_voice_t *v, const dr_kit_t *k, int32_t *out, uint32_t n, int32_t vol)
{
    uint32_t s;
    for (s = 0; s < DR_N; s++) {
        dr_voice_t *d = &v[s];
        uint32_t trig = d->trig;
        if (trig != d->seen) {
            d->seen = trig;
            dr_start(d, &k->snd[s], s);
            if (s == DR_CHAT && v[DR_OHAT].on) v[DR_OHAT].choked = 1;   /* the closed hat stops the open one */
        }
        if (d->on) dr_run(d, &k->snd[s], out, n, vol);
    }
}

static int dr_busy(const dr_voice_t *v)
{
    uint32_t s;
    for (s = 0; s < DR_N; s++)
        if (v[s].on || v[s].trig != v[s].seen) return 1;
    return 0;
}

/* ---- the kit (main loop: 32-bit divisions are fine here) */
static uint32_t dr_inc(uint32_t hz10) { return hz10 * 9739u; }           /* Hz x 10 -> 2^32 / 44100 a frame */
static uint16_t dr_decay(uint32_t ms)                                     /* e-folding time -> Q16 a DR_SUB step */
{
    uint32_t d;
    if (ms < 1u) ms = 1u;
    d = 10485760u / (ms * 441u);                /* 65536 * 16 frames / (ms * 44.1) */
    return (uint16_t)(d >= 65000u ? 536u : 65536u - d);
}
static uint32_t dr_jit(uint32_t *rng, uint32_t v, uint32_t pct)          /* v +- pct %, from the seed (0: none) */
{
    uint32_t r;
    if (!rng) return v;
    r = (seed_next(rng) >> 16) * (2u * pct + 1u) >> 16;                   /* 0 .. 2 pct */
    return v * (100u + r - pct) / 100u;
}
static uint32_t dr_scale(uint32_t v, int32_t ofs, uint32_t per)           /* v x (1 + ofs * per / 256), at least 1 */
{
    int32_t s = 256 + ofs * (int32_t)per;
    if (s < 32) s = 32;
    v = v * (uint32_t)s >> 8;
    return v ? v : 1u;
}
static uint16_t dr_a(uint32_t a, int32_t ofs) { a = dr_scale(a, ofs, 12u); return (uint16_t)(a > 32767u ? 32767u : a); }

static const uint32_t DR_SEMI_Q16[25] = {      /* 2^(k/12), k = -12..12 */
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65536,
    69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072};
static const uint16_t DR_KICK_HZ10[12] = {327, 346, 367, 389, 412, 437, 462, 490, 519, 550, 583, 617};   /* C1..B1 */

/* one sound, its parameters drawn from rng in a fixed order (never reorder: it would change every kit) */
static void dr_snd_make(dr_snd_t *p, uint32_t kind, uint32_t *rng, uint32_t kick_hz10, const int8_t *ofs)
{
    uint32_t hi = 0, lo = 0, swp = 1, tdec = 1, ndec = 1, tail = 0, tl = 0, nl = 0, f1 = 0, f2 = 0, bursts = 1, blen = 0;
    int32_t tune = ofs[0] < -12 ? -12 : ofs[0] > 12 ? 12 : ofs[0], dec = ofs[1], tone = ofs[2], punch = ofs[3];
    switch (kind) {
    case DK_KICK:
        lo = kick_hz10; hi = dr_jit(rng, 1600, 25); swp = dr_jit(rng, 35, 40); tdec = dr_jit(rng, 230, 35);
        ndec = 3; tl = 32000; nl = dr_jit(rng, 7000, 40); f1 = 24000; f2 = 2500;
        hi = dr_scale(hi, punch, 14u); nl = dr_scale(nl, punch, 10u);
        break;
    case DK_SNARE:
        lo = dr_jit(rng, 1850, 15); hi = lo * 3u / 2u; swp = 15; tdec = dr_jit(rng, 70, 30); ndec = dr_jit(rng, 130, 35);
        tl = 17000; nl = dr_jit(rng, 26000, 15); f1 = dr_jit(rng, 24000, 15); f2 = dr_jit(rng, 1400, 30);
        tl = dr_scale(tl, punch, 10u);
        break;
    case DK_HAT:                                /* closed, and (ndec longer) open */
        ndec = dr_jit(rng, 35, 35); nl = 30000; f1 = 32767; f2 = dr_jit(rng, 20000, 12);
        break;
    case DK_CLAP:
        bursts = 3; blen = dr_jit(rng, 441, 25); ndec = dr_jit(rng, 4, 25); tail = dr_jit(rng, 120, 35);
        nl = 30000; f1 = dr_jit(rng, 10000, 20); f2 = dr_jit(rng, 3000, 25);
        break;
    case DK_TOM:
        lo = kick_hz10 * 3u; hi = lo * 2u; swp = dr_jit(rng, 40, 30); tdec = dr_jit(rng, 180, 35);
        ndec = 3; tl = 32000; nl = 4000; f1 = 20000; f2 = 2500;
        hi = dr_scale(hi, punch, 10u);
        break;
    default:                                    /* DK_CLAVE */
        lo = hi = dr_jit(rng, 20000, 20); tdec = dr_jit(rng, 18, 30); tl = 32000;
        break;
    }
    p->kind = (uint8_t)kind;
    p->inc_lo = dr_inc((uint32_t)((uint64_t)lo * DR_SEMI_Q16[tune + 12] >> 16));   /* KNOB 1: tune, a semitone a step */
    p->inc_hi = dr_inc((uint32_t)((uint64_t)hi * DR_SEMI_Q16[tune + 12] >> 16));
    if (p->inc_hi < p->inc_lo) p->inc_hi = p->inc_lo;
    p->sweep_k = dr_decay(swp);
    p->tone_k = dr_decay(dr_scale(tdec, dec, 12u));                     /* KNOB 2: decay */
    p->noise_k = dr_decay(bursts > 1u ? ndec : dr_scale(ndec, dec, 12u));
    p->tail_k = bursts > 1u ? dr_decay(dr_scale(tail, dec, 12u)) : p->noise_k;
    p->tone_lvl = (uint16_t)(tl > 32767u ? 32767u : tl);
    p->noise_lvl = (uint16_t)(nl > 32767u ? 32767u : nl);
    p->a1 = dr_a(f1, tone); p->a2 = dr_a(f2, tone);                     /* KNOB 3: tone (KNOB 4 punch, above) */
    if (p->a2 > p->a1 - (p->a1 >> 3)) p->a2 = (uint16_t)(p->a1 - (p->a1 >> 3));   /* (a band left to hear) */
    p->bursts = (uint8_t)bursts;
    p->burst_len = (uint16_t)blen;
    p->gain = 4096;
}

static int32_t dr_peak(const dr_snd_t *p, uint32_t s)   /* one hit at velocity 127 with gain 1: its peak */
{
    static int32_t buf[2u * 256u];
    dr_voice_t d;
    uint32_t f, i;
    int32_t pk = 0;
    memset(&d, 0, sizeof d);
    d.vel = 127u;
    dr_start(&d, p, s);
    for (f = 0; f < DR_MEASURE && d.on; f += 256u) {
        memset(buf, 0, sizeof buf);
        dr_run(&d, p, buf, 256u, 32767);
        for (i = 0; i < 256u; i++) { int32_t a = buf[2u * i] < 0 ? -buf[2u * i] : buf[2u * i]; if (a > pk) pk = a; }
    }
    return pk;
}

static const uint16_t DR_TARGET[6] = {9500, 8500, 6500, 8000, 9000, 7000};   /* by kind: one hit's peak */

static void dr_kit_make(dr_kit_t *k, uint32_t seed, uint32_t root, const int8_t *ofs)
{
    static const int8_t zero[4];
    uint32_t x = seed ^ 0xD2C0FFEEu, *rng = seed ? &x : 0, kick, s;
    int8_t o[4];
    if (!x) x = 1;
    if (!ofs) ofs = zero;
    for (s = 0; s < 4u; s++) o[s] = (int8_t)(ofs[s] < -16 ? -16 : ofs[s] > 16 ? 16 : ofs[s]);
    memset(k, 0, sizeof *k);
    kick = seed ? DR_KICK_HZ10[root % 12u] : 500u;   /* the starter: 50 Hz; a monster: tuned to its root */
    k->extra = (uint8_t)(seed ? (seed_next(&x) >> 16) * 3u >> 16 : 0u);
    dr_snd_make(&k->snd[DR_KICK], DK_KICK, rng, kick, o);
    dr_snd_make(&k->snd[DR_SNARE], DK_SNARE, rng, kick, o);
    dr_snd_make(&k->snd[DR_CHAT], DK_HAT, rng, kick, o);
    dr_snd_make(&k->snd[DR_OHAT], DK_HAT, rng, kick, o);
    k->snd[DR_OHAT].noise_k = dr_decay(dr_scale(seed ? dr_jit(rng, 320, 30) : 320u, o[1], 12u));
    k->snd[DR_OHAT].tail_k = k->snd[DR_OHAT].noise_k;
    k->snd[DR_OHAT].a2 = (uint16_t)(k->snd[DR_OHAT].a2 * 15u / 16u);
    dr_snd_make(&k->snd[DR_EXTRA], DK_CLAP + k->extra, rng, kick, o);
    for (s = 0; s < DR_N; s++) {                /* each to its level */
        dr_snd_t *p = &k->snd[s];
        int32_t pk = dr_peak(p, s), g;
        g = pk > 0 ? (int32_t)((uint32_t)DR_TARGET[p->kind] * 4096u / (uint32_t)pk) : 4096;
        p->gain = g > 32767 ? 32767 : g;
    }
}

/* ---- the cry: up to 5 taps of the rhythm that summoned it, each a hit and its gap (cry_t, coded: gap | hit << 4) */
#define DRC_KICK_SNARE 5u                       /* (a hit code: kick and snare together) */
static void cry_make_drum(cry_t *c, const summon_t *s, const monster_seed_t *m)
{
    uint8_t q[SUMMON_MAX];
    uint32_t rng = m->seed ^ 0xF111F111u, cnt, start, i;
    if (!rng) rng = 1;
    c->n = 0;
    if (s->n < SUMMON_MIN) return;
    summon_gaps(s, q);                          /* (seed.h: each gap in half-medians, 1..8) */
    cnt = s->n < CRY_MAX ? s->n : CRY_MAX;
    start = (seed_next(&rng) >> 16) * (s->n - cnt + 1u) >> 16;
    for (i = 0; i < cnt; i++) {
        uint32_t k = start + i, gap = k + 1u < s->n ? q[k] : 2u, hit, r = seed_next(&rng) >> 30;
        if (gap > 8u) gap = 8u;
        hit = i == 0u ? DR_KICK : gap >= 4u ? DR_SNARE : r == 0u ? DR_EXTRA : r == 1u ? DR_CHAT : DR_SNARE;
        if (i == 0u && (r & 1u)) hit = DRC_KICK_SNARE;
        c->note[i] = (int8_t)(hit << 4 | gap);
    }
    c->n = (uint8_t)cnt;
}

/* the fill: the taps twice, the second time with a soft snare between the wider ones, then kick and open hat */
#define DRC_EV 24u
typedef struct {
    uint8_t mask[DRC_EV], vel[DRC_EV], gap[DRC_EV];   /* hits (bit = DR_...), velocity, units to the next */
    uint8_t n, pos;
    uint32_t left, unit;                        /* frames to the next event, a unit (a 32nd) */
    volatile uint32_t trig;                     /* counts the hits (the screen pops a note on each) */
} dr_cry_t;

static void dr_cry_start(dr_cry_t *cp, const cry_t *c, uint32_t unit)   /* (audio, or silent) */
{
    uint32_t pass, i, n = 0;
    for (pass = 0; pass < 2u; pass++)
        for (i = 0; i < c->n && n + 2u < DRC_EV; i++) {
            uint32_t hit = (uint8_t)c->note[i] >> 4, gap = (uint8_t)c->note[i] & 15u;
            if (!gap) gap = 2u;
            cp->mask[n] = (uint8_t)(hit == DRC_KICK_SNARE ? 1u << DR_KICK | 1u << DR_SNARE : 1u << (hit < DR_N ? hit : 0u));
            cp->vel[n] = (uint8_t)(pass ? 120u : 100u);
            if (pass && gap >= 2u) {            /* the second time: a ghost note half way */
                cp->gap[n++] = (uint8_t)(gap / 2u);
                cp->mask[n] = 1u << DR_SNARE; cp->vel[n] = 64u; cp->gap[n++] = (uint8_t)(gap - gap / 2u);
            } else cp->gap[n++] = (uint8_t)gap;
        }
    cp->mask[n] = 1u << DR_KICK | 1u << DR_OHAT; cp->vel[n] = 127u; cp->gap[n++] = 0u;
    cp->n = (uint8_t)(c->n ? n : 0u);
    cp->pos = 0;
    cp->left = 0;
    cp->unit = unit ? unit : 1u;
}

static int dr_cry_busy(const dr_cry_t *cp, const dr_voice_t *v) { return cp->pos < cp->n || dr_busy(v); }

static void dr_cry_render(dr_cry_t *cp, dr_voice_t *v, const dr_kit_t *k, int32_t *out, uint32_t n, int32_t vol)
{
    uint32_t done = 0;
    while (done < n) {
        uint32_t len = n - done, s;
        if (!cp->left && cp->pos < cp->n) {
            for (s = 0; s < DR_N; s++)
                if (cp->mask[cp->pos] >> s & 1u) dr_hit(&v[s], cp->vel[cp->pos]);
            cp->left = cp->gap[cp->pos] * cp->unit;
            cp->pos++;
            cp->trig++;
        }
        if (cp->left) {
            if (len > cp->left) len = cp->left;
            cp->left -= len;
        }
        dr_render(v, k, out + 2u * done, len, vol);
        done += len;
    }
}

#endif
