/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher: a played phrase becomes a monster's seed. Pure functions, no platform: tests/seed_test.c runs them on
 * a computer, dinghy.c will call them on the FM-1.
 *
 *   summon_reset(&s)            start listening
 *   summon_add(&s, note, ms)    a key or a MIDI note on, with its press time (fm1_ms); 0 = taken, -1 = full
 *   summon_release(&s, note, ms) its key let go: how long it was held
 *   summon_held(&s)             notes still held (the shrine waits for them)
 *   summon_close(&s, ms)        the end: what is still held counts as held until now
 *   summon_read(&s, &m)         0 = a monster in m; -1 = too few notes (the shrine is silent)
 *
 * Two layers (docs: "FM Rancher: Summoning and Monster Voice"):
 *   family  read loosely: the mode the notes fit best (7 modes, or Wild), or a secret shape
 *   seed    read a little strictly: FNV-1a over the intervals and a short/long rhythm, so the same tune, in any key
 *           and at any tempo, with ordinary timing wobble, gives the same monster
 *   root    the best-fitting mode's tonic: the colour variant
 *
 * Two shapes are not tunes at all: one key tapped in a rhythm (3 taps or more) is a percussion monster, a DRUMMER,
 * its seed from the rhythm read finely (each gap in half-medians); one note held long (DRONE_MS) is a DRONE, its seed
 * from how long (a bucket a second).
 *
 * The chip's rules: integers only, 32-bit arithmetic, no division at all here. */
#ifndef SEED_H
#define SEED_H
#include <stdint.h>

#define SUMMON_MAX  16u             /* notes in a phrase; a MIDI file counts its first 16 */
#define SUMMON_MIN  3u
#define CHORD_MS    40u             /* a press this close to the last one is the same chord: its lowest note counts */
#define DRONE_MS    1500u           /* one note held this long: a Drone */

enum {                              /* families, by mode */
    FAM_SPRITE, FAM_HOUND, FAM_WISP, FAM_ROAMER, FAM_SHADE, FAM_BEAST, FAM_HEX, FAM_WILD,
    /* secret shapes: checked first, they replace the family */
    FAM_DRONE, FAM_GLITCH, FAM_DREAMER, FAM_MIRROR, FAM_METRONOME,
    /* a rhythm on one key: percussion (not a secret: the shrine says so) */
    FAM_DRUMMER,
    FAM_COUNT
};

typedef struct {
    uint8_t note[SUMMON_MAX];
    uint32_t t[SUMMON_MAX];         /* press times, ms */
    uint16_t dur[SUMMON_MAX];       /* how long each was held, ms (0: still held) */
    uint8_t n;
} summon_t;

typedef struct {
    uint32_t seed;                  /* builds the sprite, the name, the voice */
    uint8_t family;                 /* FAM_... */
    uint8_t root;                   /* 0..11, C = 0: the palette */
    uint8_t mode_family;            /* the family the mode gives, also for a secret shape */
    uint8_t out_of_scale;           /* notes outside the best-fitting mode */
} monster_seed_t;

/* the 7 modes as pitch-class masks from their tonic (bit k = k semitones up), in FAM_ order */
static const uint16_t MODE_MASK[7] = {
    0x0AD5u,                        /* Lydian      0 2 4 6 7 9 11 */
    0x0AB5u,                        /* Ionian      0 2 4 5 7 9 11 */
    0x06ADu,                        /* Dorian      0 2 3 5 7 9 10 */
    0x06B5u,                        /* Mixolydian  0 2 4 5 7 9 10 */
    0x05ADu,                        /* Aeolian     0 2 3 5 7 8 10 */
    0x05ABu,                        /* Phrygian    0 1 3 5 7 8 10 */
    0x056Bu,                        /* Locrian     0 1 3 5 6 8 10 */
};

static int fam_secret(uint32_t fam) { return fam >= FAM_DRONE && fam <= FAM_METRONOME; }

static void summon_reset(summon_t *s) { s->n = 0; }

static int summon_add(summon_t *s, uint32_t note, uint32_t ms)
{
    if (note > 127u) return 0;
    if (s->n && ms - s->t[s->n - 1u] < CHORD_MS) {     /* part of the last chord: keep the lowest note */
        if (note < s->note[s->n - 1u]) s->note[s->n - 1u] = (uint8_t)note;
        return 0;
    }
    if (s->n >= SUMMON_MAX) return -1;
    s->note[s->n] = (uint8_t)note;
    s->t[s->n] = ms;
    s->dur[s->n] = 0;
    s->n++;
    return 0;
}

static void summon_release(summon_t *s, uint32_t note, uint32_t ms)
{
    uint32_t i = s->n, d;
    while (i--)
        if (s->note[i] == note && !s->dur[i]) {
            d = ms - s->t[i];
            s->dur[i] = (uint16_t)(d < 1u ? 1u : d > 65535u ? 65535u : d);
            return;
        }
}
static uint32_t summon_held(const summon_t *s)
{
    uint32_t i, k = 0;
    for (i = 0; i < s->n; i++) k += !s->dur[i];
    return k;
}
static void summon_close(summon_t *s, uint32_t ms)
{
    uint32_t i;
    for (i = 0; i < s->n; i++)
        if (!s->dur[i]) summon_release(s, s->note[i], ms);
}

static uint32_t pc_of(uint32_t note)            /* note % 12 without a division (notes are 0..127) */
{
    while (note >= 12u) note -= 12u;
    return note;
}

static uint32_t fnv1a(uint32_t h, uint32_t byte) { return (h ^ (byte & 0xFFu)) * 16777619u; }

static uint32_t summon_median(const summon_t *s)   /* the median gap between presses (the lower middle one) */
{
    uint32_t g[SUMMON_MAX], k = s->n - 1u, i, j, med;
    for (i = 0; i < k; i++) {
        uint32_t v = s->t[i + 1u] - s->t[i];
        for (j = i; j && g[j - 1u] > v; j--) g[j] = g[j - 1u];   /* insertion sort, 15 at most */
        g[j] = v;
    }
    med = g[(k - 1u) >> 1];
    return med ? med : 1u;
}

/* each gap in half-medians, rounded, 1..8 (a rhythm read finely: 2 = the usual gap, 3 dotted, 4 twice as long) */
static void summon_gaps(const summon_t *s, uint8_t *q)
{
    uint32_t med = summon_median(s), i, k;
    for (i = 0; i + 1u < s->n; i++) {
        uint32_t v = s->t[i + 1u] - s->t[i];
        for (k = 1; k < 8u && 4u * v >= med * (2u * k + 1u); k++) {}   /* round(2 v / med), no division */
        q[i] = (uint8_t)k;
    }
}

/* gaps between presses: long when at least 1.5x the median, else short */
static void summon_rhythm(const summon_t *s, uint8_t *lng)
{
    uint32_t k = s->n - 1u, i, med = summon_median(s);
    for (i = 0; i < k; i++) {
        uint32_t v = s->t[i + 1u] - s->t[i];
        lng[i] = (uint8_t)(v * 2u >= med * 3u);
    }
}

/* the mode the notes fit best: +1 a note in it, -2 one outside. Ties: the tonic is the last note, then the first,
 * then the more often played; then the order of the modes, the roots counted up from the first note, so a
 * transposed tune always lands on the same mode */
static void summon_mode(const summon_t *s, uint32_t *fam, uint32_t *root, uint32_t *outside)
{
    uint32_t cnt[12] = {0}, i, m, k, first = pc_of(s->note[0]), last = pc_of(s->note[s->n - 1u]);
    int32_t best = -0x7FFFFFFF, best_tie = -1;
    for (i = 0; i < s->n; i++) cnt[pc_of(s->note[i])]++;
    *fam = 0; *root = first; *outside = s->n;
    for (m = 0; m < 7u; m++) {
        for (k = 0; k < 12u; k++) {
            uint32_t r = first + k, in = 0, p;
            int32_t score, tie;
            if (r >= 12u) r -= 12u;
            for (p = 0; p < 12u; p++) {
                uint32_t rel = p >= r ? p - r : p + 12u - r;
                if ((MODE_MASK[m] >> rel) & 1u) in += cnt[p];
            }
            score = (int32_t)in - 2 * (int32_t)(s->n - in);
            tie = (r == last ? 64 : 0) + (r == first ? 32 : 0) + (int32_t)cnt[r];
            if (score > best || (score == best && tie > best_tie)) {
                best = score; best_tie = tie;
                *fam = m; *root = r; *outside = s->n - in;
            }
        }
    }
    if (*outside >= 3u) *fam = FAM_WILD;
}

/* the secret shapes, checked before the mode; 0 = none */
static uint32_t summon_secret(const summon_t *s)
{
    uint32_t n = s->n, i, run = 0, best_run = 0, seen = 0, distinct = 0;
    int32_t dir = 0;
    for (i = 1; i < n && s->note[i] == s->note[0]; i++) {}
    if (i == n) return FAM_DRUMMER;                     /* one key, tapped: a rhythm */
    for (i = 1; i < n; i++) {                           /* a chromatic run of 6 notes or more */
        int32_t d = (int32_t)s->note[i] - (int32_t)s->note[i - 1u];
        if ((d == 1 || d == -1) && d == dir) run++;
        else run = (d == 1 || d == -1) ? 1u : 0u;
        dir = d;
        if (run > best_run) best_run = run;
    }
    if (best_run >= 5u) return FAM_GLITCH;
    for (i = 0; i < n; i++) {
        uint32_t b = 1u << pc_of(s->note[i]);
        if (!(seen & b)) { seen |= b; distinct++; }
    }
    if (distinct >= 5u && (!(seen & 0xAAAu) || !(seen & 0x555u)))
        return FAM_DREAMER;                             /* all in one whole-tone scale, 5 of its 6 notes at least */
    if (n >= 5u) {                                      /* the same backwards */
        for (i = 0; i < n >> 1 && s->note[i] == s->note[n - 1u - i]; i++) {}
        if (i == n >> 1) return FAM_MIRROR;
    }
    if (n == SUMMON_MAX) {                              /* 16 notes, every gap the same length (within 12 %) */
        uint32_t lo = 0xFFFFFFFFu, hi = 0;
        for (i = 1; i < n; i++) {
            uint32_t v = s->t[i] - s->t[i - 1u];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        if (hi * 100u <= lo * 125u) return FAM_METRONOME;   /* hi/lo <= 1.25: each gap within ~12 % of the middle */
    }
    return 0;
}

static int summon_read(const summon_t *s, monster_seed_t *m)
{
    uint8_t lng[SUMMON_MAX];
    uint32_t h = 2166136261u, i, fam, root, outside, secret;
    if (s->n == 1u && s->dur[0] >= DRONE_MS) {         /* one note, held: a Drone, as long as it was held */
        uint32_t d = s->dur[0] - DRONE_MS, b = 0;
        while (d >= 1000u && b < 5u) { d -= 1000u; b++; }
        h = fnv1a(fnv1a(h, 0xD0u), b);
        m->seed = h;
        m->family = FAM_DRONE;
        m->mode_family = FAM_HOUND;
        m->root = (uint8_t)pc_of(s->note[0]);
        m->out_of_scale = 0;
        return 0;
    }
    if (s->n < SUMMON_MIN) return -1;
    summon_rhythm(s, lng);
    for (i = 1; i < s->n; i++) {                        /* the intervals, clamped to +-24 */
        int32_t d = (int32_t)s->note[i] - (int32_t)s->note[i - 1u];
        d = d > 24 ? 24 : d < -24 ? -24 : d;
        h = fnv1a(h, (uint32_t)(d + 24));
    }
    h = fnv1a(h, 0xFFu);
    for (i = 0; i + 1u < s->n; i++) h = fnv1a(h, lng[i]);
    h = fnv1a(h, s->n);
    summon_mode(s, &fam, &root, &outside);
    secret = summon_secret(s);
    if (secret == FAM_DRUMMER) {                        /* the rhythm, read finely, is all it is */
        uint8_t q[SUMMON_MAX];
        summon_gaps(s, q);
        h = fnv1a(2166136261u, 0xD7u);
        for (i = 0; i + 1u < s->n; i++) h = fnv1a(h, q[i]);
        h = fnv1a(h, s->n);
        root = pc_of(s->note[0]);
    }
    m->seed = h ? h : 1u;                               /* (xorshift never leaves 0) */
    m->mode_family = (uint8_t)fam;
    m->family = (uint8_t)(secret ? secret : fam);
    m->root = (uint8_t)root;
    m->out_of_scale = (uint8_t)outside;
    return 0;
}

/* the generator every trait is drawn from, in a fixed order: same seed, same monster */
static uint32_t seed_next(uint32_t *x)
{
    uint32_t v = *x;
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    return *x = v;
}

static const char *const FAMILY_NAME[FAM_COUNT] = {
    "SPRITE", "HOUND", "WISP", "ROAMER", "SHADE", "BEAST", "HEX", "WILD",
    "DRONE", "GLITCH", "DREAMER", "MIRROR", "METRONOME", "DRUMMER",
};

#endif
