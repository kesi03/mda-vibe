// Check that the firmware is rate- and block-size-agnostic.
//   node tools/check_blocks.mjs sdk/build/mda-vibe.wasm [rate|all]
// Omitting the rate runs 44.1, 48 and 96 kHz.  Each run cycles through 1..256
// frame audio blocks with and without live inputs, playing JX10 through the
// vocoder and talkbox.  Every rendered frame must be finite and the passage
// must be audible; a fixed 128-frame host is not the only supported shape.

import fs from 'fs';

const [, , wasmFile, rateArg] = process.argv;
if (!wasmFile) {
  console.error('usage: node tools/check_blocks.mjs <firmware.wasm> [rate|all]');
  process.exit(2);
}

const RATES = rateArg && rateArg !== 'all' ? [+rateArg] : [44100, 48000, 96000];
const BLOCKS = [1, 2, 3, 5, 7, 11, 17, 31, 63, 64, 65, 127, 128, 129, 191, 255, 256];
const BYTES = fs.readFileSync(wasmFile);
const MODULE = new WebAssembly.Module(BYTES);

function instance() {
  const box = {};
  box.inst = new WebAssembly.Instance(MODULE, { env: {
    vibe_host_log: () => {},
    vibe_host_request: () => {},
    vibe_host_store: () => -1,
  } });
  return box.inst.exports;
}

function run(rate, withInput) {
  const e = instance();
  e.vibe_wasm_init(rate);

  // JX10 program 0 plus both appended input processors.  Their neutral bypass
  // is checked by the other analyzers; here they must also survive odd blocks.
  e.vibe_wasm_event(10, 0, 0, 4, 0);        // engine: JX10
  e.vibe_wasm_event(10, 1, 0, 0, 0);        // program 0
  e.vibe_wasm_event(10, 100, 0, 0.70, 0);   // vocoder mix
  e.vibe_wasm_event(10, 109, 0, 0.70, 0);   // talkbox mix
  e.vibe_wasm_event(10, 110, 0, 0.35, 0);   // talk wet
  e.vibe_wasm_event(10, 111, 0, 0.65, 0);   // talk dry
  if (withInput) {
    e.vibe_wasm_event(10, 101, 0, 0, 0);    // IN 1
    e.vibe_wasm_event(10, 112, 0, 1, 0);    // IN 2
  }
  e.vibe_wasm_event(9, 60, 1, 0.90, 0);     // note on

  let frame = 0, k = 0, peak = 0, sum = 0, samples = 0, bad = 0, noteOff = false;
  const target = Math.ceil(rate * 2.5);
  while (frame < target) {
    const n = BLOCKS[k++ % BLOCKS.length];
    if (!noteOff && frame >= rate * 1.5) {
      e.vibe_wasm_event(9, 60, 0, 0, 0);
      noteOff = true;
    }
    const io = new Float32Array(e.memory.buffer, e.vibe_wasm_io(), 1024);
    if (withInput) {
      for (let i = 0; i < n; i++) {
        io[i] = 0.45 * Math.sin(2 * Math.PI * 130 * (frame + i) / rate);
        io[768 + i] = 0.45 * Math.sin(2 * Math.PI * 190 * (frame + i) / rate);
      }
    }
    e.vibe_wasm_audio(n, withInput ? 3 : 0);
    const out = new Float32Array(e.memory.buffer, e.vibe_wasm_io(), 768);
    for (let i = 0; i < n; i++) {
      for (const v of [out[256 + i], out[512 + i]]) {
        if (!Number.isFinite(v) || Math.abs(v) > 2.0) bad++;
        else { peak = Math.max(peak, Math.abs(v)); sum += v * v; samples++; }
      }
    }
    if (k % 64 === 0) e.vibe_wasm_draw();
    frame += n;
  }
  return { rate, input: withInput, blocks: k, bad, peak: +peak.toFixed(3),
           rms: +Math.sqrt(sum / Math.max(1, samples)).toFixed(5) };
}

let failed = 0;
for (const rate of RATES) {
  if (!Number.isFinite(rate) || rate < 8000) {
    console.error(`bad rate: ${rate}`);
    process.exit(2);
  }
  for (const withInput of [false, true]) {
    const r = run(rate, withInput);
    const ok = r.bad === 0 && r.peak > 0.002 && r.peak <= 2.0 && r.rms > 0.001;
    if (!ok) failed++;
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${rate} Hz  ${withInput ? 'IN 1+2' : 'fallback'}  ` +
                `blocks ${r.blocks}  peak ${r.peak}  rms ${r.rms}  bad ${r.bad}`);
  }
}
console.log(`${failed ? 'FAILED' : 'PASSED'}: ${failed} run(s) failed`);
process.exit(failed ? 1 : 0);
