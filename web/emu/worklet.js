// SPDX-License-Identifier: GPL-3.0-only
// The firmware in an AudioWorklet: dinghy.wasm is dinghy.c against a fake FM-1 (web/emu/dinghy_web.c). Each render
// quantum asks it for 128 frames, which runs the device's clock forward; between quanta the page's input goes in
// and, about 30 times a second (4 when the page is hidden), the screen, the lights and any changed storage go out.
// After Felucca's web/emu/worklet.js (hugelton/Felucca, GPL-3.0; itself after charlesvestal/fm1-x0x).

// A click's down and up can arrive within one render quantum, but the FM-1's contacts never close for less than its
// debounce: each change of the buttons or the keys stays HOLD_MS of the device's time before the next one goes in.
export const HOLD_MS = 24;

if (typeof registerProcessor === "function") {
  class Dinghy extends AudioWorkletProcessor {
    constructor() {
      super();
      this.ex = null;
      this.sentDraws = -1;
      this.sentWrites = -1;
      this.sentLeds = "";
      this.lastFrame = 0;
      this.period = 1 / 30;
      this.queue = [];
      this.nextOk = 0;
      this.port.onmessage = (e) => this.onMessage(e.data);
    }

    async onMessage(m) {
      if (m.type === "load") {
        try {
          const { instance } = await WebAssembly.instantiate(m.wasm, {});
          const ex = instance.exports;
          if (ex._initialize) ex._initialize();
          if (m.store && m.store.length === ex.web_store_size())
            new Uint8Array(ex.memory.buffer, ex.web_store_ptr(), ex.web_store_size()).set(m.store);
          ex.web_master(m.master ?? 700);
          ex.web_boot();
          this.ex = ex;
          this.sentWrites = ex.web_store_writes();
          this.port.postMessage({ type: "ready", rate: ex.web_sample_rate() });
        } catch (err) {
          this.port.postMessage({ type: "error", message: String((err && err.message) || err) });
        }
        return;
      }
      const ex = this.ex;
      if (!ex) return;
      if (m.type === "buttons" || m.type === "keys") this.queue.push(m);
      else if (m.type === "enc") ex.web_enc(m.id, m.n | 0);
      else if (m.type === "master") ex.web_master(m.value | 0);
      else if (m.type === "midi") ex.web_midi(m.data[0] | 0, m.data[1] | 0, m.data[2] | 0);
      else if (m.type === "visible") this.period = m.on ? 1 / 30 : 1 / 4;
    }

    publish() {
      const ex = this.ex, mem = ex.memory.buffer, msg = { type: "frame" }, transfer = [];
      const leds = [ex.web_lit_buttons(), ex.web_lit_keys(), ex.web_dim_buttons(), ex.web_dim_keys()];
      const key = leds.join(",");
      if (key !== this.sentLeds) { this.sentLeds = key; msg.leds = leds; }
      const draws = ex.web_screen_draws();
      if (draws !== this.sentDraws) {
        this.sentDraws = draws;
        msg.fb = new Uint16Array(mem, ex.web_screen(), 240 * 240).slice();
        transfer.push(msg.fb.buffer);
      }
      const writes = ex.web_store_writes();
      if (writes !== this.sentWrites) {               // a save is done within one main-loop pass: whole here
        this.sentWrites = writes;
        msg.store = new Uint8Array(mem, ex.web_store_ptr(), ex.web_store_size()).slice();
        transfer.push(msg.store.buffer);
      }
      if (msg.leds || msg.fb || msg.store) this.port.postMessage(msg, transfer);
    }

    input() {
      const ex = this.ex, now = ex.web_now_ms();
      while (this.queue.length && now - this.nextOk >= 0) {
        const m = this.queue.shift();
        if (m.type === "buttons") ex.web_buttons(m.mask >>> 0);
        else ex.web_keys(m.mask >>> 0);
        this.nextOk = now + HOLD_MS;
      }
    }

    process(inputs, outputs) {
      const ex = this.ex;
      if (!ex) return true;
      if (this.queue.length) this.input();
      const out = outputs[0], n = out[0].length;
      ex.web_render(n);
      out[0].set(new Float32Array(ex.memory.buffer, ex.web_out_l(), n));
      if (out[1]) out[1].set(new Float32Array(ex.memory.buffer, ex.web_out_r(), n));
      if (currentTime - this.lastFrame >= this.period) {
        this.lastFrame = currentTime;
        this.publish();
      }
      return true;
    }
  }
  registerProcessor("dinghy", Dinghy);
}
