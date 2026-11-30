// SPDX-License-Identifier: GPL-3.0-only
// The browser build in Node, as the worklet drives it (after Felucca's web/emu/emu_test.mjs): it loads with no
// imports, boots, draws, sings its cry on REC, plays the keys, turns the octave and keeps it in its storage.
//   node web/emu/emu_test.mjs build/emu/dinghy.wasm
import { readFileSync } from "node:fs";

const wasm = readFileSync(process.argv[2] || "build/emu/dinghy.wasm");
let fails = 0;
const check = (ok, what) => { console.log(`emu: ${what.padEnd(70)} ${ok ? "ok" : "FAIL"}`); if (!ok) fails++; };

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
const BTN_OCT_UP = 1, BTN_REC = 13;
const tap = (ex, b) => { ex.web_buttons(1 << b); run(ex, 30); ex.web_buttons(0); };

const ex = await boot(null);
check(true, "loads with no imports and boots");
check(ex.web_sample_rate() === 44100, "renders at 44.1 kHz");
const quiet = run(ex, 500);
check(quiet === 0, "silent until something plays");
const fb = new Uint16Array(ex.memory.buffer, ex.web_screen(), 240 * 240);
check(ex.web_screen_draws() > 0 && fb.some((p) => p !== 0), "the screen is drawn");
check(ex.web_now_ms() >= 500, "the device's clock runs with the audio");
check(ex.web_monster_family() === 1, "the monster the keys play: a Hound");

tap(ex, BTN_REC);
const cry = run(ex, 1500);
check(cry > 0.05 && cry <= 0.5, `REC: the cry sings (peak ${cry.toFixed(3)}, at most -6 dB)`);
run(ex, 1000);
ex.web_keys(1 << 7);                                // C4
const key = run(ex, 300);
check(key > 0.05, `a key plays the monster's voice (peak ${key.toFixed(3)})`);
check((ex.web_lit_keys() >> 7) & 1, "... and its LED lights");
ex.web_keys(0);
run(ex, 500);
ex.web_master(0);
ex.web_keys(1 << 7);
run(ex, 100);
const off = run(ex, 200);
check(off === 0, "MASTER all the way down: silent");
ex.web_keys(0);
ex.web_master(1023);

const w0 = ex.web_store_writes();
tap(ex, BTN_OCT_UP);
run(ex, 3000);                                      // dinghy.c saves 2 s after a change, when silent
check(ex.web_store_writes() > w0, "OCT+: the settings saved 2 s later");
const store = new Uint8Array(ex.memory.buffer, ex.web_store_ptr(), ex.web_store_size()).slice();
check(ex.web_octave() === 1, "the octave is +1");
const ex2 = await boot(store);
run(ex2, 200);
check(ex2.web_octave() === 1, "a device booted from that storage (the page reloaded): the octave is still +1");
const ex3 = await boot(null);
check(ex3.web_octave() === 0, "... and one booted from nothing: 0");

ex.web_keys(1 << 0 | 1 << 4 | 1 << 7 | 1 << 11);   // four keys held: all the voices sound
run(ex, 100);
let t0 = performance.now();
const held = run(ex, 10000);
const load = (performance.now() - t0) / 10000;
ex.web_keys(0);
console.log(`emu: 10 s of the device, 4 voices, in ${(load * 10000).toFixed(0)} ms (${(load * 100).toFixed(1)} % of real time)`);
check(held > 0.1, `... and they sound all the while (peak ${held.toFixed(3)})`);
check(load < 0.5, "faster than real time with room to spare");

console.log(fails ? `emu: ${fails} FAILED` : "emu: all ok");
process.exit(fails ? 1 : 0);
