/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher's patterns (firmware/src/seq.h): the bank fits a slot; a step toggles on and off; live recording sets and
 * never takes away; a tick goes to the nearest 16th; a hit's level; a note's length, and moving it; a broken load is
 * mended or fresh. (The band playing them:
 * tests/seq_test.py.) */
#include <stdio.h>
#include <string.h>
#include "../firmware/src/seq.h"
#include "../firmware/src/store.h"

static int fails;
static void check(int ok, const char *what) { printf("pattern: %-68s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

int main(void)
{
    static seq_bank_t b, t;
    seq_pat_t *p;
    uint32_t step, i, ok;
    monster_seed_t m = {0xABCDu, FAM_HOUND, 4, FAM_HOUND, 0}, d = {0x1234u, FAM_DRUMMER, 2, 0, 0}, back;
    static const int8_t ofs[4] = {1, -2, 3, -4};

    check(sizeof b <= SLOT_MAX && sizeof b <= SECTOR_MAX, "8 patterns fit a slot (and would a blob)");
    seq_clear(&b);
    p = &b.pat[0];
    check(b.ver == SEQ_VER && !p->who[0].on && !seq_step_has(p, 0, 0), "a fresh bank: the starter kit, nothing on");
    seq_toggle(p, 0, 4, 1, 0);
    seq_toggle(p, 0, 4, 0, 0);
    check(p->drum[4] == 3u && seq_step_has(p, 0, 4), "the drums: a snare and a kick on step 5");
    seq_toggle(p, 0, 4, 1, 0);
    check(p->drum[4] == 1u, "the snare again: off, the kick stays");
    seq_toggle(p, 2, 0, 60, 90);
    check(p->note[1][0] == 60u && p->vel[1][0] == 90u, "track 2: C4 on step 1, its velocity kept");
    seq_toggle(p, 2, 0, 64, 0);
    check(p->note[1][0] == 64u && p->vel[1][0] == SEQ_VEL, "another note there: it takes the place");
    seq_toggle(p, 2, 0, 64, 0);
    check(!seq_step_has(p, 2, 0), "the same note again: off");
    seq_put(p, 0, 4, 2, 0);
    seq_put(p, 0, 4, 2, 0);
    check(p->drum[4] == 5u, "recorded twice: the hat is on, once (nothing taken away)");
    check(seq_quant(0, &step) == 0 && step == 0u, "tick 0: step 1");
    check(seq_quant(2, &step) == 0 && step == 0u, "2 ticks late: still step 1");
    check(seq_quant(3, &step) == 1 && step == 1u, "3 ticks on: step 2, the one coming");
    check(seq_quant(95, &step) == 1 && step == 0u, "the last tick of the bar: the next bar's first step");
    check(seq_quant(6u * 16u * 5u + 6u * 7u + 1u, &step) == 0 && step == 7u, "in the 6th bar: wrapped round the 16");
    seq_who_set(&p->who[1], &m, ofs);
    seq_who_set(&p->who[0], &d, 0);
    seq_who_get(&p->who[1], &back);
    check(back.seed == m.seed && back.family == m.family && back.root == m.root && p->who[1].ofs[3] == -4 &&
          seq_who_is(&p->who[1], m.seed, m.family, m.root) && !seq_who_is(&p->who[1], m.seed, m.family, 5),
          "who plays a track: its seed, family, root and knobs");
    seq_clear_track(p, 0);
    ok = 1;
    for (i = 0; i < SEQ_STEPS; i++) ok &= !p->drum[i];
    check(ok && p->note[1][0] == 0u, "the drums cleared");

    seq_toggle(p, 0, 9, 1, 0);                  /* levels: a snare on 10 */
    check(seq_level(p, 9, 1) == SEQ_NORM && seq_hit_vel(p, 9, 1) == SEQ_VEL, "a hit put in: NORM");
    seq_set_level(p, 9, 1, SEQ_LOUD);
    check(seq_hit_vel(p, 9, 1) == 127u, "made LOUD: velocity 127");
    seq_set_level(p, 9, 1, SEQ_SOFT);
    check(seq_level(p, 9, 1) == SEQ_SOFT && !(p->loud[9] & 2u), "then SOFT: soft, no longer loud");
    seq_set_level(p, 9, 0, SEQ_LOUD);
    check(!p->loud[9] && !(p->drum[9] & 1u), "a level for a hit that is off: nothing");
    seq_toggle(p, 0, 9, 1, 0);
    seq_toggle(p, 0, 9, 1, 0);
    check(seq_level(p, 9, 1) == SEQ_NORM, "off and on again: NORM, its old level gone");
    seq_toggle(p, 3, 2, 67, 90);                /* lengths, moving a note */
    p->len[2][2] = 4;
    seq_toggle(p, 3, 2, 69, 0);
    check(p->note[2][2] == 69u && p->len[2][2] == 4u, "another note over one: it keeps the length");
    seq_move(p, 3, 2, 7);
    check(!p->note[2][2] && p->note[2][7] == 69u && p->len[2][7] == 4u && p->vel[2][7] == SEQ_VEL, "moved to step 8: its length and velocity go too");
    seq_put(p, 3, 11, 50, 100);
    check(p->len[2][11] == 1u, "a note recorded on an empty step: one step long");

    t = b;
    seq_check(&t);
    check(!memcmp(&t, &b, sizeof t), "a good bank passes the check unchanged");
    t.pat[3].drum[2] = 0xFF; t.pat[3].note[0][5] = 200; t.pat[5].who[2].family = 99; t.pat[5].who[2].on = 1;
    t.pat[1].who[0] = t.pat[0].who[1];          /* a Hound on the drums */
    t.pat[2].who[3].ofs[1] = 70; t.cur = 12; t.pat[4].len[1][3] = 40; t.pat[4].loud[6] = 0x1F;
    seq_check(&t);
    check(t.pat[3].drum[2] == SEQ_HITS && !t.pat[3].note[0][5] && !t.pat[5].who[2].on && !t.pat[1].who[0].on &&
          !t.pat[2].who[3].ofs[1] && t.cur == 0u && t.pat[0].who[1].on && t.pat[4].len[1][3] == 1u && !t.pat[4].loud[6], "a broken one: each wrong thing mended, the rest kept");
    t.ver = 7;
    seq_check(&t);
    check(t.ver == SEQ_VER && !t.pat[0].who[1].on, "another version: a fresh bank");

    printf(fails ? "pattern: %d FAILED\n" : "pattern: all ok\n", fails);
    return fails != 0;
}
