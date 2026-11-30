/* SPDX-License-Identifier: GPL-3.0-only */
/* A fake FM-1 in the browser: tests/host.c's, without a script, files or stdio. platform.c includes this instead of
 * the hardware when DINGHY_WEB is set (web/emu/dinghy_web.c); the page drives it through dinghy_web.c's exports.
 * The panel, the screen (240 x 240 RGB565), the storage (settings, blobs, slots in one buffer the page keeps),
 * MIDI in from Web MIDI. Not here: USB, the TRS jack, the updater, the SMK-37. */
#include <stdint.h>
#include <string.h>

#ifndef APP_NAME
#define APP_NAME "DINGHY"
#endif
#ifndef APP_VER
#define APP_VER "web"
#endif
#define FS 44100u
#define HALF_FRAMES 256u

static volatile uint32_t fm1_ms;

/* the panel: keys bit k (0 = F3), buttons bit BTN_..., the encoders' detents owed to the app */
static struct { uint32_t notes, buttons; } fm1_in;
static uint32_t web_pressed, web_released;
static int32_t web_enc_steps[7];
static uint32_t fm1_input_edges(uint32_t *released)
{
    uint32_t b = web_pressed;
    *released = web_released;
    web_pressed = web_released = 0;
    return b;
}
static uint32_t web_notes_pressed;
static uint32_t fm1_input_note_edges(void) { uint32_t n = web_notes_pressed; web_notes_pressed = 0; return n; }
static int32_t fm1_enc_take(uint32_t e) { int32_t v = web_enc_steps[e % 7u]; web_enc_steps[e % 7u] = 0; return v; }
static void fm1_irq_off(void) {}                 /* (the audio runs between the main loop's passes) */
static void fm1_irq_on(void) {}
static uint64_t web_leds, web_glow;              /* bit id: 0..13 the buttons, 14..40 the keys */
static void fm1_led_key(uint32_t id, int on) { if (on) web_leds |= (uint64_t)1 << id; else web_leds &= ~((uint64_t)1 << id); }
static void fm1_led_key_glow(uint32_t id, int on) { if (on) web_glow |= (uint64_t)1 << id; else web_glow &= ~((uint64_t)1 << id); }

/* the MASTER knob, 0..1023 as the ADC reads it */
static uint32_t web_master_adc = 700;
enum { FM1_ADC_BATT = 3, FM1_ADC_MASTER = 4 };
static int32_t fm1_adc_read(uint32_t ch) { return ch == FM1_ADC_MASTER ? (int32_t)web_master_adc : 620; }

/* the screen: 240 x 240 RGB565 (host.c's byte order: as drawn, not as the panel gets it) */
static uint16_t fb[240 * 240];
static uint32_t web_draws;
static void lcd_sync(void) {}
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, j;
    for (j = y; j < y + h && j < 240u; j++)
        for (i = x; i < x + w && i < 240u; i++)
            fb[j * 240u + i] = c;
    web_draws++;
}
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px)
{
    uint32_t i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            if (x + i < 240u && y + j < 240u) {
                uint16_t c = px[j * w + i];
                fb[(y + j) * 240u + x + i] = (uint16_t)(c >> 8 | c << 8);   /* (gfx.c sends the bytes swapped) */
            }
    web_draws++;
}
#ifndef CV_MAX
#define CV_MAX (240u * 64u)
#endif
#include "../../firmware/src/gfx.c"

/* storage: settings, 8 blobs, 8 slots in one buffer (each: a used byte, a 24-bit length, the data) the page saves
 * whole whenever web_store_writes() moves, and hands back before boot */
#include "../../firmware/src/store.h"
#define WEB_SET_AT 0u
#define WEB_BLOB_AT(i) ((SECTOR_MAX + 4u) * (1u + (i)))
#define WEB_SLOT_AT(i) ((SECTOR_MAX + 4u) * (1u + NBLOB) + (SLOT_MAX + 4u) * (i))
static uint8_t web_store[(SECTOR_MAX + 4u) * (1u + NBLOB) + (SLOT_MAX + 4u) * NSLOT];
static uint32_t web_writes;
static int web_load(uint32_t at, uint32_t max, void *p, uint32_t n)
{
    const uint8_t *a = web_store + at;
    if (!a[0] || n > max || (uint32_t)(a[1] | a[2] << 8 | a[3] << 16) != n) return -1;
    memcpy(p, a + 4, n);
    return 0;
}
static int web_save(uint32_t at, uint32_t max, const void *p, uint32_t n)
{
    uint8_t *a = web_store + at;
    if (n > max) return -1;
    a[0] = 1; a[1] = (uint8_t)n; a[2] = (uint8_t)(n >> 8); a[3] = (uint8_t)(n >> 16);
    memcpy(a + 4, p, n);
    web_writes++;
    return 0;
}
static int settings_load(void *p, uint32_t n) { return web_load(WEB_SET_AT, SECTOR_MAX, p, n); }
static int settings_save(const void *p, uint32_t n) { return web_save(WEB_SET_AT, SECTOR_MAX, p, n); }
static int blob_load(uint32_t i, void *p, uint32_t n) { return i < NBLOB ? web_load(WEB_BLOB_AT(i), SECTOR_MAX, p, n) : -1; }
static int blob_save(uint32_t i, const void *p, uint32_t n) { return i < NBLOB ? web_save(WEB_BLOB_AT(i), SECTOR_MAX, p, n) : -1; }
static int slot_load(uint32_t i, void *p, uint32_t n) { return i < NSLOT ? web_load(WEB_SLOT_AT(i), SLOT_MAX, p, n) : -1; }
static int slot_save(uint32_t i, const void *p, uint32_t n) { return i < NSLOT ? web_save(WEB_SLOT_AT(i), SLOT_MAX, p, n) : -1; }

/* MIDI: in from the page (Web MIDI), as USB; out goes nowhere yet */
static uint8_t mq[64][3];
static uint32_t mq_w, mq_r;
static int midi_get(uint8_t *st, uint8_t *d1, uint8_t *d2)
{
    if (mq_r == mq_w) return 0;
    *st = mq[mq_r % 64u][0]; *d1 = mq[mq_r % 64u][1]; *d2 = mq[mq_r % 64u][2];
    mq_r++;
    return 1;
}
static void midi_send(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; }

static void app_audio(int32_t *out, uint32_t n);
static void app_main(void);

/* the main loop's duties (platform.c's): here only the MASTER knob, as the FM-1 turns it into a level. The clock
 * and the audio are dinghy_web.c's (web_ms), which runs one pass of the main loop each millisecond */
static int32_t master_q12 = 2048;
static void platform_poll(void)
{
    static int32_t knob_avg = 512 * 16;
    uint32_t k10;
    knob_avg += ((int32_t)web_master_adc * 16 - knob_avg) / 8;
    k10 = (uint32_t)(knob_avg / 16);
    master_q12 = (int32_t)((k10 * k10) >> 8);
}
