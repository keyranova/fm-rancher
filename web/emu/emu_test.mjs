// SPDX-License-Identifier: GPL-3.0-only
// The browser build in Node, as the worklet drives it (after Felucca's web/emu/emu_test.mjs): it loads with no
// imports and boots at the shrine; a phrase on the keys hatches a monster, SAVE keeps it, the storage the page keeps
// brings it back after a reload, and the same phrase again finds it there instead of a second one.
//   node web/emu/emu_test.mjs build/emu/dinghy.wasm
import { readFileSync } from "node:fs";

const wasm = readFileSync(process.argv[2] || "build/emu/dinghy.wasm");
let fails = 0;
const check = (ok, what) => { console.log(`emu: ${what.padEnd(72)} ${ok ? "ok" : "FAIL"}`); if (!ok) fails++; };

async function boot(store) {
  const { instance } = await WebAssembly.instantiate(wasm, {});
  const ex = instance.exports;
  if (ex._initialize) ex._initialize();
  if (store) new Uint8Array(ex.memory.buffer, ex.web_store_ptr(), ex.web_store_size()).set(store);
  ex.web_master(1023);
  ex.web_boot();
  return ex;
}
// run ms of the device in render quanta of 128 frames; the peak of what came out
function run(ex, ms) {
  let peak = 0;
  for (let f = 0; f < ms * 44.1; f += 128) {
    ex.web_render(128);
    const l = new Float32Array(ex.memory.buffer, ex.web_out_l(), 128);
    for (const v of l) peak = Math.max(peak, Math.abs(v));
  }
  return peak;
}
const BTN = { OCT_UP: 1, SEL: 3, HOME: 8, SAVE: 9, PLAY: 12, REC: 13 };
const SCR = { MONSTER: 0, SHRINE: 1, LISTEN: 2, HATCH: 3, RANCH: 4 };
const ENC_PRESETS = 6;
const tap = (ex, b) => { ex.web_buttons(1 << b); run(ex, 30); ex.web_buttons(0); run(ex, 30); };
const store = (ex) => new Uint8Array(ex.memory.buffer, ex.web_store_ptr(), ex.web_store_size()).slice();
// C D E C E F G - E D C on the keys (key 7 = C4), a long G
function phrase(ex) {
  const keys = [7, 9, 11, 7, 11, 12, 14, 11, 9, 7], gaps = [300, 300, 300, 300, 300, 300, 600, 300, 300, 300];
  keys.forEach((k, i) => { ex.web_keys(1 << k); run(ex, 80); ex.web_keys(0); run(ex, gaps[i] - 80); });
}

const ex = await boot(null);
check(true, "loads with no imports and boots");
check(ex.web_sample_rate() === 44100, "renders at 44.1 kHz");
check(run(ex, 500) === 0, "silent until something plays");
const fb = new Uint16Array(ex.memory.buffer, ex.web_screen(), 240 * 240);
check(ex.web_screen_draws() > 0 && fb.some((p) => p !== 0), "the screen is drawn");
check(ex.web_screen_id() === SCR.SHRINE && ex.web_ranch_count() === 0, "an empty ranch: it starts at the shrine");
ex.web_keys(1 << 7);
const sine = run(ex, 300);
ex.web_keys(0);
run(ex, 300);
check(sine > 0.05, `no monster yet: the keys play a sine (peak ${sine.toFixed(3)})`);

tap(ex, BTN.REC);
check(ex.web_screen_id() === SCR.LISTEN, "REC: the shrine listens");
phrase(ex);
tap(ex, BTN.PLAY);
check(ex.web_screen_id() === SCR.HATCH, "a phrase, PLAY: something hatches");
const cry = run(ex, 2500);
check(cry > 0.05, `... and sings its cry (peak ${cry.toFixed(3)})`);
check(ex.web_monster_family() === 1, "a phrase in C major ending on C: a Hound");
const seed = ex.web_active_seed();
tap(ex, BTN.SAVE);
check(ex.web_screen_id() === SCR.MONSTER && ex.web_ranch_count() === 1, "SAVE: on the ranch, and on screen");
const w0 = ex.web_store_writes();
run(ex, 3000);
check(ex.web_store_writes() > w0, "kept in the storage 2 s later");

const ex2 = await boot(store(ex));
run(ex2, 300);
check(ex2.web_screen_id() === SCR.MONSTER && ex2.web_ranch_count() === 1 && ex2.web_active_seed() === seed,
      "the page reloaded: the same monster, on screen");
tap(ex2, BTN.REC);
phrase(ex2);
tap(ex2, BTN.PLAY);
check(ex2.web_screen_id() === SCR.HATCH && ex2.web_ranch_count() === 1 && ex2.web_active_again() === 1,
      "the same phrase again: it is already here, counted, not a second one");
run(ex2, 3500);
check(ex2.web_screen_id() === SCR.MONSTER, "... and back to it by itself");
tap(ex2, BTN.SEL);
check(ex2.web_screen_id() === SCR.RANCH, "SEL: the ranch");
tap(ex2, BTN.HOME);
tap(ex2, BTN.HOME);
check(ex2.web_screen_id() === SCR.SHRINE, "HOME, HOME: the monster, then the shrine");

tap(ex2, BTN.REC);
phrase(ex2);
ex2.web_keys(1 << 8);                               // one note more: someone new
run(ex2, 80);
ex2.web_keys(0);
tap(ex2, BTN.PLAY);
run(ex2, 2500);
const other = ex2.web_active_seed();
tap(ex2, BTN.HOME);
check(other !== seed && ex2.web_ranch_count() === 1 && ex2.web_active_seed() === seed && ex2.web_screen_id() === SCR.SHRINE,
      "another phrase, HOME: it goes its way, the one kept plays again");

tap(ex2, BTN.REC);                                  // a second one, kept: PRESETS turns between them
phrase(ex2);
ex2.web_keys(1 << 8);
run(ex2, 80);
ex2.web_keys(0);
tap(ex2, BTN.PLAY);
run(ex2, 2500);
tap(ex2, BTN.SAVE);
check(ex2.web_ranch_count() === 2 && ex2.web_active_seed() === other && ex2.web_screen_id() === SCR.MONSTER,
      "another phrase, SAVE: two on the ranch, the new one playing");
ex2.web_enc(ENC_PRESETS, 1);
run(ex2, 60);
check(ex2.web_active_seed() === seed && ex2.web_screen_id() === SCR.MONSTER, "PRESETS a step: the other monster plays");
ex2.web_enc(ENC_PRESETS, 1);
run(ex2, 60);
check(ex2.web_active_seed() === other, "... and a step more: round the ranch, back to the new one");
ex2.web_enc(ENC_PRESETS, -1);
run(ex2, 60);
check(ex2.web_active_seed() === seed, "... a step back: the first one again");
run(ex2, 3000);
const ex4 = await boot(store(ex2));
run(ex4, 300);
check(ex4.web_ranch_count() === 2 && ex4.web_active_seed() === seed, "the one PRESETS left playing is the one after a reload");

tap(ex2, BTN.OCT_UP);
run(ex2, 3000);
check(ex2.web_octave() === 1, "OCT+: the octave is +1");
const ex3 = await boot(store(ex2));
run(ex3, 200);
check(ex3.web_octave() === 1 && ex3.web_ranch_count() === 2, "... still +1 after a reload, the ranch as it was");

ex.web_master(0);
ex.web_keys(1 << 7);
run(ex, 100);
check(run(ex, 200) === 0, "MASTER all the way down: silent");
ex.web_keys(0);
ex.web_master(1023);

ex.web_keys(1 << 0 | 1 << 4 | 1 << 7 | 1 << 11);   // four keys held: all the voices sound
run(ex, 100);
const t0 = performance.now();
const held = run(ex, 10000);
const load = (performance.now() - t0) / 10000;
ex.web_keys(0);
console.log(`emu: 10 s of the device, 4 voices, in ${(load * 10000).toFixed(0)} ms (${(load * 100).toFixed(1)} % of real time)`);
check(held > 0.1, `... and they sound all the while (peak ${held.toFixed(3)})`);
check(load < 0.5, "faster than real time with room to spare");

console.log(fails ? `emu: ${fails} FAILED` : "emu: all ok");
process.exit(fails ? 1 : 0);
