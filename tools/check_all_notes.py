"""Measure every MIDI note in a raw-MIDI wasmtest render.

Usage: python tools/check_all_notes.py <audio.wav> [start_note] [end_note]

The render is made by wasmtest-midi-grand.json / wasmtest-midi-epiano.json:
real MIDI note-on / note-off messages (type 5, not already-converted notes),
factory program 0, performance octave and transpose both zero.  Each note is
measured from its attack with an FFT peak search around ET plus its first
harmonics; a grand or ePiano that follows the Windows MIDI keyboard reports
about 0 cents for every note.  The default range is 9..127: MIDI 0..8 have no
usable grand ROM sample.
"""

import math
import struct
import sys

import numpy as np

NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
STEP = 0.38
T0 = 0.30
NFFT = 1 << 19


def read_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos = 12
    rate = None
    payload = None
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        length = struct.unpack_from("<I", data, pos + 4)[0]
        body = pos + 8
        if cid == b"fmt ":
            rate = struct.unpack_from("<I", data, body + 4)[0]
        elif cid == b"data":
            payload = data[body:body + length]
        pos = body + length + (length & 1)
    if rate is None or payload is None:
        raise ValueError("WAV has no fmt/data chunk")
    x = np.frombuffer(payload, dtype="<f4")
    if x.size % 2:
        x = x[:-1]
    return rate, x.reshape(-1, 2)


def note_name(note):
    return "%s%d" % (NAMES[note % 12], note // 12 - 1)


def measure(rate, stereo, note):
    f0 = 440.0 * 2.0 ** ((note - 69) / 12.0)
    start = T0 + note * STEP
    a = int((start + 0.06) * rate)
    b = int((start + 0.29) * rate)
    w = stereo[a:b]
    if len(w) < 256:
        return None
    channel = 0 if np.dot(w[:, 0], w[:, 0]) >= np.dot(w[:, 1], w[:, 1]) else 1
    x = w[:, channel].astype(np.float64)
    rms = math.sqrt(float(np.dot(x, x)) / len(x))
    if rms < 2e-5:
        return None, rms

    windowed = x * np.hanning(len(x))
    spec = np.abs(np.fft.rfft(windowed, n=NFFT))
    freqs = np.fft.rfftfreq(NFFT, 1.0 / rate)
    peak_all = float(spec.max())
    if peak_all < 1e-8:
        return None, rms

    cents, weights = [], []
    for h in (1, 2, 3, 4):
        target = f0 * h
        if target > rate * 0.49:
            break
        lo = target * 2.0 ** (-80.0 / 1200.0)
        hi = min(target * 2.0 ** (80.0 / 1200.0), rate * 0.49)
        i0 = int(math.floor(lo * NFFT / rate))
        i1 = int(math.ceil(hi * NFFT / rate)) + 1
        if i1 <= i0 or i1 > len(spec):
            continue
        seg = spec[i0:i1]
        k = int(np.argmax(seg))
        mag = float(seg[k])
        if mag < 0.012 * peak_all:
            continue
        f = (i0 + k) * rate / NFFT
        cents.append(1200.0 * math.log2(f / target))
        weights.append(mag / h)
    if not cents:
        return None, rms
    cents_np = np.asarray(cents)
    weights_np = np.asarray(weights)
    return float(np.average(cents_np, weights=weights_np)), rms


def main():
    if len(sys.argv) < 2:
        print(__doc__.strip())
        return 2
    rate, stereo = read_wav(sys.argv[1])
    lo = int(sys.argv[2]) if len(sys.argv) > 2 else 9
    hi = int(sys.argv[3]) if len(sys.argv) > 3 else 127
    bad = []
    silent = []
    print("note  name   cents   rms")
    for note in range(lo, hi + 1):
        result = measure(rate, stereo, note)
        if result is None:
            silent.append(note)
            print("%3d  %-4s    --      --" % (note, note_name(note)))
            continue
        cents, rms = result
        if cents is None:
            silent.append(note)
            print("%3d  %-4s    --   %.5f" % (note, note_name(note), rms))
            continue
        ok = abs(cents) <= 20.0
        if not ok:
            bad.append((note, cents))
        print("%3d  %-4s  %+6.2f  %.5f%s" % (note, note_name(note), cents, rms, "" if ok else "  FAIL"))
    measured = [n for n in range(lo, hi + 1) if n not in silent]
    worst = sorted(bad, key=lambda x: -abs(x[1]))[:12]
    print("measured %d/%d; within +/-20 cents: %d; outside: %d" %
          (len(measured), hi - lo + 1, len(measured) - len(bad), len(bad)))
    print("silent:", ",".join(str(n) for n in silent) if silent else "none")
    print("worst:", ", ".join("%s(%d) %+.2f" % (note_name(n), n, c) for n, c in worst) if worst else "none")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
