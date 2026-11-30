/* SPDX-License-Identifier: GPL-3.0-only */
/* FM Rancher, on Dinghy (the smallest FM-1 firmware to build your own on): play a phrase at the shrine and a monster
 * hatches from it (seed.h), with a voice of its own (voice.h), a look and a name (sprite.h); keep up to 8 on the ranch
 * (ranch.h). Below it, platform.c is done (updates, the USB rescue, MIDI over USB and the TRS jack, USB audio, keys,
 * knobs, LEDs, the screen, flash storage; the FM-1 and the SMK-37), and the kit_*.h files bring what OberVave has grown.
 *
 *   keys       play the active monster's instrument, 4 voices: one of Felucca's engines or FM, picked by its family
 *              and seed (engines.h; none yet: a sine); out over USB-MIDI too
 *   the screens
 *     MONSTER  its name, family, instrument, look; PLAY its cry, KNOB 1-4 its instrument's own four (engines.h: in
 *              its range, kept), REC the shrine listens, HOME the shrine, SEL the ranch
 *     SHRINE   REC: it listens; SEL the ranch; HOME the monster
 *     LISTEN   play up to 16 notes (keys or MIDI); PLAY or 2 s of quiet ends it, HOME cancels
 *     HATCH    the egg, then who came: SAVE keeps it, HOME lets it go; one already on the ranch is simply there again
 *     RANCH    SELECT turns through them, SEL makes one active, EDIT twice lets one go, HOME back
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

static int32_t sine(uint32_t ph)                /* a full cycle over 2^32 -> -32767..32767 (a refined parabola, ~0.1 %) */
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y, ay;
    y = (x * (32768 - ax)) >> 13;               /* 4x(1-|x|), Q15 */
    ay = y < 0 ? -y : y;
    y += ((((y * ay) >> 15) - y) * 7373) >> 15; /* + 0.225 (y|y| - y) */
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}

/* 24 times a quarter while the transport runs (kit_clock.h, in the ISR): a beat clicks, the bar's first one higher */
static void app_tick(uint32_t tick, uint32_t ofs)
{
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

static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t i, scale;
    int32_t pitch, vol;
    clock_audio(n);                             /* the transport first: its ticks for this block */
    pitch = bend_q12() + wheel_q12;
    vib_ph += 137130000u;                       /* the mod wheel's vibrato: 5.5 Hz (2^32 * 5.5 * 256 / 44100 a block) */
    pitch += (sine(vib_ph) * (int32_t)midi_mod) >> 11;   /* up to +-1/2 semitone (32767 * 127 >> 11 = 2031) */
    scale = pitch_q16(pitch);
    vol = midi_vol_q15();
    {
        const mv_patch_t *p = &patches[patch_i];
        mv_render(voice, NV, 0, p, out, n, scale, vol);   /* the keys, bent, in the monster's instrument */
        if (cry_req != cry_seen) { cry_seen = cry_req; cry_start(&cry_play, &cry, &p->fm, cry_root); }
        mv_cry_render(&cry_play, p, out, n, vol);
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

static void play(uint32_t note, uint32_t vel)
{
    uint32_t v, pick = 0, best = 0xFFFFFFFFu;
    if (note > 127u || !vel) return;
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
    return !cry_busy(&cry_play);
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

static void patch_set(void)                     /* the active monster's voice into the patch the audio is not reading */
{
    uint32_t n = patch_i ^ 1u;
    if (mon_ok) mv_patch_make(&patches[n], &mon, mon_ofs);
    else { memset(&patches[n], 0, sizeof patches[n]); patches[n].engine = MV_FM; patches[n].fm = PLAIN; }
    patch_i = n;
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
enum { SCR_MONSTER, SCR_SHRINE, SCR_LISTEN, SCR_HATCH, SCR_RANCH };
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
    p = put(p, mv_preset_name(&patches[patch_i]));   /* its instrument */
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

static uint32_t knob_frac(uint32_t k)           /* KNOB k's place in its range, 0..1024 */
{
    int32_t lo, hi, v, step;
    mv_knob_get(&patches[patch_i], k, &v, &lo, &hi, &step);
    return hi > lo ? (uint32_t)((v - lo) * 1024 / (hi - lo)) : 512u;   /* (a range of one value: half way) */
}
static void cv_knobs(void)                      /* into the canvas of the monster's band (96 rows) */
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        int32_t x = 112 + (int32_t)(k & 1u) * 64, y = 2 + (int32_t)(k >> 1) * 48, w = 60, h = 44, tw;
        uint16_t edge = (int32_t)k == knob_hot ? C_ACC : RGB(60, 60, 70);
        char lab[12], *q = lab;
        const char *name = mon_ok ? mv_knob_name(&patches[patch_i], k) : "-";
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
        p = put(p, mv_knob_name(&patches[patch_i], (uint32_t)knob));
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

/* SHRINE: an altar whose stone glows, slowly */
static void draw_shrine_head(const char *msg)
{
    char s[40], *p;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, "SHRINE", C_ACC, 1);
    line(152, msg ? msg : "", C_GOLD);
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
static void draw_listen_head(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 4, 240, &FONT_L, "LISTENING", C_ACC, 1);
    line(190, "play a phrase: up to 16 notes", C_TXT);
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
    put(p, mv_preset_name(&patches[patch_i]));
    line(38, s, C_OFF);
    draw_monster_look(0);
    if (again) {
        p = put(s, "ALREADY HERE  x");
        put_u(p, 1u + ranch.m[ranch.active].again);
        line(170, s, C_GOLD);
        line(212, "any button", C_OFF);
        return;
    }
    if (mon.family >= FAM_DRONE) line(170, "A SECRET ONE", C_GOLD);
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
    if (blob_load(0, &ranch, sizeof ranch)) ranch_clear(&ranch);
    ranch_check(&ranch);
    mon_from_ranch();
    set_load();
    midi_ch = set.ch;
    clk_tempo = set.tempo;
    clock_set_sync(set.sync_int);
    click_on = set.click;
    link_set(set.link);
}

static uint32_t scr = ~0u;                      /* the screen (SCR_...), ~0 = not yet chosen */

static void app_step(void)                     /* one pass of the main loop (dinghy_web.c runs one a millisecond) */
{
    static uint32_t prev = 0, t_change = 0, dirty = 0, rdirty = 0, t_rchange = 0, page = 0;
    static uint32_t drawn = ~0u, look_drawn, status_drawn, anim_drawn, from = SCR_SHRINE, frame_t, cry_pop_seen;
    static uint32_t t_scr, cur, confirm_t, hatch_again, hatch_full, revealed;
    static const char *msg;
    static uint8_t held[27];                    /* the note each key plays */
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
        if (down >> k & 1u) { held[k] = (uint8_t)(base + k); key_note(1, held[k], vel); }
        if (up >> k & 1u) key_note(0, held[k], 0);
    }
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
    case SCR_LISTEN: {
        uint32_t end = b & (1u << BTN_PLAY) || (phrase.n && fm1_ms - heard_t >= 2000u) ||
                       (phrase.n == SUMMON_MAX && fm1_ms - heard_t >= 600u);
        if (b & (1u << BTN_HOME)) { listening = 0; go = from; break; }
        if (end) {                              /* what came of it */
            monster_seed_t m;
            int i;
            listening = 0;
            if (summon_read(&phrase, &m)) { msg = "the shrine is silent"; go = SCR_SHRINE; break; }
            if ((i = ranch_find(&ranch, &m)) >= 0) {   /* one already here: it comes again, counted */
                ranch_again(&ranch, (uint32_t)i);
                ranch.active = (uint8_t)i;
                mon_from_ranch();
                hatch_again = 1;
                rdirty = 1; t_rchange = fm1_ms;
            } else {
                cry_t c;
                cry_make(&c, &phrase, &m);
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
    if (go != ~0u) {
        if (go == SCR_LISTEN) { from = scr; summon_reset(&phrase); listening = 1; heard_t = fm1_ms; }
        if (go == SCR_RANCH) { cur = ranch.active; confirm_t = 0; }
        if (go == SCR_HATCH) revealed = 0;
        if (go == SCR_HATCH && hatch_again) cry_req++;   /* one already here: it sings as it appears */
        if (go != SCR_SHRINE) msg = 0;
        scr = go;
        t_scr = fm1_ms;
        drawn = ~0u;
    }
    if (scr == SCR_HATCH && !hatch_again && !revealed && fm1_ms - t_scr >= 2000u) { revealed = 1; cry_req++; drawn = ~0u; }

    midi_poll(0);
    if (cry_play.v.trig != cry_pop_seen) {      /* a note of the cry: it rises too */
        cry_pop_seen = cry_play.v.trig;
        note_pop(cry_play.v.note);
    }

    /* ---- the lights: what sounds (the cry too) on the keys of this octave; while listening, every key glows */
    oct = (int8_t)set.oct;
    base = (uint32_t)((int32_t)KEY0 + 12 * oct);
    for (k = 0; k < NV; k++)
        if (voice[k].gate && voice[k].note >= base && voice[k].note < base + 27u)
            lit |= 1u << (voice[k].note - base);
    if (cry_play.v.gate && cry_play.v.note >= base && cry_play.v.note < base + 27u)
        lit |= 1u << (cry_play.v.note - base);
    for (k = 0; k < 27u; k++) {
        fm1_led_key(KEY_LED(k), lit >> k & 1u);
        fm1_led_key_glow(KEY_LED(k), scr == SCR_LISTEN);
    }
    fm1_led_key(BTN_OCT_DOWN, oct < 0);
    fm1_led_key(BTN_OCT_UP, oct > 0);
    fm1_led_key(BTN_GLO, page == 1u);
    fm1_led_key(BTN_REC, scr == SCR_LISTEN);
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
        case SCR_LISTEN: draw_listen_head(); break;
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
        break;
    case SCR_LISTEN: {
        uint32_t left = phrase.n && fm1_ms - heard_t < 2000u ? 2000u - (fm1_ms - heard_t) : 0u;
        if ((k = phrase.n | (left / 50u) << 5) != anim_drawn) { anim_drawn = k; draw_listen(left); }
        break;
    }
    case SCR_HATCH:
        if (!revealed && !hatch_again && (k = (fm1_ms - t_scr) / 60u) != anim_drawn) { anim_drawn = k; draw_egg(fm1_ms - t_scr); }
        break;
    }
    idle_ok = 0;

    if (quiet() && !clk_run) {              /* 2 s after a change, silent and stopped (an erase stalls the sound and the clock) */
        if (dirty && fm1_ms - t_change > 2000u) { set_check(); settings_save(&set, sizeof set); dirty = 0; }
        else if (rdirty && fm1_ms - t_rchange > 2000u && scr != SCR_LISTEN) { blob_save(0, &ranch, sizeof ranch); rdirty = 0; }
    }
}

static void app_main(void)
{
    app_init();
    for (;;)
        app_step();
}
