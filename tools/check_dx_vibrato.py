"""Check that DX vibrato stays in the mda DX10 range.

wasmtest-dx-vibrato.json plays the same isolated DX voice twice: once with
dx_vibrato = 0 and once with dx_vibrato = 1.  The original mda DX10 maps that
parameter through 0.001f * value * value, so even at 1 it only adds 0.001
cycles per LFO tick (about 0.5 Hz at 48 kHz / 100 samples).  Passing the raw
0..1 value to the carrier as the old port did drives the oscillator into a
near-Nyquist buzz instead of a slow wobble.

The script estimates the zero-crossing rate of both sustained notes and fails
if the vibrato note leaves the same pitch region as the reference note.

Usage: python tools/check_dx_vibrato.py sdk/build/mda-vibe-dx-vibrato/audio.wav
"""

import struct
import sys

import numpy as np

BASE = (0.30, 1.10)
WOBBLE = (1.50, 2.30)
WINDOW = 0.02
TOLERANCE = 0.25


def read_float_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos, fmt, payload = 12, None, None
    while pos + 8 <= len(data):
        chunk_id = data[pos:pos + 4]
        length = struct.unpack_from("<I", data, pos + 4)[0]
        body = pos + 8
        if chunk_id == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", data, body)
        elif chunk_id == b"data":
            payload = data[body:body + length]
        pos = body + length + (length & 1)
    if not fmt or payload is None:
        raise ValueError("WAV has no fmt/data chunk")
    tag, channels, rate, _byte_rate, _align, bits = fmt
    if tag != 3 or bits != 32 or channels != 2:
        raise ValueError("expected 32-bit float stereo WAV")
    values = np.frombuffer(payload, dtype="<f4").reshape(-1, 2)
    return rate, values[:, 0], values[:, 1]


def crossing_rate(samples, rate):
    """Median zero-crossing frequency over short windows of the waveform."""
    width = int(WINDOW * rate)
    rates = []
    for start in range(0, len(samples) - width, width):
        window = samples[start:start + width]
        crossings = np.count_nonzero(np.diff(np.sign(window)) != 0)
        rates.append(crossings * 0.5 / WINDOW)
    if not rates:
        raise ValueError("WAV is too short for the DX vibrato windows")
    return float(np.median(rates))


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2
    rate, left, _right = read_float_wav(sys.argv[1])
    base = crossing_rate(left[int(BASE[0] * rate):int(BASE[1] * rate)], rate)
    wobble = crossing_rate(left[int(WOBBLE[0] * rate):int(WOBBLE[1] * rate)], rate)
    deviation = abs(wobble - base) / max(base, 1.0)
    print("dx vibrato: base %.1f Hz, max %.1f Hz, deviation %.3f, limit %.3f"
          % (base, wobble, deviation, TOLERANCE))
    return 0 if deviation <= TOLERANCE else 1


if __name__ == "__main__":
    sys.exit(main())
