"""Check the dry Piano/ePiano render from wasmtest-pitch.json.

The test plays MIDI 48, 60 and 72 with fine/random/stretch neutralised.  For
each note we search +/- one octave around equal temperament with a Goertzel
filter and print the closest pitch centre.  A correctly tuned engine reports
0 cents for every note.

Usage: python tools/check_pitch.py sdk/build/mda-vibe-pitch/audio.wav
"""

import math
import struct
import sys

NOTES = [
    ("GRAND   48", 0.32, 0.82, 130.81278265),
    ("GRAND   60", 1.62, 2.12, 261.62556530),
    ("GRAND   72", 2.92, 3.42, 523.25113060),
    ("E.PIANO 48", 4.52, 5.02, 130.81278265),
    ("E.PIANO 60", 5.82, 6.32, 261.62556530),
    ("E.PIANO 72", 7.12, 7.62, 523.25113060),
]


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
    count = len(payload) // 8
    values = struct.unpack_from("<%df" % (count * 2), payload)
    return rate, values[0::2], values[1::2]


def goertzel(samples, rate, freq):
    w = 2.0 * math.pi * freq / rate
    coeff = 2.0 * math.cos(w)
    s1 = s2 = 0.0
    for i, x in enumerate(samples):
        window = 0.5 - 0.5 * math.cos(2.0 * math.pi * i / (len(samples) - 1))
        s0 = x * window + coeff * s1 - s2
        s2, s1 = s1, s0
    return math.sqrt(max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2))


def analyse(samples, rate, f0):
    # Rank by the whole harmonic series, not the loudest single partial: the
    # ROMs often have a stronger second harmonic than fundamental (e.g. C4 in
    # the grand and C3 in the ePiano).
    weights = (1.0, 0.6, 0.3, 0.15)
    best = (0.0, 0.0, 0.0)
    for cents in range(-1200, 1201, 10):
        freq = f0 * 2.0 ** (cents / 1200.0)
        mags = [goertzel(samples, rate, freq * h) for h in (1, 2, 3, 4)]
        score = sum(w * m for w, m in zip(weights, mags))
        if score > best[0]:
            best = (score, cents, mags[0])
    return best[1], best[2]


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2
    rate, left, right = read_float_wav(sys.argv[1])
    failures = 0
    for name, start, end, f0 in NOTES:
        a, b = int(start * rate), int(end * rate)
        a, b = max(0, a), min(len(left), b)
        window_l, window_r = left[a:b], right[a:b]
        channel = window_l if sum(x * x for x in window_l) >= sum(x * x for x in window_r) else window_r
        cents, mag = analyse(channel, rate, f0)
        ok = abs(cents) <= 20 and mag > 1.0e-4
        failures += 0 if ok else 1
        print("%-10s %+5d cents  %.1f Hz  mag %.4f  %s" %
              (name, cents, f0 * 2.0 ** (cents / 1200.0), mag, "PASS" if ok else "FAIL"))
    print("%d/%d notes in tune" % (len(NOTES) - failures, len(NOTES)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
