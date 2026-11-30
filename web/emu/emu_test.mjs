// SPDX-License-Identifier: GPL-3.0-only
// The browser build in Node, as the worklet drives it (after Felucca's web/emu/emu_test.mjs): it loads with no
// imports and boots at the shrine; a phrase on the keys hatches a monster, SAVE keeps it, the storage the page keeps
// brings it back after a reload, and the same phrase again finds it there instead of a second one; the band (SEQ): a
// pattern entered by hand and recorded with REC plays, is kept in the storage and is there after a reload; a rhythm
// tapped on one key hatches a Drummer, which then plays the drum track.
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
const BTN = { OCT_UP: 1, SEL: 3, EDIT: 6, HOME: 8, SAVE: 9, SEQ: 11, PLAY: 12, REC: 13 };
const SCR = { MONSTER: 0, SHRINE: 1, LISTEN: 2, HATCH: 3, RANCH: 4, SEQ: 5 };
const ENC_SELECT = 0, ENC_PRESETS = 6;
const FAM_DRUMMER = 13;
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

// ---- the band: SEQ, the drums by hand, the monster on track 1, REC, and after a reload all of it again
const ex5 = await boot(store(ex2));
run(ex5, 300);
const keys = (ex, m, ms) => { ex.web_keys(m); run(ex, ms); };
const C4 = 60 + 12 * ex5.web_octave();                // (key 7 is C at this octave)
tap(ex5, BTN.SEQ);
check(ex5.web_screen_id() === SCR.SEQ, "SEQ: the band");
keys(ex5, 1 << 0, 60); keys(ex5, 1 << 0 | 1 << 19, 60); keys(ex5, 0, 60);   // step 1 held, C5: a kick
check(ex5.web_seq_drum(0) === 1, "hold step 1's key, play a C: a kick on step 1 (the starter kit)");
keys(ex5, 1 << 7, 60); keys(ex5, 0, 60);                                    // step 5's key alone: on, as the last
check(ex5.web_seq_drum(4) === 1, "step 5's key on its own: on, with what went last (the kick)");
keys(ex5, 1 << 7, 60); keys(ex5, 1 << 7 | 1 << 9, 60); keys(ex5, 0, 60);   // step 5 and a D: a snare too
check(ex5.web_seq_drum(4) === 3, "step 5 and a D: a snare as well");
ex5.web_enc(ENC_SELECT, 1); run(ex5, 30);
ex5.web_enc(ENC_PRESETS, 1); run(ex5, 30);
check(ex5.web_seq_who(1) !== 0, "track 2 chosen, PRESETS: a monster from the ranch plays it");
keys(ex5, 1 << 0, 60); keys(ex5, 1 << 0 | 1 << 7, 60); keys(ex5, 0, 60);   // step 1 and C4 on track 2
check(ex5.web_seq_note(1, 0) === C4, "... hold step 1's key, play C: it is on step 1");
tap(ex5, BTN.REC);
tap(ex5, BTN.PLAY);
check(ex5.web_running() === 1, "REC, PLAY: the transport runs");
let rec = 0;
const band = run(ex5, 1100);                          // into the bar, then a note played by hand
keys(ex5, 1 << 11, 80); keys(ex5, 0, 400);
for (let k = 1; k < 16; k++) if (ex5.web_seq_note(1, k) === C4 + 4) rec = k;
check(band > 0.05, `the band plays (peak ${band.toFixed(3)})`);
check(rec > 0, `REC: an E played by hand is on track 2, step ${rec + 1}`);
tap(ex5, BTN.PLAY);
tap(ex5, BTN.REC);
check(ex5.web_running() === 0, "PLAY again: stopped");
const w5 = ex5.web_store_writes();
run(ex5, 3000);
check(ex5.web_store_writes() > w5, "the patterns kept in the storage 2 s after the last change");
const ex6 = await boot(store(ex5));
run(ex6, 300);
check(ex6.web_seq_drum(0) === 1 && ex6.web_seq_drum(4) === 3 && ex6.web_seq_note(1, 0) === C4 &&
      ex6.web_seq_note(1, rec) === C4 + 4 && ex6.web_seq_who(1) === ex5.web_seq_who(1),
      "the page reloaded: the drums, track 2 and who plays it, as they were");

// ---- a rhythm on one key: a Drummer, then on the drum track
if (ex6.web_screen_id() !== SCR.SHRINE) tap(ex6, BTN.HOME);
check(ex6.web_screen_id() === SCR.SHRINE, "the shrine");
tap(ex6, BTN.REC);
[0, 250, 500, 625, 750, 1000].forEach((t, i, a) => { keys(ex6, 1 << 7, 60); keys(ex6, 0, (a[i + 1] ?? t + 300) - t - 60); });
run(ex6, 2200);
check(ex6.web_screen_id() === SCR.HATCH && ex6.web_monster_family() === FAM_DRUMMER, "one key tapped in a rhythm: a Drummer hatches");
const drumCry = run(ex6, 2500);
check(drumCry > 0.05, `... and its cry is a fill (peak ${drumCry.toFixed(3)})`);
const drummer = ex6.web_active_seed();
tap(ex6, BTN.SAVE);
tap(ex6, BTN.SEQ);
ex6.web_enc(ENC_PRESETS, 1); run(ex6, 30);
check(ex6.web_seq_who(0) === drummer, "SEQ, PRESETS on the drums: the Drummer plays the drum track");
const h0 = ex6.web_drum_hits();
tap(ex6, BTN.PLAY);
const kit = run(ex6, 2200);
tap(ex6, BTN.PLAY);
check(ex6.web_drum_hits() >= h0 + 4 && kit > 0.05, `... its kit plays the pattern (${ex6.web_drum_hits() - h0} hits, peak ${kit.toFixed(3)})`);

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
