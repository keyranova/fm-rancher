/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher, on Dinghy (the smallest FM-1 firmware to build your own on): play a phrase at the shrine and a monster
 * hatches from it (seed.h), with a voice of its own (voice.h), a look and a name (sprite.h); keep up to 8 on the ranch
 * (ranch.h). Below it, platform.c is done (updates, the USB rescue, MIDI over USB and the TRS jack, USB audio, keys,
 * knobs, LEDs, the screen, flash storage; the FM-1 and the SMK-37), and the kit_*.h files bring what OberVave has grown.
 *
 *   keys       play the active monster's instrument, 4 voices: one of Felucca's engines or FM, picked by its family
 *              and seed (engines.h; none yet: a sine); a Drummer plays its drum kit (drums.h: C kick, D snare, E its
 *              extra, F# hat, A# open hat); out over USB-MIDI too
 *   the screens
 *     MONSTER  its name, family, instrument, look; PLAY its cry, KNOB 1-4 its instrument's own four (engines.h: in
 *              its range, kept; a Drummer's TUNE DECAY TONE PUNCH), REC the shrine listens, HOME the shrine, SEL the
 *              ranch, SEQ the band
 *     SHRINE   REC: it listens; SEL the ranch; HOME the monster; a whisper now and then
 *     LISTEN   play up to 16 notes (keys or MIDI), or tap a rhythm on one key (a Drummer), or hold one note (a
 *              Drone); PLAY, or 2 s of quiet with nothing held, ends it; HOME cancels
 *     HATCH    the egg, then who came: SAVE keeps it, HOME lets it go; one already on the ranch is simply there again
 *     RANCH    SELECT turns through them, SEL makes one active, EDIT twice lets one go, HOME back
 *     SEQ      the band (seq.h): 4 tracks of 16 steps, on the white keys' lights: the drums (the starter kit or a
 *              Drummer) and three monsters. SELECT the track, PRESETS who plays it, ALGORITHM the pattern (8),
 *              KNOB 1-4 its sound; hold a step's key and play a note (or let go: the step on / off); PLAY runs the
 *              clock, REC records what the keys play into it, quantized; EDIT twice clears the track; SEQ, HOME back.
 *              The patterns live in flash slot 0. The band plays whenever the transport runs, on any screen
 *   OCT- OCT+  the octave (kept in flash)
 *   PRESETS    turns through the ranch's monsters (MONSTER: the next one plays; RANCH: moves the choice). The MIDI
 *              channel (OMNI or 1..16) is on the GLOBAL page, KNOB 1
 *   GLO        the GLOBAL page: KNOB 1 MIDI channel, KNOB 2 SYNC AUTO / INTERNAL, KNOB 3 tempo, KNOB 4 the click,
 *              PLAY starts / stops the transport, REC tapped = tap tempo, SELECT pressed = VIBE LINK OFF > ON >
 *              CONTROL (FM-1); GLO or HOME = back
 *   MASTER     the volume (platform.c); MIDI CC 7 too
 *   MIDI in    notes from USB or the TRS jack, with velocity; pitch bend (+-2), the mod wheel (vibrato), the sustain
 *              pedal, all notes off; a MIDI clock (24 a quarter, START / STOP) runs the transport, locked to it
 *   USB        audio into any DAW or phone (16-bit stereo, 44.1 / 48 kHz), FM-1 Mirror, the backup page
 *   SMK-37     the keys with velocity, the outer keys too, the pads (white keys F3..G5, lit while they sound), the
 *              pitch wheel bends +-2 semitones
 *
 * Rules of the road (the chip has no FPU and no libgcc): integers only, no float, no 64-bit division.
 * tests/host.c runs this file on a computer: the screen as a PNG, the sound as a WAV.
 * What platform.c and the kit offer: docs/API.md. The chip's rules: docs/RULES.md. */
#include <stdint.h>
static void app_idle(void);
static void clock_rt(uint32_t st);
#define LCD_IDLE app_idle                       /* while the screen's DMA runs: MIDI in (platform.c) */
#define MIDI_RT_HOOK(st) clock_rt(st)           /* clock and transport as they arrive (usb.c, midi_uart.c): kit_clock.h */
#define LCD_MIRROR 1                            /* what is painted also goes to FM-1 Mirror: kit_mirror.h */
#define APP_NAME "RANCHER"                      /* (the rescue and crash screens) */
#define STORE_MAGIC 0x434E4152u                 /* "RANC": this fork's settings and ranch, never another Dinghy's */
#define CV_MAX (240u * 96u)                     /* a canvas as big as the monster at 6 pixels a cell */
#include "platform.c"
#if BOARD_SMK37
#include "smk_wheel.h"
#endif

/* ---- the sound (runs in the audio ISR: keep it short, no flash, no screen) */
#define NV 4u                                   /* voices */
#include "voice.h"                              /* FM Rancher: the cry, and the 2-operator FM (seed.h: summoning) */
#include "engines.h"                            /* its instrument: Felucca's engines (firmware/engines), or the FM */
#include "sprite.h"                             /* its look and its name, from the seed */
#include "ranch.h"                              /* the monsters kept */
#include "drums.h"                              /* the drums: the starter kit, a Drummer's kit */
#include "seq.h"                                /* the band's patterns */
static fm_voice_t voice[NV];                    /* the keys play the active monster's voice */
static mv_patch_t patches[2];                   /* its voice: the main loop writes the one the audio is not reading, */
static volatile uint32_t patch_i;               /* then points the audio at it */
static const fm_patch_t PLAIN = {256, 0, 0, 32000, 0, 48, 6, 0, 0, 0, 150};   /* no monster yet: a sine (FM, no index) */
static monster_seed_t mon;                      /* the monster the keys play (mon_ok 0: none) */
static uint32_t mon_ok;
static int8_t mon_ofs[4];                       /* its KNOB 1-4 */
static cry_t cry;
static volatile uint32_t cry_root;
static cry_play_t cry_play;                     /* audio only */
static volatile uint32_t cry_req;               /* main loop: +1 = sing the cry */
static uint32_t cry_seen;
static sprite_t mon_sprite;
static uint16_t mon_pal[SP_NCOL];
static char mon_name[12];
static summon_t phrase;                         /* what the shrine heard */
static uint32_t listening, heard_t;             /* (play: a note on while listening is taken) */
static volatile int32_t wheel_q12;              /* the SMK-37's pitch wheel, 1/4096 semitone (MIDI's bend: kit_midi.h) */
static volatile uint32_t click_on;              /* the click on the beat (the GLOBAL page) */
static uint32_t click_left, click_wait, click_inc, click_ph, vib_ph;
/* the drums: the keys' kit (a Drummer's, or on SEQ the drum track's), the drum track's; their voices */
static dr_kit_t kkit[2], skit[2];               /* (as the patches: the main loop writes the one not read) */
static volatile uint32_t kki, ski;
static dr_voice_t kdr[DR_N];                    /* the keys' hits: the main loop starts them */
static dr_voice_t cdr[DR_N], sdr[DR_N];         /* the cry's, the drum track's: the audio starts them */
static dr_cry_t dcry;                           /* a Drummer's cry: a fill (audio only) */
static volatile uint32_t keys_drum, mon_drum;   /* the keys play drums; the active monster is a Drummer */
/* the band (seq.h): the patterns, the monster tracks' instruments and voices, what the clock is on */
static seq_bank_t bank;
static mv_patch_t spatch[SEQ_MON][2];
static volatile uint32_t spi[SEQ_MON];
static fm_voice_t sv[SEQ_MON];                  /* one voice a monster track (audio only) */
static volatile uint32_t seq_tick_now, seq_step_now;   /* the clock's tick and 16th (audio writes) */
static volatile uint32_t seq_skip[SEQ_TRK];     /* live: a step just played by hand, not again (step+1 | hits << 8) */
static struct { uint16_t ofs; uint8_t trk, what, vel; } sev[32];   /* this block's steps, at their frame (audio) */
static uint32_t sev_n, blk0;

static int32_t sine(uint32_t ph)                /* a full cycle over 2^32 -> -32767..32767 (a refined parabola, ~0.1 %) */
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y, ay;
    y = (x * (32768 - ax)) >> 13;               /* 4x(1-|x|), Q15 */
    ay = y < 0 ? -y : y;
    y += ((((y * ay) >> 15) - y) * 7373) >> 15; /* + 0.225 (y|y| - y) */
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}

/* 24 times a quarter while the transport runs (kit_clock.h, in the ISR): a beat clicks, the bar's first one higher */
static void seq_ev(uint32_t ofs, uint32_t trk, uint32_t what, uint32_t vel)
{
    if (sev_n >= sizeof sev / sizeof sev[0]) return;
    sev[sev_n].ofs = (uint16_t)ofs; sev[sev_n].trk = (uint8_t)trk; sev[sev_n].what = (uint8_t)what; sev[sev_n].vel = (uint8_t)vel;
    sev_n++;
}
static uint8_t gate_left[SEQ_MON];              /* ticks before a monster track's gate closes (audio) */
static void seq_tick(uint32_t tick, uint32_t ofs)  /* the band: a 16th every 6 ticks; a note's gate its length less half a 16th */
{
    const seq_pat_t *p = &bank.pat[bank.cur];
    uint32_t step = (tick / 6u) & (SEQ_STEPS - 1u), r = tick % 6u, t, s;
    seq_tick_now = tick;
    for (t = 0; t < SEQ_MON; t++)
        if (gate_left[t] && !--gate_left[t]) seq_ev(ofs, t + 1u, 0, 0);
    if (r == 0u) {
        uint32_t hits = p->drum[step], sk = seq_skip[0];
        seq_step_now = step;
#ifdef TRACE
        TRACE('S', step, blk0 + ofs);
#endif
        if (sk && (sk & 255u) == step + 1u) { hits &= ~(sk >> 8); seq_skip[0] = 0; }
        for (s = 0; s < DR_N; s++)
            if (hits >> s & 1u) seq_ev(ofs, 0, s, seq_hit_vel(p, step, s));
        for (t = 0; t < SEQ_MON; t++) {
            uint32_t note = p->note[t][step];
            if (seq_skip[t + 1u] == step + 1u) { seq_skip[t + 1u] = 0; continue; }
            if (note && p->who[t + 1u].on) {
                uint32_t len = p->len[t][step] ? p->len[t][step] : 1u;
                seq_ev(ofs, t + 1u, note, p->vel[t][step]);
                gate_left[t] = (uint8_t)(len * 6u - 3u);
            }
        }
    }
}
static void app_tick(uint32_t tick, uint32_t ofs)
{
    seq_tick(tick, ofs);
    if (tick % 24u || !click_on) return;
    click_wait = ofs;
    click_left = 265;                           /* 6 ms */
    click_ph = 0;
    click_inc = tick % 96u ? 155826907u : 233740360u;   /* 1.6 kHz, 2.4 kHz */
}
#define CLOCK_TICK(tick, ofs) app_tick(tick, ofs)
#include "kit_clock.h"

/* the kit's MIDI in (kit_midi.h) plays the same voices: the pedal and the channel are already applied */
static void play(uint32_t note, uint32_t vel);
static void note_pop(uint32_t note);
static void stop(uint32_t note);
static void all_off(void);
#define MIDI_NOTE(on, note, vel) ((on) ? play(note, vel) : stop(note))
#define MIDI_PANIC() all_off()
#include "kit_midi.h"

static void seq_apply(uint32_t i)               /* a step of the band, now */
{
    uint32_t t = sev[i].trk, what = sev[i].what;
#ifdef TRACE
    TRACE('H', t << 16 | (uint32_t)sev[i].vel << 8 | what, blk0 + sev[i].ofs);
#endif
    if (t == 0u) { dr_hit(&sdr[what], sev[i].vel); return; }
    if (t > SEQ_MON) return;
    if (what) {
        fm_voice_t *v = &sv[t - 1u];
        v->note = (uint8_t)what;
        v->inc = fm_inc(what);
        v->trig++;
        v->gate = (int32_t)(sev[i].vel * 64u);
    } else sv[t - 1u].gate = 0;
}

static void render_part(int32_t *out, uint32_t n, uint32_t scale, int32_t vol)   /* everything, n frames */
{
    const mv_patch_t *p = &patches[patch_i];
    const dr_kit_t *kk = &kkit[kki];
    uint32_t t;
    mv_render(voice, NV, 0, p, out, n, scale, vol);   /* the keys, bent, in the monster's instrument */
    mv_cry_render(&cry_play, p, out, n, vol);
    dr_render(kdr, kk, out, n, vol);            /* the keys' drums, a Drummer's cry */
    dr_cry_render(&dcry, cdr, kk, out, n, vol);
    dr_render(sdr, &skit[ski], out, n, vol);    /* the band */
    for (t = 0; t < SEQ_MON; t++) {
        fm_voice_t *v = &sv[t];
        if (v->amp || v->gate || v->trig != v->seen) mv_render(v, 1, 2u + t, &spatch[t][spi[t]], out, n, 65536u, vol);
    }
}

static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t i, scale, pos = 0, e;
    int32_t pitch, vol;
    sev_n = 0;
    blk0 = clk_frames;
    clock_audio(n);                             /* the transport first: its ticks for this block (the band's steps) */
    if (!clk_run) for (i = 0; i < SEQ_MON; i++) sv[i].gate = 0, gate_left[i] = 0;
    pitch = bend_q12() + wheel_q12;
    vib_ph += 137130000u;                       /* the mod wheel's vibrato: 5.5 Hz (2^32 * 5.5 * 256 / 44100 a block) */
    pitch += (sine(vib_ph) * (int32_t)midi_mod) >> 11;   /* up to +-1/2 semitone (32767 * 127 >> 11 = 2031) */
    scale = pitch_q16(pitch);
    vol = midi_vol_q15();
    if (cry_req != cry_seen) {                  /* the cry: a tune, or a Drummer's fill (a 32nd a unit) */
        cry_seen = cry_req;
        if (mon_drum) dr_cry_start(&dcry, &cry, clock_quarter() / 8u);
        else cry_start(&cry_play, &cry, &patches[patch_i].fm, cry_root);
    }
    for (e = 0; e <= sev_n; e++) {              /* rendered up to each step of the band, which starts there */
        uint32_t to = e < sev_n ? sev[e].ofs : n;
        if (to > n) to = n;
        if (to > pos) { render_part(out + 2u * pos, to - pos, scale, vol); pos = to; }
        if (e < sev_n) seq_apply(e);
    }
    for (i = 0; i < n && click_left; i++) {     /* the click */
        int32_t s;
        if (click_wait) { click_wait--; continue; }
        click_ph += click_inc;
        s = sine(click_ph) * (int32_t)click_left / 1060;   /* (fades out) */
        out[2u * i] += s;
        out[2u * i + 1u] += s;
        click_left--;
    }
}

/* ---- notes (main loop) */

static void seq_record(uint32_t note, uint32_t vel);
static uint32_t seq_live;                       /* REC on the SEQ page, the transport running: what is played is kept */
static void play(uint32_t note, uint32_t vel)
{
    uint32_t v, pick = 0, best = 0xFFFFFFFFu;
    if (note > 127u || !vel) return;
    if (seq_live) seq_record(note, vel);
    if (keys_drum) {                            /* a kit: a hit, by the note's name */
        dr_hit(&kdr[dr_of_note(note)], vel);
        note_pop(note);
        if (listening && phrase.n < SUMMON_MAX && !summon_add(&phrase, note, fm1_ms)) heard_t = fm1_ms;
        return;
    }
    for (v = 0; v < NV; v++) {                  /* the same note, else a free voice, else the oldest */
        uint32_t score = voice[v].note == note && voice[v].gate ? 0u
                       : voice[v].gate ? 0x80000000u + voice[v].age : (uint32_t)voice[v].amp + 1u;
        if (score < best) { best = score; pick = v; }
    }
    fm_note_on(&voice[pick], note, vel);        /* (the gate: vel * 64; four voices in step stay under full scale) */
    note_pop(note);                             /* it rises on the screen */
    if (listening && phrase.n < SUMMON_MAX && !summon_add(&phrase, note, fm1_ms)) heard_t = fm1_ms;   /* the shrine hears it */
}
static void stop(uint32_t note)
{
    uint32_t v;
    if (listening) { summon_release(&phrase, note, fm1_ms); heard_t = fm1_ms; }   /* (how long it was held) */
    for (v = 0; v < NV; v++)
        if (voice[v].note == note)
            fm_note_off(&voice[v]);
}
static void all_off(void)
{
    uint32_t v;
    for (v = 0; v < NV; v++)
        voice[v].gate = 0;
}
static int quiet(void)                          /* nothing sounds, not even a release */
{
    uint32_t v;
    for (v = 0; v < NV; v++)
        if (voice[v].gate || voice[v].amp) return 0;
    for (v = 0; v < SEQ_MON; v++)
        if (sv[v].gate || sv[v].amp) return 0;
    return !cry_busy(&cry_play) && !dr_cry_busy(&dcry, cdr) && !dr_busy(kdr) && !dr_busy(sdr);
}

#include "kit_link.h"                           /* the FM-1 as the VIBE FM's controller */
#include "kit_mirror.h"                         /* FM-1 Mirror: the screen on a computer */
#define BACKUP_STOP() (all_off(), clock_stop())
#include "kit_backup.h"                         /* the backup page: settings, blobs, slots to a file and back */

/* ---- what survives a power-off (add yours, up to SECTOR_MAX bytes) */
#define SET_VER 2u
static struct { uint8_t oct, ch, ver, sync_int, tempo, click, link, pad; } set = {0, 0, SET_VER, 0, 120, 0, 0, 0};

static void set_check(void)
{
    if ((int8_t)set.oct < -2 || (int8_t)set.oct > 2) set.oct = 0;
    if (set.ch > 16u) set.ch = 0;
    if (set.tempo < 40u || set.tempo > 240u) set.tempo = 120;
    set.sync_int &= 1u; set.click &= 1u;
    if (set.link > 1u) set.link = 0;            /* (CONTROL is never where a power-on starts) */
}
static void set_load(void)
{
    if (settings_load(&set, sizeof set) || set.ver != SET_VER) {   /* 0.5 kept the octave and the channel only */
        struct { uint8_t oct, ch; } old;
        uint8_t oct = 0, ch = 0;
        if (!settings_load(&old, sizeof old)) oct = old.oct, ch = old.ch;
        set.oct = oct; set.ch = ch; set.ver = SET_VER; set.sync_int = 0; set.tempo = 120; set.click = 0; set.link = 0;
    }
    set_check();
}

/* ---- the monsters: the ranch (a blob), the active one into the voice, the look, the name */
static ranch_t ranch;

static void patch_put(const monster_seed_t *m, const int8_t *ofs)   /* into the patch the audio is not reading */
{
    uint32_t n = patch_i ^ 1u;
    if (m) mv_patch_make(&patches[n], m, ofs);
    else { memset(&patches[n], 0, sizeof patches[n]); patches[n].engine = MV_FM; patches[n].fm = PLAIN; }
    patch_i = n;
}
enum { SCR_MONSTER, SCR_SHRINE, SCR_LISTEN, SCR_HATCH, SCR_RANCH, SCR_SEQ, SCR_TRACK };
#define IN_SEQ() (scr == SCR_SEQ || scr == SCR_TRACK)   /* the band's pages: the keys play the track chosen */
static uint32_t scr = ~0u;                      /* the screen (SCR_...), ~0 = not yet chosen */
static uint32_t seq_sel;                        /* SEQ: the track chosen (0 the drums) */
static void patch_set(void)                     /* what the keys play: the active monster, or on SEQ the track chosen */
{
    const seq_who_t *w = &bank.pat[bank.cur].who[seq_sel];
    mon_drum = mon_ok && mon.family == FAM_DRUMMER;
    if (IN_SEQ() && seq_sel == 0u) {           /* the drum track's kit */
        uint32_t n = kki ^ 1u;
        kkit[n] = skit[ski];
        kki = n;
        keys_drum = 1;
        if (mon_ok && !mon_drum) patch_put(&mon, mon_ofs);
        return;
    }
    if (IN_SEQ() && w->on) {                   /* a monster track's instrument */
        monster_seed_t m;
        seq_who_get(w, &m);
        keys_drum = 0;
        patch_put(&m, w->ofs);
        return;
    }
    if (mon_drum) {                             /* a Drummer: its kit, with its knobs */
        uint32_t n = kki ^ 1u;
        dr_kit_make(&kkit[n], mon.seed, mon.root, mon_ofs);
        kki = n;
    }
    keys_drum = mon_drum;
    patch_put(mon_ok ? &mon : 0, mon_ofs);
}
static uint32_t look_gen;                       /* +1 whenever the monster changes (its look is drawn again) */
static void mon_set(const monster_seed_t *m, const cry_t *c, const int8_t *ofs)
{
    uint8_t rgb[SP_NCOL][3];
    uint32_t k;
    look_gen++;
    mon = *m;
    cry = *c;
    cry_root = m->root;
    mon_ok = 1;
    for (k = 0; k < 4u; k++) mon_ofs[k] = ofs ? ofs[k] : 0;
    patch_set();
    sprite_make(&mon_sprite, &mon);
    monster_name(&mon, mon_name);
    sprite_palette(mon.family, mon.root, rgb);
    for (k = 0; k < SP_NCOL; k++) mon_pal[k] = RGB(rgb[k][0], rgb[k][1], rgb[k][2]);
}
static void mon_from_ranch(void)                /* the ranch's active one plays (none: a sine) */
{
    if (ranch.count) {
        monster_seed_t m;
        cry_t c;
        rec_seed(&ranch.m[ranch.active], &m);
        rec_cry(&ranch.m[ranch.active], &c);
        mon_set(&m, &c, ranch.m[ranch.active].ofs);
    } else {
        mon_ok = 0;
        look_gen++;
        mon_name[0] = 0;
        cry.n = 0;
        patch_set();
    }
}

/* ---- the screen */
#define C_ACC RGB(180, 140, 255)                /* lilac, as the logo */
#define C_KEY RGB(210, 210, 210)
#define C_OFF RGB(90, 90, 90)
#define C_TXT RGB(200, 200, 200)
#define C_GOLD RGB(255, 210, 90)
#define KEY0 53u                                /* key 0 = F3 */
static const char *const ROOT[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static int black(uint32_t note) { return (0x54Au >> (note % 12u)) & 1u; }

static char *put(char *p, const char *a) { while (*a) *p++ = *a++; *p = 0; return p; }
static char *put_u(char *p, uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    do { b[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static char *put_kind(char *p, const monster_seed_t *m)   /* "HOUND in C" */
{
    p = put(p, FAMILY_NAME[m->family < FAM_COUNT ? m->family : FAM_WILD]);
    p = put(p, " in ");
    return put(p, ROOT[m->root % 12u]);
}

/* the monster into the canvas, at scale pixels a cell, its top left at (x0, y0) */
static void cv_monster(const sprite_t *sp, const uint16_t *pal, int32_t x0, int32_t y0, uint32_t scale, int blink)
{
    uint32_t x, y, n = 16u * scale;
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            uint32_t c = sprite_pixel(sp, x, y, scale, blink);
            if (c) cv_pset(x0 + (int32_t)x, y0 + (int32_t)y, pal[c]);
        }
}
static void cv_disc(int32_t cx, int32_t cy, int32_t r, uint16_t c)
{
    int32_t x, y;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) cv_pset(cx + x, cy + y, c);
}

static void line(uint32_t y, const char *s, uint16_t c) { draw_text_box(0, y, 240, &FONT_S, s, c, 1); }

/* a monster's instrument and knobs, whatever it plays (a Drummer: its kit; else engines.h) */
static uint32_t kit_extra(uint32_t seed)       /* (dr_kit_make's first draw) */
{
    uint32_t x = seed ^ 0xD2C0FFEEu;
    if (!x) x = 1;
    return seed ? (seed_next(&x) >> 16) * 3u >> 16 : 0u;
}
static const char *inst_name(const monster_seed_t *m, const mv_patch_t *p)
{
    return m->family == FAM_DRUMMER ? DR_KIT_NAME[kit_extra(m->seed)] : mv_preset_name(p);
}
static const char *knob_label(const monster_seed_t *m, const mv_patch_t *p, uint32_t k)
{
    return m->family == FAM_DRUMMER ? DR_KNOB[k & 3u] : mv_knob_name(p, k);
}
static void knob_range(const monster_seed_t *m, uint32_t k, int32_t *omin, int32_t *omax)
{
    if (m->family == FAM_DRUMMER) { *omax = k ? 16 : 12; *omin = -*omax; }   /* (TUNE: an octave either way) */
    else mv_knob_limits(m, k, omin, omax);
}
static uint32_t knob_place(const monster_seed_t *m, const mv_patch_t *p, const int8_t *ofs, uint32_t k)   /* 0..1024 */
{
    int32_t lo, hi, v, step;
    if (m->family == FAM_DRUMMER) { knob_range(m, k, &lo, &hi); return (uint32_t)((ofs[k] - lo) * 1024 / (hi - lo)); }
    mv_knob_get(p, k, &v, &lo, &hi, &step);
    return hi > lo ? (uint32_t)((v - lo) * 1024 / (hi - lo)) : 512u;   /* (a range of one value: half way) */
}

/* MONSTER: the name (y 4), its kind and instrument (38), its look at 6 pixels a cell and its knobs (58..153), the notes
 * rising over them from the bottom (58..213), the octave and which of the ranch (218) */
#define MON_NAME_Y 4u
#define MON_KIND_Y 38u
#define MON_LOOK_Y 58u
#define MON_STATUS_Y 218u
static void draw_monster_head(void)
{
    char s[40], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, MON_NAME_Y, 240, &FONT_L, mon_name, C_ACC, 1);
    p = put_kind(s, &mon);
    p = put(p, "  ");
    p = put(p, inst_name(&mon, &patches[patch_i]));   /* its instrument */
    if (ranch.count && ranch.m[ranch.active].again) { p = put(p, "  x"); put_u(p, 1u + ranch.m[ranch.active].again); }
    line(MON_KIND_Y, s, C_OFF);
}
static void draw_monster_look(int blink)
{
    cv_begin(240, 96, C_BLACK);
    cv_monster(&mon_sprite, mon_pal, 72, 0, 6u, blink);
    cv_blit(0, 58);
}

/* MONSTER: the notes played rise from the bottom of the screen where their key is (left to right across the 27, this
 * octave; outside it, the edge), in the colour of their note, swaying, fading out over the monster, which hops */
#define POP_N 16u
#define POP_LIFE 1500u                          /* ms */
static struct { uint32_t t; uint8_t note; int16_t x; } pop[POP_N];
static uint32_t pop_w, pop_last, pop_alive, cache_gen = ~0u;
static uint16_t look_cache[2][96u * 96u] __attribute__((section(".pool")));   /* its look, open and blinking */
static const uint8_t NOTE_GLYPH[10] = {0x08, 0x0C, 0x0A, 0x09, 0x08, 0x08, 0x78, 0xF8, 0xF0, 0x60};   /* an eighth note */

static void note_pop(uint32_t note)
{
    int32_t k = (int32_t)note - ((int32_t)KEY0 + 12 * (int8_t)set.oct);
    k = k < 0 ? 0 : k > 26 ? 26 : k;
    pop[pop_w % POP_N].t = fm1_ms ? fm1_ms : 1u;
    pop[pop_w % POP_N].note = (uint8_t)note;
    pop[pop_w % POP_N].x = (int16_t)(12 + k * 216 / 26);
    pop_w++;
    pop_last = fm1_ms;
    pop_alive = 1;
}

/* KNOB 1-4, right of the monster: a box each, 2 x 2 (KNOB 1 2 above, 3 4 below, as on the panel), its name and where it
 * sits in its range; the one turned last lit for 1.5 s */
static int32_t knob_hot = -1;                   /* the knob turned last (-1: none lately) */
static uint32_t knob_hot_t, stage_dirty;

static uint32_t knob_frac(uint32_t k) { return knob_place(&mon, &patches[patch_i], mon_ofs, k); }   /* 0..1024 */
static void cv_knobs(void)                      /* into the canvas of the monster's band (96 rows) */
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        int32_t x = 112 + (int32_t)(k & 1u) * 64, y = 2 + (int32_t)(k >> 1) * 48, w = 60, h = 44, tw;
        uint16_t edge = (int32_t)k == knob_hot ? C_ACC : RGB(60, 60, 70);
        char lab[12], *q = lab;
        const char *name = mon_ok ? knob_label(&mon, &patches[patch_i], k) : "-";
        while (*name && q < lab + 8) *q++ = *name++;
        *q = 0;
        while ((tw = text_w(&FONT_S, lab)) > w - 4 && q > lab) *--q = 0;   /* (a long name: cut to the box) */
        cv_rect(x, y, w, 1, edge); cv_rect(x, y + h - 1, w, 1, edge);
        cv_rect(x, y, 1, h, edge); cv_rect(x + w - 1, y, 1, h, edge);
        cv_text(x + (w - tw) / 2, y + 6, &FONT_S, lab, (int32_t)k == knob_hot ? C_WHITE : C_TXT);
        cv_rect(x + 7, y + 30, w - 14, 6, RGB(40, 40, 48));
        if (mon_ok) cv_rect(x + 7, y + 30, (int32_t)((uint32_t)(w - 14) * knob_frac(k) >> 10), 6, (int32_t)k == knob_hot ? C_ACC : C_OFF);
    }
}

static int draw_stage(int blink)                /* the monster, its knobs, the notes, y 58..213; 1 while a note still rises */
{
    uint32_t band, i, x, y, alive = 0, now = fm1_ms;
    int32_t hop = pop_w && now - pop_last < 120u ? -4 : 0;
    if (cache_gen != look_gen) {                /* its look, once a monster (cv_px's byte order) */
        uint32_t b;
        cache_gen = look_gen;
        for (b = 0; b < 2u; b++)
            for (y = 0; y < 96u; y++)
                for (x = 0; x < 96u; x++) {
                    uint32_t c = mon_ok ? sprite_pixel(&mon_sprite, x, y, 6u, (int)b) : 0u;
                    look_cache[b][y * 96u + x] = c ? swap16(mon_pal[c]) : 0u;
                }
    }
    for (band = 0; band < 2u; band++) {         /* the monster and its knobs (96 rows), below them (60) */
        static const uint8_t Y0[2] = {MON_LOOK_Y, MON_LOOK_Y + 96u}, H[2] = {96, 60};
        int32_t y0 = Y0[band], h = H[band];
        cv_begin(240, (uint32_t)h, C_BLACK);
        if (band == 0u)
            for (y = 0; y < 96u; y++) {
                int32_t cy = (int32_t)y + hop;
                if (cy < 0 || cy >= 96) continue;
                for (x = 0; x < 96u; x++) {
                    uint16_t v = look_cache[blink ? 1 : 0][y * 96u + x];
                    if (v) cv_px[(uint32_t)cy * 240u + 8u + x] = v;   /* the monster on the left */
                }
            }
        if (band == 0u) cv_knobs();
        for (i = 0; i < POP_N; i++) {
            uint32_t t = now - pop[i].t, u, r, a, gx, gy;
            uint8_t rgb[3];
            uint16_t c;
            int32_t px, py;
            if (!pop[i].t || t >= POP_LIFE) continue;
            alive = 1;
            u = t * 1024u / POP_LIFE;           /* 0 .. 1024 of its life */
            r = 150u * (1024u - ((1024u - u) * (1024u - u) >> 10)) >> 10;   /* up 150 px, fast, then slowing */
            a = 1024u - (u * u >> 10);                                    /* bright, then fading out */
            sp_hsv((pop[i].note % 12u) * 30u, 170u, 255u * a >> 10, rgb);
            c = swap16(RGB(rgb[0], rgb[1], rgb[2]));
            px = pop[i].x - 8 + ((sine(t * 2900000u) * 5) >> 15);
            py = 213 - 20 - (int32_t)r - y0;   /* from the bottom, above the status line */
            for (gy = 0; gy < 10u; gy++)
                for (gx = 0; gx < 8u; gx++) {
                    uint32_t dx, dy;
                    if (!(NOTE_GLYPH[gy] >> (7u - gx) & 1u)) continue;
                    for (dy = 0; dy < 2u; dy++)
                        for (dx = 0; dx < 2u; dx++) {
                            int32_t qx = px + (int32_t)(gx * 2u + dx), qy = py + (int32_t)(gy * 2u + dy);
                            if (qx < 0 || qx >= 240 || qy < 0 || qy >= h) continue;
                            cv_px[(uint32_t)qy * 240u + (uint32_t)qx] = c;   /* over everything */
                        }
                }
        }
        cv_blit(0, (uint32_t)y0);
    }
    return (int)alive;
}
static void draw_status(int32_t oct, int32_t knob)   /* the octave, which of the ranch; knob 0..3: that knob's place instead */
{
    char s[32], *p;
    if (knob >= 0) {
        int32_t v = mon_ofs[knob];
        p = put(s, "K");
        *p++ = (char)('1' + knob);
        *p++ = ' ';
        p = put(p, knob_label(&mon, &patches[patch_i], (uint32_t)knob));
        p = put(p, v < 0 ? "  -" : "  +");
        put_u(p, (uint32_t)(v < 0 ? -v : v));
        line(MON_STATUS_Y, s, C_ACC);
        return;
    }
    p = put(s, "OCT ");
    *p++ = oct < 0 ? '-' : '+';
    *p++ = (char)('0' + (oct < 0 ? -oct : oct));
    *p = 0;
    if (ranch.count > 1u) {                     /* PRESETS turns through them */
        p = put(p, "   ");
        p = put_u(p, ranch.active + 1u);
        p = put(p, "/");
        put_u(p, ranch.count);
    }
    line(MON_STATUS_Y, s, C_OFF);
}

/* SHRINE: an altar whose stone glows, slowly; under it, now and then, a whisper: one says it plainly (the shrine
 * hears rhythms), the others are riddles of the secret shapes (seed.h) */
#define C_WHISPER RGB(110, 100, 140)
#define WHISPER_MS 4000u
static const char *const WHISPER[6] = {
    "the shrine hears rhythms, too",            /* (a rhythm on one key: a Drummer) */
    "one note, held, begins to hum",            /* Drone */
    "six small steps wake a glitch",            /* Glitch: a chromatic run */
    "no half steps: someone dreams",            /* Dreamer: whole tones */
    "sing it back the way it came",             /* Mirror */
    "sixteen, and never a stumble",             /* Metronome */
};
static uint32_t whisper_at(uint32_t t) { return (t / WHISPER_MS) % 6u; }
static void draw_shrine_head(const char *msg)
{
    char s[40], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, "SHRINE", C_ACC, 1);
    if (msg) line(152, msg, C_GOLD);
    else line(152, WHISPER[whisper_at(fm1_ms)], C_WHISPER);
    line(176, "REC  it listens", C_TXT);
    p = put(s, "SEL  the ranch  ");
    p = put_u(p, ranch.count);
    put(p, "/8");
    line(194, s, C_TXT);
    if (mon_ok) { p = put(s, "HOME  "); put(p, mon_name); }
    else put(s, "the ranch is empty");
    line(212, s, C_OFF);
}
static void draw_altar(uint32_t t)
{
    int32_t glow = 128 + (sine(t * 1600000u) >> 8);   /* ~0.5 Hz, 0..255 */
    uint16_t orb = RGB(110 + (uint32_t)glow * 145u / 255u, 80 + (uint32_t)glow * 110u / 255u, 200 + (uint32_t)glow * 55u / 255u);
    uint16_t halo = RGB(30 + (uint32_t)glow * 50u / 255u, 20 + (uint32_t)glow * 30u / 255u, 60 + (uint32_t)glow * 60u / 255u);
    cv_begin(240, 96, C_BLACK);
    cv_disc(120, 28, 22, halo);
    cv_disc(120, 28, 13, orb);
    cv_rect(100, 44, 40, 16, RGB(110, 110, 125));
    cv_rect(80, 60, 80, 14, RGB(90, 90, 105));
    cv_rect(56, 74, 128, 16, RGB(70, 70, 85));
    cv_blit(0, 46);
}

/* LISTEN: a mark a note, as high as the note, and the quiet left before it ends */
#define HINT_MS 2500u
static void draw_listen_hint(uint32_t t)        /* the two ways, in turn */
{
    line(190, (t / HINT_MS) & 1u ? "or tap a rhythm on one key" : "play a phrase: up to 16 notes", C_TXT);
}
static void draw_listen_head(uint32_t t)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, "LISTENING", C_ACC, 1);
    draw_listen_hint(t);
    line(212, "PLAY done   HOME cancel", C_OFF);
}
static void draw_listen(uint32_t left)          /* left: ms of quiet before it ends (0: none heard yet) */
{
    uint32_t i, lo = 127, hi = 0;
    char s[12], *p;
    cv_begin(240, 96, C_BLACK);
    for (i = 0; i < phrase.n; i++) {
        if (phrase.note[i] < lo) lo = phrase.note[i];
        if (phrase.note[i] > hi) hi = phrase.note[i];
    }
    for (i = 0; i < SUMMON_MAX; i++) {
        int32_t x = 8 + (int32_t)i * 14;
        if (i < phrase.n) {
            int32_t h = 12 + (int32_t)((phrase.note[i] - lo) * 60u / (hi - lo + 1u));
            cv_rect(x, 80 - h, 11, h, C_ACC);
        } else cv_rect(x + 4, 76, 3, 3, C_OFF);
    }
    if (left) cv_rect(8, 88, (int32_t)(224u * left / 2000u), 4, C_GOLD);
    cv_blit(0, 50);
    p = put_u(s, phrase.n);
    put(p, " / 16");
    line(150, s, C_TXT);
}

/* HATCH: an egg that cracks for 2 s, then who came */
static void draw_egg(uint32_t t)
{
    static const int8_t CRACK[8][4] = {{-8, -20, -2, -12}, {-2, -12, -10, -4}, {-10, -4, -4, 4}, {6, -24, 12, -14},
                                       {12, -14, 4, -6}, {-4, 4, 6, 10}, {4, -6, 14, 2}, {6, 10, -2, 20}};
    int32_t x, y, k, n = (int32_t)(t / 250u) > 8 ? 8 : (int32_t)(t / 250u);
    int32_t wob = t > 1000u ? ((int32_t)(t / 60u) & 1 ? 2 : -2) : 0;
    cv_begin(240, 96, C_BLACK);
    for (y = -40; y <= 40; y++)                 /* an egg: wider below */
        for (x = -32; x <= 32; x++) {
            int32_t ry = y < 0 ? 40 : 34, rx = y < 0 ? 26 : 32;
            if (x * x * ry * ry + y * y * rx * rx <= rx * rx * ry * ry) cv_pset(120 + wob + x, 46 + y, RGB(240, 230, 205));
        }
    for (k = 0; k < n; k++)
        cv_line(120 + wob + CRACK[k][0], 46 + CRACK[k][1], 120 + wob + CRACK[k][2], 46 + CRACK[k][3], RGB(60, 50, 40));
    cv_blit(0, 58);
}
static void draw_hatched(uint32_t again, uint32_t full)
{
    char s[40], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, mon_name, C_ACC, 1);
    p = put_kind(s, &mon);
    p = put(p, "  ");
    put(p, inst_name(&mon, &patches[patch_i]));
    line(38, s, C_OFF);
    draw_monster_look(0);
    if (again) {
        p = put(s, "ALREADY HERE  x");
        put_u(p, 1u + ranch.m[ranch.active].again);
        line(170, s, C_GOLD);
        line(212, "any button", C_OFF);
        return;
    }
    if (mon.family == FAM_DRUMMER && !ranch_found(&ranch, FAM_DRUMMER)) {   /* the first: what it is for */
        line(158, "A DRUMMER!", C_GOLD);
        line(175, "It can play in your band.", C_TXT);
    } else if (fam_secret(mon.family)) line(170, "A SECRET ONE", C_GOLD);
    line(194, full ? "the ranch is full" : "SAVE keep it", full ? C_GOLD : C_TXT);
    line(212, "HOME let it go", C_OFF);
}

/* RANCH: 8 places, 2 rows of 4; the chosen one boxed, the active one marked */
static void draw_ranch(uint32_t cur, uint32_t confirm)
{
    char s[40], *p;
    uint32_t row, i;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    p = put(s, "RANCH ");
    p = put_u(p, ranch.count);
    put(p, "/8");
    draw_text_box(0, 4, 240, &FONT_L, s, C_ACC, 1);
    for (row = 0; row < 2u; row++) {
        cv_begin(240, 56, C_BLACK);
        for (i = row * 4u; i < row * 4u + 4u; i++) {
            int32_t x = 6 + (int32_t)(i & 3u) * 58;
            if (i < ranch.count) {
                monster_seed_t m;
                sprite_t sp;
                uint8_t rgb[SP_NCOL][3];
                uint16_t pal[SP_NCOL];
                uint32_t k;
                rec_seed(&ranch.m[i], &m);
                sprite_make(&sp, &m);
                sprite_palette(m.family, m.root, rgb);
                for (k = 0; k < SP_NCOL; k++) pal[k] = RGB(rgb[k][0], rgb[k][1], rgb[k][2]);
                cv_monster(&sp, pal, x + 4, 4, 3u, 0);
                if (i == ranch.active) cv_disc(x + 50, 6, 3, C_GOLD);
            } else cv_rect(x + 26, 26, 4, 4, C_OFF);
            if (i == cur) {
                cv_rect(x, 0, 56, 2, C_ACC); cv_rect(x, 54, 56, 2, C_ACC);
                cv_rect(x, 0, 2, 56, C_ACC); cv_rect(x + 54, 0, 2, 56, C_ACC);
            }
        }
        cv_blit(0, 42u + row * 60u);
    }
    if (cur < ranch.count) {
        monster_seed_t m;
        char nm[12];
        rec_seed(&ranch.m[cur], &m);
        monster_name(&m, nm);
        draw_text_box(0, 164, 240, &FONT_L, nm, C_WHITE, 1);
        p = put_kind(s, &m);
        if (ranch.m[cur].again) { p = put(p, "  x"); put_u(p, 1u + ranch.m[cur].again); }
        line(196, s, C_OFF);
    } else line(176, "REC at the shrine to summon", C_OFF);
    line(218, confirm ? "EDIT again: let it go" : "SEL choose   EDIT let go", confirm ? C_GOLD : C_OFF);
}

/* ---- SEQ: the band (seq.h). The patterns in flash slot 0; the tracks' sounds made again when who or a knob changes */
static const uint8_t STEP_KEY[SEQ_STEPS] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};   /* the white keys */
static int8_t key_step[27];                     /* key -> its step, -1 a black key (app_init) */
static uint32_t seq_rec, seq_dirty, seq_t_change, seq_gen;   /* REC armed; to be saved; +1 whenever it looks different */
static uint8_t seq_last[SEQ_TRK] = {DR_KICK, 60, 60, 60};   /* what a step let go of without a note puts there */
static seq_pat_t *pat(void) { return &bank.pat[bank.cur]; }
static void seq_changed(void) { seq_dirty = 1; seq_t_change = fm1_ms; seq_gen++; }

static void seq_build(uint32_t t)               /* track t's sound into the copy the audio is not reading */
{
    const seq_who_t *w = &pat()->who[t];
    if (t == 0u) {
        uint32_t n = ski ^ 1u;
        dr_kit_make(&skit[n], w->on ? w->seed : 0u, w->root, w->ofs);   /* (none: the starter kit) */
        ski = n;
    } else if (t <= SEQ_MON) {
        uint32_t n = spi[t - 1u] ^ 1u;
        monster_seed_t m;
        if (w->on) { seq_who_get(w, &m); mv_patch_make(&spatch[t - 1u][n], &m, w->ofs); }
        else { memset(&spatch[t - 1u][n], 0, sizeof spatch[0][0]); spatch[t - 1u][n].engine = MV_FM; spatch[t - 1u][n].fm = PLAIN; }
        spi[t - 1u] = n;
    }
}
static void seq_build_all(void)
{
    uint32_t t;
    for (t = 0; t < SEQ_TRK; t++) seq_build(t);
    patch_set();
}

/* PRESETS on a track: who plays it, round the ones that may (the drums: the starter kit, then the Drummers; a monster
 * track: none, then the others) */
static void seq_turn_who(int32_t steps)
{
    seq_who_t *w = &pat()->who[seq_sel];
    int32_t list[RANCH_MAX + 1], n = 1, i, at = 0;
    list[0] = -1;
    for (i = 0; i < (int32_t)ranch.count; i++)
        if ((ranch.m[i].family == FAM_DRUMMER) == (seq_sel == 0u)) {
            if (seq_who_is(w, ranch.m[i].seed, ranch.m[i].family, ranch.m[i].root)) at = n;
            list[n++] = i;
        }
    at = (at + steps) % n;
    if (at < 0) at += n;
    if (list[at] < 0) { w->on = 0; memset(w->ofs, 0, sizeof w->ofs); }
    else {
        monster_seed_t m;
        rec_seed(&ranch.m[list[at]], &m);
        seq_who_set(w, &m, ranch.m[list[at]].ofs);   /* (its knobs as it has them) */
    }
    seq_build(seq_sel);
    patch_set();
    seq_changed();
}

static void seq_enter(uint32_t step, uint32_t note, uint32_t vel)   /* a held step and a note: it goes there */
{
    uint32_t what = seq_sel ? note : dr_of_note(note);
    seq_toggle(pat(), seq_sel, step, what, vel);
    seq_last[seq_sel] = (uint8_t)what;
    seq_changed();
}
static void seq_flip(uint32_t step)             /* a step let go of with no note: on (what went last) or off */
{
    seq_pat_t *p = pat();
    if (seq_step_has(p, seq_sel, step)) {
        if (seq_sel) p->note[seq_sel - 1u][step] = 0;
        else p->drum[step] = p->soft[step] = p->loud[step] = 0;
    } else seq_toggle(p, seq_sel, step, seq_last[seq_sel], SEQ_VEL);
    seq_changed();
}
static void seq_record(uint32_t note, uint32_t vel)   /* REC: into the nearest 16th; one coming is not played again */
{
    uint32_t step, what = seq_sel ? note : dr_of_note(note);
    int ahead = seq_quant(seq_tick_now, &step);
    if (seq_sel && !pat()->who[seq_sel].on) return;   /* (nobody on the track: nothing to keep) */
    seq_put(pat(), seq_sel, step, what, vel);
    if (!seq_sel) seq_set_level(pat(), step, what, vel >= 120u ? SEQ_LOUD : vel < 80u ? SEQ_SOFT : SEQ_NORM);
    if (ahead && seq_sel) seq_skip[seq_sel] = step + 1u;
    else if (ahead) {                           /* (the drums: only the hits played by hand) */
        uint32_t old = seq_skip[0], hits = (old & 255u) == step + 1u ? old >> 8 : 0u;
        seq_skip[0] = (step + 1u) | (hits | 1u << what) << 8;
    }
    seq_last[seq_sel] = (uint8_t)what;
    seq_changed();
}

static void seq_who_name(uint32_t t, char *nm)  /* a track's player, 8 letters at most */
{
    const seq_who_t *w = &pat()->who[t];
    monster_seed_t m;
    if (!w->on) { put(nm, t ? "-" : "STARTER"); return; }
    seq_who_get(w, &m);
    monster_name(&m, nm);
}

/* SEQ: the pattern (y 4), the 16th the clock is on (38), the 4 tracks (44 .. 172), a hint (174, 190), the way to the
 * track's own page (206), the transport (222) */
#define SEQ_ROW_Y 44u
#define SEQ_ROW_H 32u
static const uint16_t HIT_RGB[DR_N] = {RGB(255, 120, 90), RGB(255, 210, 90), RGB(120, 220, 255), RGB(90, 150, 255), RGB(200, 140, 255)};
static int32_t step_x(uint32_t k) { return 76 + (int32_t)k * 10 + (int32_t)(k >> 2); }
static void draw_seq_rows(int32_t hold)         /* hold: the step held (-1 none) */
{
    const seq_pat_t *p = pat();
    uint32_t t, k, h;
    for (t = 0; t < SEQ_TRK; t++) {
        char nm[12];
        int sel = t == seq_sel;
        cv_begin(240, SEQ_ROW_H, C_BLACK);
        if (sel) cv_rect(0, 4, 3, 24, C_ACC);
        seq_who_name(t, nm);
        cv_text(8, 8, &FONT_S, nm, sel ? C_WHITE : p->who[t].on || !t ? C_TXT : C_OFF);
        for (k = 0; k < SEQ_STEPS; k++) {
            int32_t x = step_x(k);
            if (t == 0u) {
                cv_rect(x, 6, 9, 21, RGB(30, 30, 36));
                for (h = 0; h < DR_N; h++)         /* each hit a stripe: the kick at the bottom */
                    if (p->drum[k] >> h & 1u) cv_rect(x, 23 - (int32_t)h * 4, 9, 4, HIT_RGB[h]);
            } else {
                uint32_t note = p->note[t - 1u][k];
                if (note) {
                    uint8_t rgb[3];
                    int32_t hgt = 8 + (int32_t)pc_of(note) + (note >= 60u ? 2 : 0);
                    sp_hsv(pc_of(note) * 30u, 170u, p->who[t].on ? 255u : 110u, rgb);
                    cv_rect(x, 6, 9, 21, RGB(30, 30, 36));
                    cv_rect(x, 27 - hgt, 9, hgt, RGB(rgb[0], rgb[1], rgb[2]));
                } else cv_rect(x, 6, 9, 21, RGB(30, 30, 36));
            }
            if (sel && (int32_t)k == hold) {
                cv_rect(x - 1, 4, 11, 1, C_WHITE); cv_rect(x - 1, 28, 11, 1, C_WHITE);
                cv_rect(x - 1, 4, 1, 25, C_WHITE); cv_rect(x + 9, 4, 1, 25, C_WHITE);
            }
        }
        cv_blit(0, SEQ_ROW_Y + t * SEQ_ROW_H);
    }
}
static void draw_seq_clock(uint32_t step, uint32_t run)   /* a mark over the 16th the clock is on */
{
    uint32_t k;
    cv_begin(240, 5, C_BLACK);
    for (k = 0; k < SEQ_STEPS; k += 4u) cv_rect(step_x(k), 2, 1, 2, C_OFF);   /* the beats */
    if (run) cv_rect(step_x(step), 0, 9, 5, C_GOLD);
    cv_blit(0, 38);
}
static void line_dot(uint32_t y, const char *s, uint16_t c)   /* a line whose '|' is a middle dot (FONT_S: 8 px each) */
{
    char b[40];
    uint32_t i;
    int32_t tx;
    for (i = 0; s[i] && i < sizeof b - 1u; i++) b[i] = s[i] == '|' ? ' ' : s[i];
    b[i] = 0;
    tx = (240 - text_w(&FONT_S, b)) / 2;
    cv_begin(240, FONT_S.h, C_BLACK);
    cv_text(tx, 0, &FONT_S, b, c);
    for (i = 0; s[i]; i++)
        if (s[i] == '|') cv_rect(tx + (int32_t)i * 8 + 3, 7, 2, 2, c);
    cv_blit(0, y);
}
static void draw_seq_hint(int32_t knob)         /* knob 0..3: that knob's place a moment; else what helps */
{
    const seq_who_t *w = &pat()->who[seq_sel];
    char s[40], *p;
    line(206, seq_sel ? "SEL: its piano roll" : "SEL: the drum grid", C_TXT);   /* (always: the way in) */
    if (knob >= 0) {
        monster_seed_t m;
        mv_patch_t *pp = seq_sel ? &spatch[seq_sel - 1u][spi[seq_sel - 1u]] : 0;
        int32_t v = w->ofs[knob];
        if (seq_sel == 0u) { m.family = FAM_DRUMMER; m.seed = 0; } else seq_who_get(w, &m);
        p = put(s, "K");
        *p++ = (char)('1' + knob);
        *p++ = ' ';
        p = put(p, knob_label(&m, pp, (uint32_t)knob));
        p = put(p, v < 0 ? "  -" : "  +");
        put_u(p, (uint32_t)(v < 0 ? -v : v));
        line(174, s, C_ACC);
        line(190, "", C_OFF);
        return;
    }
    if (!pat()->who[0].on) {                    /* the starter kit: there are others */
        line_dot(174, "starter kit | tap a rhythm", C_WHISPER);
        line(190, "at the shrine to find others", C_WHISPER);
        return;
    }
    if (seq_sel && !w->on) line(174, "PRESETS: who plays it", C_OFF);
    else if (seq_sel == 0u) line(174, "C kick D snare F# hat A# open", C_OFF);
    else line(174, "hold a step, play a note", C_OFF);
    line(190, "", C_OFF);
}
static void draw_seq_status(void)
{
    char s[40], *p;
    p = put(s, clk_run ? "PLAYING  " : "PLAY  ");
    p = put(p, seq_rec ? "REC ON  " : "REC  ");
    p = put_u(p, (clock_bpm10() + 5u) / 10u);
    put(p, " BPM");
    line(222, s, seq_rec ? C_GOLD : C_OFF);
}
static void draw_seq_head(void)
{
    char s[20], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    p = put(s, "PATTERN ");
    put_u(p, bank.cur + 1u);
    draw_text_box(0, 4, 240, &FONT_L, s, C_ACC, 1);
}

/* ---- a track's own page (SEL on SEQ): the drums as a grid (a row a hit, a column a step), a monster's notes as a
 * piano roll. KNOB 1-4 edit the step under the cursor (PRESETS moves it); EDIT turns them to the track's sound */
static uint32_t trk_view;                       /* 0 the steps, 1 the sound (EDIT) */
static uint32_t trk_cur[SEQ_TRK], drum_row;     /* the cursor's step on each track; the drums' row (a hit) */
static int32_t trk_knob = -1;                   /* the knob turned last (its box lit, its value on the status line) */
static uint32_t trk_knob_t;
static uint32_t roll_lo[SEQ_MON] = {53, 53, 53};   /* the lowest note the roll shows */
static uint32_t aud_note, aud_t;                /* a note heard while a knob turns, and when */
#define ROLL_N 16u                              /* semitones the roll shows (96 rows: the canvas) */
static const char *const LEVEL_NAME[3] = {"SOFT", "NORM", "LOUD"};

static uint32_t drum_extra(void)                /* the drum track's extra: clap, tom, clave */
{
    const seq_who_t *w = &pat()->who[0];
    return w->on ? kit_extra(w->seed) : 0u;
}
static const char *hit_name(uint32_t h) { return h == DR_EXTRA ? DR_EXTRA_NAME[drum_extra()] : h == DR_OHAT ? "OPEN" : DR_NAME[h]; }
static char *put_note(char *p, uint32_t n)      /* "G#3" (C4 = 60) */
{
    p = put(p, ROOT[n % 12u]);
    if (n < 12u) return put(p, "-");
    return put_u(p, n / 12u - 1u);
}
static uint16_t dim(uint16_t c, uint32_t k)     /* an RGB565 colour at k / 256 */
{
    uint32_t r = (c >> 11) * k >> 8, g = (c >> 5 & 63u) * k >> 8, b = (c & 31u) * k >> 8;
    return (uint16_t)(r << 11 | g << 5 | b);
}
static void cv_box(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    cv_rect(x, y, w, 1, c); cv_rect(x, y + h - 1, w, 1, c); cv_rect(x, y, 1, h, c); cv_rect(x + w - 1, y, 1, h, c);
}

/* a track's page, as the other screens: who plays it (4), what it is (38), the 16th the clock is on (56), the steps in
 * SEQ's columns (62 .. 158), KNOB 1-4 as the monster's boxes (166 .. 210), the status line (222) */
static void draw_trk_head(uint32_t t)
{
    const seq_who_t *w = &pat()->who[t];
    char s[40], nm[12], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    seq_who_name(t, nm);
    draw_text_box(0, 4, 240, &FONT_L, nm, C_ACC, 1);
    if (t == 0u) { p = put(s, "DRUMS  "); p = put(p, DR_KIT_NAME[drum_extra()]); }
    else if (w->on) { monster_seed_t m; seq_who_get(w, &m); p = put_kind(s, &m); p = put(p, "  "); p = put(p, inst_name(&m, &spatch[t - 1u][spi[t - 1u]])); }
    else p = put(s, "nobody yet");
    p = put(p, "  P");
    put_u(p, bank.cur + 1u);
    line(38, s, C_OFF);
}
static void draw_trk_clock(void)
{
    uint32_t k;
    cv_begin(240, 5, C_BLACK);
    for (k = 0; k < SEQ_STEPS; k += 4u) cv_rect(step_x(k), 2, 1, 2, C_OFF);
    if (clk_run) cv_rect(step_x(seq_step_now), 0, 9, 5, C_GOLD);
    cv_blit(0, 56);
}
static void draw_drum_grid(void)                /* a row a hit, as SEQ's cells; a hit's level is how bright it is */
{
    const seq_pat_t *p = pat();
    uint32_t r, k, cur = trk_cur[0];
    static const uint16_t LV[3] = {120, 200, 256};
    cv_begin(240, 96, C_BLACK);
    for (r = 0; r < DR_N; r++) {
        int32_t y = (int32_t)r * 19, sel = r == drum_row;
        if (sel) cv_rect(0, y + 3, 3, 13, C_ACC);
        cv_text(8, y + 1, &FONT_S, hit_name(r), sel ? C_WHITE : C_TXT);
        for (k = 0; k < SEQ_STEPS; k++) {
            int32_t x = step_x(k);
            cv_rect(x, y + 2, 9, 15, RGB(30, 30, 36));
            if (p->drum[k] >> r & 1u) cv_rect(x, y + 2, 9, 15, dim(HIT_RGB[r], LV[seq_level(p, k, r)]));
            if (sel && k == cur) cv_box(x - 1, y + 1, 11, 17, C_WHITE);
        }
    }
    cv_blit(0, 62);
}
static void draw_roll(uint32_t t)               /* the notes, as SEQ colours them, as long as they last */
{
    const seq_pat_t *p = pat();
    uint32_t r, k, lo = roll_lo[t - 1u], cur = trk_cur[t];
    cv_begin(240, 96, C_BLACK);
    for (r = 0; r < ROLL_N; r++) {
        uint32_t note = lo + ROLL_N - 1u - r;
        int32_t y = (int32_t)r * 6;
        cv_rect(64, y, 6, 5, black(note) ? RGB(40, 40, 46) : RGB(130, 130, 140));
        cv_rect(76, y, 163, 5, black(note) ? RGB(20, 20, 24) : RGB(30, 30, 36));
        if (note % 12u == 0u) { char s[6]; put_note(s, note); cv_text(32, y - 5, &FONT_S, s, C_OFF); }
    }
    for (k = 0; k < SEQ_STEPS; k++) {
        uint32_t n = p->note[t - 1u][k], len = p->len[t - 1u][k] ? p->len[t - 1u][k] : 1u;
        uint8_t rgb[3];
        int32_t y, x = step_x(k), x1;
        uint16_t c;
        if (!n) continue;
        if (k + len > SEQ_STEPS) len = SEQ_STEPS - k;
        x1 = step_x(k + len - 1u) + 9;
        sp_hsv(pc_of(n) * 30u, 170u, 120u + p->vel[t - 1u][k], rgb);
        c = k == cur ? C_WHITE : RGB(rgb[0], rgb[1], rgb[2]);
        y = n < lo ? 94 : n >= lo + ROLL_N ? 0 : (int32_t)(lo + ROLL_N - 1u - n) * 6;
        cv_rect(x, y, x1 - x, n < lo || n >= lo + ROLL_N ? 2 : 5, c);   /* (out of the roll: a mark at its edge) */
    }
    cv_box(step_x(cur) - 1, 0, 11, 96, C_WHITE);
    cv_blit(0, 62);
}
static void draw_trk_knobs(uint32_t t)          /* the monster screen's boxes: a name, where it sits */
{
    const seq_pat_t *p = pat();
    const seq_who_t *w = &p->who[t];
    uint32_t k, cur = trk_cur[t];
    cv_begin(240, 44, C_BLACK);
    for (k = 0; k < 4u; k++) {
        int32_t x = 2 + (int32_t)k * 60, tw;
        uint32_t f = 0;
        char lab[12], *q = lab;
        const char *nm = "-";
        uint16_t edge = (int32_t)k == trk_knob ? C_ACC : RGB(60, 60, 70);
        if (trk_view) {                         /* the sound */
            monster_seed_t m;
            const mv_patch_t *pp = t ? &spatch[t - 1u][spi[t - 1u]] : 0;
            if (t == 0u) { m.family = FAM_DRUMMER; m.seed = 0; } else seq_who_get(w, &m);
            if (!t || w->on) { nm = knob_label(&m, pp, k); f = knob_place(&m, pp, w->ofs, k); }
        } else if (t == 0u) {                   /* the step under the cursor, in the row */
            uint32_t on = p->drum[cur] >> drum_row & 1u;
            static const char *const L[4] = {"SOUND", "STEP", "HIT", "LEVEL"};
            nm = L[k];
            f = k == 0u ? drum_row * 256u : k == 1u ? cur * 1024u / 15u : k == 2u ? on * 1024u : on ? seq_level(p, cur, drum_row) * 512u : 0u;
        } else {
            static const char *const L[4] = {"PITCH", "START", "LENGTH", "VEL"};
            uint32_t n = p->note[t - 1u][cur], len = p->len[t - 1u][cur] ? p->len[t - 1u][cur] : 1u;
            nm = L[k];
            f = k == 0u ? (n ? n * 1024u / 127u : 0u) : k == 1u ? cur * 1024u / 15u : !n ? 0u : k == 2u ? (len - 1u) * 1024u / 15u : p->vel[t - 1u][cur] * 1024u / 127u;
        }
        while (*nm && q < lab + 7) *q++ = *nm++;
        *q = 0;
        tw = text_w(&FONT_S, lab);
        cv_box(x, 0, 56, 44, edge);
        cv_text(x + (56 - tw) / 2, 6, &FONT_S, lab, (int32_t)k == trk_knob ? C_WHITE : C_TXT);
        cv_rect(x + 7, 30, 42, 6, RGB(40, 40, 48));
        cv_rect(x + 7, 30, (int32_t)(42u * (f > 1024u ? 1024u : f) >> 10), 6, (int32_t)k == trk_knob ? C_ACC : C_OFF);
    }
    cv_blit(0, 166);
}
static void draw_trk_status(uint32_t t)         /* the knob turned last and its value, else the transport (as SEQ) */
{
    const seq_pat_t *p = pat();
    char s[40], *q;
    uint32_t cur = trk_cur[t], k = (uint32_t)trk_knob;
    if (trk_knob < 0) { draw_seq_status(); return; }
    q = put(s, "K");
    *q++ = (char)('1' + k);
    *q++ = ' ';
    *q = 0;
    if (trk_view) {
        int32_t o = p->who[t].ofs[k];
        q = put(q, o < 0 ? "-" : "+");
        put_u(q, (uint32_t)(o < 0 ? -o : o));
    } else if (t == 0u) {
        uint32_t on = p->drum[cur] >> drum_row & 1u;
        q = put(q, hit_name(drum_row));
        q = put(q, " on ");
        q = put_u(q, cur + 1u);
        q = put(q, ": ");
        put(q, !on ? "off" : LEVEL_NAME[seq_level(p, cur, drum_row)]);
    } else {
        uint32_t n = p->note[t - 1u][cur], len = p->len[t - 1u][cur] ? p->len[t - 1u][cur] : 1u;
        q = put(q, "step ");
        q = put_u(q, cur + 1u);
        if (n) {
            q = put(q, ": ");
            q = put_note(q, n);
            q = put(q, " x");
            q = put_u(q, len);
            q = put(q, " v");
            put_u(q, p->vel[t - 1u][cur]);
        } else put(q, ": rest");
    }
    line(222, s, C_ACC);
}
static void roll_follow(uint32_t t)             /* the roll moves so the cursor's note (or the last) is in it */
{
    uint32_t n = pat()->note[t - 1u][trk_cur[t]], *lo = &roll_lo[t - 1u];
    if (!n) n = seq_last[t];
    if (n < *lo + 2u || n + 3u > *lo + ROLL_N) *lo = n > 8u ? n - 8u : 0u;
    if (*lo > 127u - ROLL_N) *lo = 127u - ROLL_N;
}

/* KNOB k on a track's page */
static void seq_sound_turn(uint32_t k, int32_t e)   /* its sound (as on SEQ) */
{
    seq_who_t *w = &pat()->who[seq_sel];
    monster_seed_t m;
    int32_t v = w->ofs[k] + e, omin, omax;
    if (seq_sel && !w->on) return;
    if (seq_sel == 0u) { m.family = FAM_DRUMMER; m.seed = 0; } else seq_who_get(w, &m);
    knob_range(&m, k, &omin, &omax);
    w->ofs[k] = (int8_t)(v < omin ? omin : v > omax ? omax : v);
    seq_build(seq_sel);
    patch_set();
    seq_changed();
}
static void audition(uint32_t note)             /* a note heard a moment (not while recording) */
{
    if (seq_live || note > 127u) return;
    if (aud_t) key_note(0, aud_note, 0);
    aud_note = note; aud_t = fm1_ms ? fm1_ms : 1u;
    key_note(1, note, SEQ_VEL);
}
static void trk_turn(uint32_t k, int32_t e)
{
    seq_pat_t *p = pat();
    uint32_t t = seq_sel, cur = trk_cur[t];
    trk_knob = (int32_t)k; trk_knob_t = fm1_ms;
    if (trk_view) { seq_sound_turn(k, e); return; }
    if (t == 0u) {                              /* SOUND, STEP, HIT, LEVEL */
        int32_t v;
        if (k == 0u) { v = (int32_t)drum_row + e; drum_row = (uint32_t)(v < 0 ? 0 : v > 4 ? 4 : v); dr_hit(&kdr[drum_row], SEQ_VEL); }
        else if (k == 1u) { v = (int32_t)cur + e; trk_cur[0] = (uint32_t)(v < 0 ? 0 : v > 15 ? 15 : v); }
        else if (k == 2u) {
            uint32_t on = p->drum[cur] >> drum_row & 1u;
            if ((e > 0) != (on != 0u)) { seq_toggle(p, 0, cur, drum_row, 0); if (!on) dr_hit(&kdr[drum_row], SEQ_VEL); seq_last[0] = (uint8_t)drum_row; }
        } else if (p->drum[cur] >> drum_row & 1u) {
            v = (int32_t)seq_level(p, cur, drum_row) + (e > 0 ? 1 : -1);
            seq_set_level(p, cur, drum_row, (uint32_t)(v < 0 ? 0 : v > 2 ? 2 : v));
            dr_hit(&kdr[drum_row], seq_hit_vel(p, cur, drum_row));
        }
        seq_changed();
        return;
    }
    {                                           /* PITCH, START, LENGTH, VEL */
        uint32_t i = t - 1u, n = p->note[i][cur];
        int32_t v;
        if (k == 0u) {
            v = n ? (int32_t)n + e : (int32_t)seq_last[t];
            v = v < 12 ? 12 : v > 120 ? 120 : v;
            if (!n) p->len[i][cur] = 1, p->vel[i][cur] = SEQ_VEL;
            p->note[i][cur] = (uint8_t)v;
            seq_last[t] = (uint8_t)v;
            audition((uint32_t)v);
        } else if (k == 1u) {                   /* the note moves (or, none here, the cursor) */
            v = (int32_t)cur + e;
            v = v < 0 ? 0 : v > 15 ? 15 : v;
            if (n) seq_move(p, t, cur, (uint32_t)v);
            trk_cur[t] = (uint32_t)v;
        } else if (n && k == 2u) { v = (int32_t)(p->len[i][cur] ? p->len[i][cur] : 1u) + e; p->len[i][cur] = (uint8_t)(v < 1 ? 1 : v > 16 ? 16 : v); }
        else if (n) { v = (int32_t)p->vel[i][cur] + 4 * e; p->vel[i][cur] = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v); }
        roll_follow(t);
        seq_changed();
    }
}

static void draw_global(void)                   /* the GLOBAL page, all of it */
{
    char s[40], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, "GLOBAL", C_ACC, 1);
    p = put(s, "K1 MIDI CH   ");
    if (set.ch) put_u(p, set.ch); else put(p, "OMNI");
    line(60, s, C_TXT);
    line(80, set.sync_int ? "K2 SYNC  INTERNAL" : "K2 SYNC  AUTO", C_TXT);
    p = put(s, "K3 TEMPO  ");
    put_u(p, set.tempo);
    line(100, s, C_TXT);
    line(120, set.click ? "K4 CLICK  ON" : "K4 CLICK  OFF", C_TXT);
#if !BOARD_SMK37
    p = put(s, "SEL VIBE LINK  ");
    put(p, LINK_NAME[link_mode % 3u]);
    line(140, s, C_TXT);
#endif
    line(176, clk_run ? "PLAY stop the transport" : "PLAY start the transport", C_TXT);
    line(212, "REC = TAP   GLO = BACK", C_OFF);
}

/* ---- MIDI in: from the main loop, and from app_idle while the screen draws (idle_ok) */
static uint32_t idle_ok;
static void app_idle(void)
{
    if (idle_ok) midi_poll(1);
}

static void app_init(void)                     /* the setup: once, at power-on */
{
#if BOARD_SMK37
    smk_pad_events = 1;                         /* the pads as events (smk_pad_take): they play here, lit while they sound */
#endif
    uint32_t k;
    for (k = 0; k < 27u; k++) key_step[k] = -1;
    for (k = 0; k < SEQ_STEPS; k++) key_step[STEP_KEY[k]] = (int8_t)k;
    if (blob_load(0, &ranch, sizeof ranch)) ranch_clear(&ranch);
    ranch_check(&ranch);
    if (slot_load(0, &bank, sizeof bank)) seq_clear(&bank);   /* the band's patterns */
    seq_check(&bank);
    seq_build_all();
    mon_from_ranch();
    set_load();
    midi_ch = set.ch;
    clk_tempo = set.tempo;
    clock_set_sync(set.sync_int);
    click_on = set.click;
    link_set(set.link);
}

static void app_step(void)                     /* one pass of the main loop (dinghy_web.c runs one a millisecond) */
{
    static uint32_t prev = 0, t_change = 0, dirty = 0, rdirty = 0, t_rchange = 0, page = 0;
    static uint32_t drawn = ~0u, look_drawn, status_drawn, anim_drawn, from = SCR_SHRINE, frame_t, cry_pop_seen;
    static uint32_t t_scr, cur, confirm_t, hatch_again, hatch_full, revealed;
    static uint32_t seq_from = SCR_MONSTER, seq_drawn, clock_drawn, hint_drawn, sstat_drawn, dcry_pop_seen;
    static int32_t seq_hold = -1, seq_knob = -1;   /* SEQ: the step key held; the knob turned last */
    static uint32_t seq_hold_used, seq_knob_t, seq_confirm_t;
    static const char *msg;
    static uint8_t held[27], sounding[27];      /* the note each key plays; it sounds (SEQ: a step key does not) */
#if BOARD_SMK37
    static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};   /* white key -> key */
    static uint8_t pad_note[16], ext_note[FM1_NKEY];
    static smk_pw_t wheel;
#endif
    uint32_t k;
    uint32_t keys, down, up, rel, b, lit = 0, st, go = ~0u;
    int32_t oct = (int8_t)set.oct, e, pre;
    uint32_t base = (uint32_t)((int32_t)KEY0 + 12 * oct);
    if (scr == ~0u) scr = mon_ok ? SCR_MONSTER : SCR_SHRINE;
    if (mirror_poll()) drawn = ~0u;             /* FM-1 Mirror opened (or rows were lost): everything drawn again */
    if (backup_poll()) { platform_poll(); return; }   /* a restore from the backup page: nothing else runs */
    platform_poll();
    clock_poll();

    if (link_mode == 2u) {                  /* VIBE LINK CONTROL: the panel is the VIBE's */
        int32_t o = oct;
        if (link_control(&o)) { drawn = ~0u; prev = fm1_in.notes; }
        if (o != oct) { set.oct = (uint8_t)o; dirty = 1; t_change = fm1_ms; }
        set.link = link_mode;
        midi_poll(0);                       /* (MIDI in still plays nothing here: the voices were stopped) */
        all_off();
        return;
    }

    keys = fm1_in.notes;                    /* bit k: key k (0 = F3 .. 26 = G5) */
    down = keys & ~prev;
    up = prev & ~keys;
    prev = keys;
    for (k = 0; k < 27u; k++) {             /* (a key stops the note it started: the octave may change meanwhile) */
#if BOARD_SMK37
        uint32_t vel = fm1_in.key_vel[SMK_KEY_F3 + k];   /* the SMK's keys feel the velocity */
#else
        uint32_t vel = 100;
#endif
        if (scr == SCR_TRACK && !page && !seq_rec) {   /* a track's page: the keys write at the cursor */
            if (down >> k & 1u) {
                uint32_t note = base + k;
                if (seq_sel == 0u) {            /* the drums: a white key turns its step on or off in the row; the black
                                                 * keys pick the rows in order (the 1st the kick, the 2nd the snare ...,
                                                 * the 6th the kick again) */
                    if (key_step[k] >= 0) {
                        uint32_t w = (uint32_t)key_step[k], on = pat()->drum[w] >> drum_row & 1u;
                        seq_toggle(pat(), 0, w, drum_row, 0);
                        if (!on) dr_hit(&kdr[drum_row], vel);
                        trk_cur[0] = w;
                    } else {
                        uint32_t j, nth = 0;
                        for (j = 0; j < k; j++) nth += key_step[j] < 0;   /* black keys to its left */
                        drum_row = nth % DR_N;
                        dr_hit(&kdr[drum_row], vel);
                    }
                    seq_last[0] = (uint8_t)drum_row;
                    seq_changed();
                } else {                        /* a monster: the note at the cursor, which moves on past it */
                    seq_pat_t *pp = pat();
                    uint32_t c = trk_cur[seq_sel], len;
                    held[k] = (uint8_t)note; sounding[k] = 1;
                    key_note(1, note, vel);
                    seq_put(pp, seq_sel, c, note, vel);
                    len = pp->len[seq_sel - 1u][c] ? pp->len[seq_sel - 1u][c] : 1u;
                    seq_last[seq_sel] = (uint8_t)note;
                    trk_cur[seq_sel] = (c + len) & (SEQ_STEPS - 1u);
                    roll_follow(seq_sel);
                    seq_changed();
                }
            }
            if (up >> k & 1u && sounding[k]) { key_note(0, held[k], 0); sounding[k] = 0; }
            continue;
        }
        if (scr == SCR_SEQ && !page && !seq_rec) {   /* SEQ: hold a step's key, play a note into it */
            if (down >> k & 1u) {
                if (seq_hold < 0 && key_step[k] >= 0) { seq_hold = (int32_t)k; seq_hold_used = 0; seq_gen++; }
                else {
                    held[k] = (uint8_t)(base + k); sounding[k] = 1;
                    key_note(1, held[k], vel);
                    if (seq_hold >= 0) { seq_enter((uint32_t)key_step[seq_hold], held[k], vel); seq_hold_used = 1; }
                }
            }
            if (up >> k & 1u) {
                if ((int32_t)k == seq_hold) {   /* let go with no note: the step on or off */
                    if (!seq_hold_used) seq_flip((uint32_t)key_step[k]);
                    seq_hold = -1; seq_gen++;
                } else if (sounding[k]) { key_note(0, held[k], 0); sounding[k] = 0; }
            }
            continue;
        }
        if (down >> k & 1u) { held[k] = (uint8_t)(base + k); sounding[k] = 1; key_note(1, held[k], vel); }
        if (up >> k & 1u) { key_note(0, held[k], 0); sounding[k] = 0; }
    }
    if (seq_hold >= 0 && (scr != SCR_SEQ || page || seq_rec || !(keys >> seq_hold & 1u))) { seq_hold = -1; seq_gen++; }
#if BOARD_SMK37
    while ((e = smk_extkey_take()) >= 0) {  /* the keys left and right of the FM-1's 27: key << 8 | velocity */
        uint32_t key = (uint32_t)e >> 8, vel = (uint32_t)e & 0x7Fu;
        if (key >= FM1_NKEY) continue;
        if (vel) { ext_note[key] = (uint8_t)(base + key - SMK_KEY_F3); key_note(1, ext_note[key], vel); }
        else if (ext_note[key]) { key_note(0, ext_note[key], 0); ext_note[key] = 0; }
    }
    while ((e = smk_pad_take()) >= 0) {     /* a pad: hardware pad << 8 | velocity (0 = let go) */
        uint32_t pad = ((uint32_t)e >> 8) & 15u, vel = (uint32_t)e & 0x7Fu;
        uint32_t w = pad < 8u ? pad + 8u : pad - 8u;   /* bottom row = white keys 1-8, top row 9-16 */
        if (vel) { pad_note[pad] = (uint8_t)(base + WHITE[w]); key_note(1, pad_note[pad], vel); }
        else if (pad_note[pad]) { key_note(0, pad_note[pad], 0); pad_note[pad] = 0; }
    }
    wheel_q12 = smk_pw_bend(&wheel, fm1_in.wheel[0], fm1_ms);   /* 1/4096 semitone */
#endif

    b = fm1_input_edges(&rel);              /* buttons pressed since the last call (bit = button id) */
    link_buttons(b, rel);                   /* (VIBE LINK ON: they go out as well) */
    link_master();
    if (b & (1u << BTN_OCT_DOWN) && oct > -2) { set.oct = (uint8_t)(oct - 1); dirty = 1; t_change = fm1_ms; }
    if (b & (1u << BTN_OCT_UP) && oct < 2) { set.oct = (uint8_t)(oct + 1); dirty = 1; t_change = fm1_ms; }
    pre = link_enc_take(ENC_PRESETS);       /* detents turned since the last call: the screens below use them */
    if (b & (1u << BTN_GLO) && scr != SCR_LISTEN && scr != SCR_HATCH) { page ^= 1u; drawn = ~0u; b &= ~(1u << BTN_GLO); }
    if (page == 1u) {                       /* GLOBAL: the panel is its own until GLO or HOME */
        int32_t c;
        uint32_t chg = 0;
        if (b & (1u << BTN_HOME)) { page = 0; drawn = ~0u; b = 0; }
        if ((e = link_enc_take(ENC_KNOB1)) != 0) { c = (int32_t)set.ch + e; set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c); chg = 1; }
        if ((e = link_enc_take(ENC_KNOB2)) != 0) { set.sync_int = e > 0; clock_set_sync(set.sync_int); chg = 1; }
        if ((e = link_enc_take(ENC_KNOB3)) != 0) { c = (int32_t)set.tempo + e; set.tempo = (uint8_t)(c < 40 ? 40 : c > 240 ? 240 : c); clk_tempo = set.tempo; chg = 1; }
        if ((e = link_enc_take(ENC_KNOB4)) != 0) { set.click = e > 0; click_on = set.click; chg = 1; }
        if (b & (1u << BTN_REC)) { clock_tap(); set.tempo = (uint8_t)clk_tempo; chg = 1; }
        if (b & (1u << BTN_PLAY)) { clock_toggle(); drawn = ~0u; }
        if (b & (1u << BTN_SEL)) { link_set(link_mode + 1u); set.link = link_mode; chg = 1; }
        if (chg) { dirty = 1; t_change = fm1_ms; drawn = ~0u; }
        if (link_mode == 2u) { all_off(); return; }
        b = 0;                                  /* (none of them reaches the screens below) */
    }
    midi_ch = set.ch;

    /* ---- the screens: what the buttons do there */
    switch (scr) {
    case SCR_MONSTER:
        if (pre && !page && ranch.count > 1u) { /* PRESETS: the next monster (or the one before), round the ranch */
            int32_t c = ((int32_t)ranch.active + pre) % (int32_t)ranch.count;
            ranch.active = (uint8_t)(c < 0 ? c + (int32_t)ranch.count : c);
            mon_from_ranch();
            knob_hot = -1;
            drawn = ~0u;
            rdirty = 1; t_rchange = fm1_ms;
        }
        if (b & (1u << BTN_PLAY)) cry_req++;
        if (b & (1u << BTN_REC)) go = SCR_LISTEN;
        if (b & (1u << BTN_HOME)) go = SCR_SHRINE;
        if (b & (1u << BTN_SEL)) go = SCR_RANCH;
        for (k = 0; k < 4u; k++)                /* KNOB 1-4: its voice, in its range, kept with it */
            if ((e = link_enc_take(ENC_KNOB1 + k)) != 0) {
                int32_t v = mon_ofs[k] + e, omin, omax;
                mv_knob_limits(&mon, k, &omin, &omax);   /* to each end of its range, and no further */
                mon_ofs[k] = (int8_t)(v < omin ? omin : v > omax ? omax : v);
                if (ranch.count) ranch.m[ranch.active].ofs[k] = mon_ofs[k];
                patch_set();
                knob_hot = (int32_t)k; knob_hot_t = fm1_ms; stage_dirty = 1;
                rdirty = 1; t_rchange = fm1_ms;
            }
        if (knob_hot >= 0 && fm1_ms - knob_hot_t > 1500u) { knob_hot = -1; stage_dirty = 1; }
        break;
    case SCR_SHRINE:
        if (b & (1u << BTN_REC)) go = SCR_LISTEN;
        if (b & (1u << BTN_SEL)) go = SCR_RANCH;
        if (b & (1u << BTN_HOME) && mon_ok) go = SCR_MONSTER;
        if (b & (1u << BTN_PLAY) && mon_ok) cry_req++;
        if (msg && fm1_ms - t_scr > 3000u) { msg = 0; drawn = ~0u; }
        break;
    case SCR_SEQ: {
        seq_pat_t *p = pat();
        if (page) break;                        /* (the GLOBAL page has the panel) */
        if (b & (1u << BTN_SEQ) || b & (1u << BTN_HOME)) { go = seq_from; break; }
        if (b & (1u << BTN_SEL)) { go = SCR_TRACK; break; }   /* the track chosen, on its own page */
        if ((e = link_enc_take(ENC_SELECT)) != 0) {   /* the track */
            int32_t c = (int32_t)seq_sel + e;
            seq_sel = (uint32_t)(c < 0 ? 0 : c >= (int32_t)SEQ_TRK ? (int32_t)SEQ_TRK - 1 : c);
            seq_knob = -1; seq_confirm_t = 0;
            patch_set();
            seq_gen++;
        }
        if (pre && !page) seq_turn_who(pre);    /* who plays it */
        if ((e = link_enc_take(ENC_ALGORITHM)) != 0) {   /* the pattern */
            int32_t c = (int32_t)bank.cur + e;
            bank.cur = (uint8_t)(c < 0 ? 0 : c >= (int32_t)SEQ_PATS ? (int32_t)SEQ_PATS - 1 : c);
            seq_build_all();
            seq_changed();
            drawn = ~0u;
        }
        for (k = 0; k < 4u; k++)                /* KNOB 1-4: the track's sound, kept in the pattern */
            if ((e = link_enc_take(ENC_KNOB1 + k)) != 0 && (seq_sel == 0u || p->who[seq_sel].on)) {
                seq_who_t *w = &p->who[seq_sel];
                monster_seed_t m;
                int32_t v = w->ofs[k] + e, omin, omax;
                if (seq_sel == 0u) { m.family = FAM_DRUMMER; m.seed = 0; } else seq_who_get(w, &m);
                knob_range(&m, k, &omin, &omax);
                w->ofs[k] = (int8_t)(v < omin ? omin : v > omax ? omax : v);
                seq_build(seq_sel);
                patch_set();
                seq_knob = (int32_t)k; seq_knob_t = fm1_ms;
                seq_changed();
            }
        if (seq_knob >= 0 && fm1_ms - seq_knob_t > 1500u) { seq_knob = -1; seq_gen++; }
        if (b & (1u << BTN_PLAY)) clock_toggle();
        if (b & (1u << BTN_REC)) { seq_rec ^= 1u; seq_gen++; }
        if (b & (1u << BTN_EDIT)) {             /* twice: the track cleared */
            if (seq_confirm_t && fm1_ms - seq_confirm_t < 3000u) { seq_clear_track(p, seq_sel); seq_confirm_t = 0; seq_changed(); }
            else { seq_confirm_t = fm1_ms ? fm1_ms : 1u; seq_gen++; }
        }
        if (seq_confirm_t && fm1_ms - seq_confirm_t >= 3000u) { seq_confirm_t = 0; seq_gen++; }
        break;
    }
    case SCR_TRACK: {
        if (page) break;
        if (b & (1u << BTN_SEQ)) { go = seq_from; break; }
        if (b & (1u << BTN_SEL) || b & (1u << BTN_HOME)) { go = SCR_SEQ; break; }
        if ((e = link_enc_take(ENC_SELECT)) != 0) {   /* the next track's page */
            int32_t c = (int32_t)seq_sel + e;
            seq_sel = (uint32_t)(c < 0 ? 0 : c >= (int32_t)SEQ_TRK ? (int32_t)SEQ_TRK - 1 : c);
            trk_knob = -1;
            if (seq_sel) roll_follow(seq_sel);
            patch_set();
            drawn = ~0u;
        }
        if ((e = link_enc_take(ENC_ALGORITHM)) != 0) {
            int32_t c = (int32_t)bank.cur + e;
            bank.cur = (uint8_t)(c < 0 ? 0 : c >= (int32_t)SEQ_PATS ? (int32_t)SEQ_PATS - 1 : c);
            seq_build_all();
            seq_changed();
            drawn = ~0u;
        }
        if (pre) {                              /* PRESETS: the cursor */
            int32_t c = ((int32_t)trk_cur[seq_sel] + pre) % (int32_t)SEQ_STEPS;
            trk_cur[seq_sel] = (uint32_t)(c < 0 ? c + (int32_t)SEQ_STEPS : c);
            if (seq_sel) roll_follow(seq_sel);
            seq_gen++;
        }
        for (k = 0; k < 4u; k++)
            if ((e = link_enc_take(ENC_KNOB1 + k)) != 0) trk_turn(k, e);
        if (b & (1u << BTN_EDIT)) { trk_view ^= 1u; trk_knob = -1; seq_gen++; }
        if (trk_knob >= 0 && fm1_ms - trk_knob_t > 1500u) { trk_knob = -1; seq_gen++; }
        if (b & (1u << BTN_PLAY)) clock_toggle();
        if (b & (1u << BTN_REC)) { seq_rec ^= 1u; seq_gen++; }
        break;
    }
    case SCR_LISTEN: {
        uint32_t still = summon_held(&phrase);  /* (a key held: the shrine waits for it, 12 s at most) */
        uint32_t end = b & (1u << BTN_PLAY) || (phrase.n && !still && fm1_ms - heard_t >= 2000u) ||
                       (phrase.n == SUMMON_MAX && !still && fm1_ms - heard_t >= 600u) || (still && fm1_ms - heard_t >= 12000u);
        if (b & (1u << BTN_HOME)) { listening = 0; go = from; break; }
        if (end) {                              /* what came of it */
            monster_seed_t m;
            int i;
            listening = 0;
            summon_close(&phrase, fm1_ms);
            if (summon_read(&phrase, &m)) { msg = "the shrine is silent"; go = SCR_SHRINE; break; }
            if ((i = ranch_find(&ranch, &m)) >= 0) {   /* one already here: it comes again, counted */
                ranch_again(&ranch, (uint32_t)i);
                ranch.active = (uint8_t)i;
                mon_from_ranch();
                hatch_again = 1;
                rdirty = 1; t_rchange = fm1_ms;
            } else {
                cry_t c;
                if (m.family == FAM_DRUMMER) cry_make_drum(&c, &phrase, &m);   /* a fill of its rhythm */
                else cry_make(&c, &phrase, &m);
                mon_set(&m, &c, 0);             /* (the keys play it already; HOME gives the old one back) */
                hatch_again = 0;
            }
            hatch_full = ranch.count >= RANCH_MAX;
            go = SCR_HATCH;
        }
        break;
    }
    case SCR_HATCH:
        if (hatch_again) {
            if (b || fm1_ms - t_scr > 3000u) go = SCR_MONSTER;
        } else if (revealed) {
            if (b & (1u << BTN_SAVE) && !hatch_full) {
                int i = ranch_add(&ranch, &mon, &cry, SPRITE_VER);
                if (i >= 0) { ranch.active = (uint8_t)i; rdirty = 1; t_rchange = fm1_ms; }
                go = SCR_MONSTER;
            }
            if (b & (1u << BTN_HOME)) { mon_from_ranch(); msg = "it went its way"; go = SCR_SHRINE; }
        }
        break;
    case SCR_RANCH:
        if ((e = link_enc_take(ENC_SELECT) + (page ? 0 : pre)) != 0 && ranch.count) {   /* SELECT or PRESETS */
            int32_t c = (int32_t)cur + e;
            cur = (uint32_t)(c < 0 ? 0 : c >= (int32_t)ranch.count ? (int32_t)ranch.count - 1 : c);
            confirm_t = 0; drawn = ~0u;
        }
        if (b & (1u << BTN_SEL) && cur < ranch.count) {
            ranch.active = (uint8_t)cur;
            mon_from_ranch();
            rdirty = 1; t_rchange = fm1_ms;
            go = SCR_MONSTER;
        }
        if (b & (1u << BTN_EDIT) && cur < ranch.count) {
            if (confirm_t && fm1_ms - confirm_t < 3000u) {
                ranch_remove(&ranch, cur);
                if (cur >= ranch.count && cur) cur--;
                mon_from_ranch();
                rdirty = 1; t_rchange = fm1_ms;
                confirm_t = 0;
            } else confirm_t = fm1_ms ? fm1_ms : 1u;
            drawn = ~0u;
        }
        if (confirm_t && fm1_ms - confirm_t >= 3000u) { confirm_t = 0; drawn = ~0u; }
        if (b & (1u << BTN_HOME)) go = mon_ok ? SCR_MONSTER : SCR_SHRINE;
        break;
    }
    if (b & (1u << BTN_SEQ) && (scr == SCR_MONSTER || scr == SCR_SHRINE || scr == SCR_RANCH) && go == ~0u) {
        seq_from = scr;                         /* SEQ: the band, from where it was opened */
        go = SCR_SEQ;
    }
    if (go != ~0u) {
        if (go == SCR_LISTEN) { from = scr; summon_reset(&phrase); listening = 1; heard_t = fm1_ms; }
        if (go == SCR_RANCH) { cur = ranch.active; confirm_t = 0; }
        if (go == SCR_HATCH) revealed = 0;
        if (go == SCR_HATCH && hatch_again) cry_req++;   /* one already here: it sings as it appears */
        if (go != SCR_SHRINE) msg = 0;
        if (go == SCR_SEQ) { seq_knob = -1; seq_confirm_t = 0; }
        if (go == SCR_TRACK) { trk_knob = -1; if (seq_sel) roll_follow(seq_sel); }
        scr = go;
        t_scr = fm1_ms;
        drawn = ~0u;
        if (IN_SEQ() || go == seq_from) patch_set();   /* the keys: the track's sound, or the monster's again */
    }
    seq_live = IN_SEQ() && seq_rec && clk_run;
    if (aud_t && fm1_ms - aud_t > 200u) { key_note(0, aud_note, 0); aud_t = 0; }
    if (scr == SCR_HATCH && !hatch_again && !revealed && fm1_ms - t_scr >= 2000u) { revealed = 1; cry_req++; drawn = ~0u; }

    midi_poll(0);
    if (cry_play.v.trig != cry_pop_seen) {      /* a note of the cry: it rises too */
        cry_pop_seen = cry_play.v.trig;
        note_pop(cry_play.v.note);
    }
    if (dcry.trig != dcry_pop_seen) {           /* a Drummer's hit: a note rises where its key would be */
        dcry_pop_seen = dcry.trig;
        note_pop((uint32_t)((int32_t)KEY0 + 12 * oct) + dcry.trig * 7u % 27u);
    }

    /* ---- the lights: what sounds (the cry too) on the keys of this octave; while listening, every key glows */
    oct = (int8_t)set.oct;
    base = (uint32_t)((int32_t)KEY0 + 12 * oct);
    for (k = 0; k < NV; k++)
        if (voice[k].gate && voice[k].note >= base && voice[k].note < base + 27u)
            lit |= 1u << (voice[k].note - base);
    if (cry_play.v.gate && cry_play.v.note >= base && cry_play.v.note < base + 27u)
        lit |= 1u << (cry_play.v.note - base);
    if (keys_drum) lit |= keys;                 /* (a hit sounds as long as its key is held, for the lights) */
    if (IN_SEQ() && !page) {                   /* SEQ: the 16 steps on the white keys; the clock's bright, the rest dim */
        const seq_pat_t *p = pat();
        uint32_t steps = 0, now = clk_run ? 1u << seq_step_now : 0u;
        for (k = 0; k < SEQ_STEPS; k++)
            if (scr == SCR_TRACK && !seq_sel ? p->drum[k] >> drum_row & 1u : (uint32_t)seq_step_has(p, seq_sel, k)) steps |= 1u << k;
        if (scr == SCR_TRACK && !clk_run) now = 1u << trk_cur[seq_sel];   /* (stopped: the cursor) */
        for (k = 0; k < 27u; k++) {
            int32_t w = key_step[k];
            if (w < 0) { fm1_led_key(KEY_LED(k), lit >> k & 1u); fm1_led_key_glow(KEY_LED(k), 0); continue; }
            fm1_led_key(KEY_LED(k), (now >> w & 1u) || (int32_t)k == seq_hold || (seq_rec && (lit >> k & 1u)));
            fm1_led_key_glow(KEY_LED(k), steps >> w & 1u);
        }
    } else
    for (k = 0; k < 27u; k++) {
        fm1_led_key(KEY_LED(k), lit >> k & 1u);
        fm1_led_key_glow(KEY_LED(k), scr == SCR_LISTEN);
    }
    fm1_led_key(BTN_OCT_DOWN, oct < 0);
    fm1_led_key(BTN_OCT_UP, oct > 0);
    fm1_led_key(BTN_GLO, page == 1u);
    fm1_led_key(BTN_SEQ, IN_SEQ());
    fm1_led_key(BTN_EDIT, (scr == SCR_SEQ && seq_confirm_t) || (scr == SCR_TRACK && trk_view));
    fm1_led_key(BTN_REC, scr == SCR_LISTEN || (IN_SEQ() && seq_rec));
    fm1_led_key(BTN_SAVE, scr == SCR_HATCH && revealed && !hatch_again && !hatch_full);
    fm1_led_key(BTN_SEL, scr == SCR_RANCH);
    {
        static uint32_t beat_seen, beat_t;   /* PLAY: lit while the transport runs, out for a moment on each beat */
        if (clk_ui_beat != beat_seen) { beat_seen = clk_ui_beat; beat_t = fm1_ms; }
        fm1_led_key(BTN_PLAY, clk_run && fm1_ms - beat_t > 90u);
    }
#if BOARD_SMK37
    for (k = 0; k < 16u; k++) {             /* a pad glows lilac while its key sounds */
        uint32_t w = k < 8u ? k + 8u : k - 8u, on = lit >> WHITE[w] & 1u;
        padled_set(k, on ? 90 : 4, on ? 60 : 2, on ? 128 : 8);
    }
    padled_flush();                         /* (sends only what changed) */
#endif

    /* ---- the drawing: a screen whole when it changes, then only what moves */
    idle_ok = 1;                            /* the drawing below may read MIDI meanwhile (LCD_IDLE) */
    st = scr | page << 4;
    if (drawn != st) {
        drawn = st;
        look_drawn = status_drawn = anim_drawn = ~0u;
        if (page) draw_global();
        else switch (scr) {
        case SCR_MONSTER: draw_monster_head(); break;
        case SCR_SHRINE: draw_shrine_head(msg); break;
        case SCR_LISTEN: draw_listen_head(fm1_ms); break;
        case SCR_SEQ: draw_seq_head(); seq_drawn = clock_drawn = hint_drawn = sstat_drawn = ~0u; break;
        case SCR_TRACK: draw_trk_head(seq_sel); seq_drawn = clock_drawn = sstat_drawn = ~0u; break;
        case SCR_HATCH: if (revealed || hatch_again) draw_hatched(hatch_again, hatch_full);
                        else { lcd_fill(0, 0, 240, 240, C_BLACK); line(170, "something stirs...", C_TXT); }
                        break;
        case SCR_RANCH: draw_ranch(cur, confirm_t != 0); break;
        }
    }
    if (!page) switch (scr) {
    case SCR_MONSTER:
        k = fm1_ms % 3500u < 150u;              /* a blink every 3.5 s */
        if (k != look_drawn || cache_gen != look_gen || (stage_dirty && fm1_ms - frame_t >= 20u) ||
            (pop_alive && fm1_ms - frame_t >= 33u)) {   /* ~30 frames a second while notes rise */
            look_drawn = k; frame_t = fm1_ms; stage_dirty = 0;
            pop_alive = (uint32_t)draw_stage((int)k);
        }
        if ((st = (uint32_t)(oct + 2) | (uint32_t)ranch.active << 4 | (uint32_t)ranch.count << 8) != status_drawn) {
            status_drawn = st;
            draw_status(oct, -1);               /* (the knobs: their boxes) */
        }
        break;
    case SCR_SHRINE:
        if ((k = fm1_ms / 80u) != anim_drawn) { anim_drawn = k; draw_altar(fm1_ms); }
        if (!msg && (k = whisper_at(fm1_ms)) != look_drawn) {   /* the next whisper */
            if (look_drawn != ~0u) line(152, WHISPER[k], C_WHISPER);
            look_drawn = k;
        }
        break;
    case SCR_LISTEN: {
        uint32_t left = phrase.n && !summon_held(&phrase) && fm1_ms - heard_t < 2000u ? 2000u - (fm1_ms - heard_t) : 0u;
        if ((k = phrase.n | (left / 50u) << 5) != anim_drawn) { anim_drawn = k; draw_listen(left); }
        if ((k = fm1_ms / HINT_MS) != look_drawn) { if (look_drawn != ~0u) draw_listen_hint(fm1_ms); look_drawn = k; }
        break;
    }
    case SCR_SEQ:
        if (seq_gen != seq_drawn) {
            seq_drawn = seq_gen;
            draw_seq_rows(seq_hold >= 0 ? key_step[seq_hold] : -1);
        }
        if ((k = clk_run ? seq_step_now : 99u) != clock_drawn) { clock_drawn = k; draw_seq_clock(seq_step_now, clk_run); }
        if ((k = (uint32_t)(seq_knob + 1) | (uint32_t)pat()->who[0].on << 4 | seq_sel << 5 | (uint32_t)pat()->who[seq_sel].on << 8 |
                 (seq_knob >= 0 ? (uint32_t)(uint8_t)pat()->who[seq_sel].ofs[seq_knob] << 9 : 0u) | (seq_confirm_t ? 1u << 17 : 0u)) != hint_drawn) {
            hint_drawn = k;
            if (seq_confirm_t) { line(174, "EDIT again: clear the track", C_GOLD); line(190, "", C_OFF); }
            else draw_seq_hint(seq_knob);
        }
        if ((k = clk_run | seq_rec << 1 | clock_bpm10() << 2) != sstat_drawn) { sstat_drawn = k; draw_seq_status(); }
        break;
    case SCR_TRACK:
        if (seq_gen != seq_drawn) {             /* what is on it */
            seq_drawn = seq_gen;
            if (seq_sel == 0u) draw_drum_grid(); else draw_roll(seq_sel);
            draw_trk_knobs(seq_sel);
            sstat_drawn = ~0u;
        }
        if ((k = clk_run ? seq_step_now : 99u) != clock_drawn) { clock_drawn = k; draw_trk_clock(); }
        if ((k = trk_knob >= 0 ? 1u : clk_run | seq_rec << 1 | clock_bpm10() << 2) != sstat_drawn) {
            sstat_drawn = k;
            draw_trk_status(seq_sel);
        }
        break;
    case SCR_HATCH:
        if (!revealed && !hatch_again && (k = (fm1_ms - t_scr) / 60u) != anim_drawn) { anim_drawn = k; draw_egg(fm1_ms - t_scr); }
        break;
    }
    idle_ok = 0;

    if (quiet() && !clk_run) {              /* 2 s after a change, silent and stopped (an erase stalls the sound and the clock) */
        if (dirty && fm1_ms - t_change > 2000u) { set_check(); settings_save(&set, sizeof set); dirty = 0; }
        else if (rdirty && fm1_ms - t_rchange > 2000u && scr != SCR_LISTEN) { blob_save(0, &ranch, sizeof ranch); rdirty = 0; }
        else if (seq_dirty && fm1_ms - seq_t_change > 2000u) { seq_check(&bank); slot_save(0, &bank, sizeof bank); seq_dirty = 0; }
    }
}

static void app_main(void)
{
    app_init();
    for (;;)
        app_step();
}
