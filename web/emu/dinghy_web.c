/* SPDX-License-Identifier: GPL-3.0-only */
/* The firmware in the browser, after Felucca's web/emu/felucca_web.c (hugelton/Felucca, GPL-3.0; itself after X0X's
 * browser build, charlesvestal/fm1-x0x): dinghy.c, unchanged, against a fake FM-1 (web/emu/web_fm1.c), compiled to
 * WebAssembly and run in an AudioWorklet (web/emu/worklet.js):
 *   - the device clock: fm1_ms advances with the audio the worklet asks for; app_audio renders each block of
 *     HALF_FRAMES as the FM-1's I2S would ask for it, the MASTER knob scales it as platform.c does;
 *   - the main loop: one pass of dinghy.c's (app_step) every millisecond, as tests/host.c runs it;
 *   - the panel, the screen, the storage, MIDI in: web_fm1.c, through the exports below.
 *   web/emu/build.sh  ->  build/emu/{dinghy.wasm, worklet.js, index.html} */
#define DINGHY_HOST 1                           /* (the kits: no flash backup, no USB mirror, no VIBE LINK out) */
#define DINGHY_WEB 1
#include "../../firmware/src/dinghy.c"

#define EXPORT __attribute__((used, visibility("default")))

/* the sound: a ring of stereo floats, filled by web_ms, drained by web_render */
#define RING 4096u
static float ring[RING * 2u];
static uint32_t ring_w, ring_r, web_owed, web_booted;
static int32_t web_blk[2u * HALF_FRAMES];

static float web_level(int32_t v)               /* platform.c: the MASTER knob, the clip, 6 dB under full scale */
{
    v = (v * master_q12) >> 12;
    v = v > 32767 ? 32767 : v < -32767 ? -32767 : v;
    return (float)v / 65536.0f;
}

/* one millisecond of the device: the clock, the audio blocks due by now, one pass of the main loop */
static void web_ms(void)
{
    uint32_t i;
    fm1_ms++;
    web_owed += FS;
    while (web_owed >= 1000u * HALF_FRAMES) {
        web_owed -= 1000u * HALF_FRAMES;
        memset(web_blk, 0, sizeof web_blk);
        app_audio(web_blk, HALF_FRAMES);
        for (i = 0; i < HALF_FRAMES; i++) {
            uint32_t j = (ring_w++ % RING) * 2u;
            ring[j] = web_level(web_blk[2u * i]);
            ring[j + 1u] = web_level(web_blk[2u * i + 1u]);
        }
    }
    if (web_booted) app_step();
}

static float out_l[1024], out_r[1024];
EXPORT float *web_out_l(void) { return out_l; }
EXPORT float *web_out_r(void) { return out_r; }
/* n frames (<= 1024) into out_l / out_r: the device runs until they exist */
EXPORT void web_render(uint32_t n)
{
    uint32_t k;
    if (n > 1024u) n = 1024u;
    while (ring_w - ring_r < n) web_ms();
    for (k = 0; k < n; k++) {
        uint32_t i = (ring_r++ % RING) * 2u;
        out_l[k] = ring[i];
        out_r[k] = ring[i + 1u];
    }
}

/* the storage the page keeps: handed in before web_boot, read back whenever web_store_writes moves */
EXPORT uint8_t *web_store_ptr(void) { return web_store; }
EXPORT uint32_t web_store_size(void) { return sizeof web_store; }
EXPORT uint32_t web_store_writes(void) { return web_writes; }
EXPORT void web_boot(void)
{
    if (web_booted) return;
    app_init();
    web_booted = 1;
}

/* input: buttons bit b = BTN_... (platform.c's ids), keys bit k = key k (F3 .. G5), encoders by ENC_... id,
 * MASTER 0..1023, a MIDI channel message as it arrives over USB */
EXPORT void web_buttons(uint32_t mask)
{
    uint32_t old = fm1_in.buttons;
    mask &= (1u << 14) - 1u;
    web_pressed |= mask & ~old;
    web_released |= old & ~mask;
    fm1_in.buttons = mask;
}
EXPORT void web_keys(uint32_t mask)
{
    uint32_t old = fm1_in.notes;
    mask &= (1u << 27) - 1u;
    web_notes_pressed |= mask & ~old;
    fm1_in.notes = mask;
}
EXPORT void web_enc(uint32_t id, int32_t n) { if (id < 7u) web_enc_steps[id] += n; }
EXPORT void web_master(uint32_t v) { web_master_adc = v > 1023u ? 1023u : v; }
EXPORT uint32_t web_midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (st < 0x80u || st >= 0xF0u || mq_w - mq_r >= 64u) return 0;
    mq[mq_w % 64u][0] = (uint8_t)st; mq[mq_w % 64u][1] = (uint8_t)(d1 & 127u); mq[mq_w % 64u][2] = (uint8_t)(d2 & 127u);
    mq_w++;
    return 1;
}

/* the LEDs: buttons bit b = BTN_... lit, keys bit k; the dim glow alike */
EXPORT uint32_t web_lit_buttons(void) { return (uint32_t)(web_leds & 0x3FFFu); }
EXPORT uint32_t web_lit_keys(void) { return (uint32_t)(web_leds >> 14) & 0x7FFFFFFu; }
EXPORT uint32_t web_dim_buttons(void) { return (uint32_t)(web_glow & 0x3FFFu); }
EXPORT uint32_t web_dim_keys(void) { return (uint32_t)(web_glow >> 14) & 0x7FFFFFFu; }

EXPORT uint16_t *web_screen(void) { return fb; }   /* RGB565 */
EXPORT uint32_t web_screen_draws(void) { return web_draws; }
EXPORT uint32_t web_now_ms(void) { return fm1_ms; }
EXPORT uint32_t web_sample_rate(void) { return FS; }
EXPORT uint32_t web_monster_family(void) { return mon_ok ? mon.family : 255u; }   /* (for web/emu/emu_test.mjs) */
EXPORT int32_t web_octave(void) { return (int8_t)set.oct; }
EXPORT uint32_t web_screen_id(void) { return scr; }   /* SCR_MONSTER .. SCR_RANCH */
EXPORT uint32_t web_ranch_count(void) { return ranch.count; }
EXPORT uint32_t web_active_seed(void) { return mon_ok ? mon.seed : 0u; }
EXPORT uint32_t web_active_again(void) { return ranch.count ? ranch.m[ranch.active].again : 0u; }
EXPORT uint32_t web_seq_has(uint32_t t, uint32_t step) { return t < SEQ_TRK ? (uint32_t)seq_step_has(pat(), t, step) : 0u; }
EXPORT uint32_t web_seq_drum(uint32_t step) { return pat()->drum[step & 15u]; }
EXPORT uint32_t web_seq_note(uint32_t t, uint32_t step) { return t && t <= SEQ_MON ? pat()->note[t - 1u][step & 15u] : 0u; }
EXPORT uint32_t web_seq_who(uint32_t t) { return t < SEQ_TRK && pat()->who[t].on ? pat()->who[t].seed : 0u; }
EXPORT uint32_t web_seq_step(void) { return seq_step_now; }
EXPORT uint32_t web_running(void) { return clk_run; }
EXPORT uint32_t web_drum_hits(void) { uint32_t s, n = 0; for (s = 0; s < DR_N; s++) n += sdr[s].seen; return n; }
