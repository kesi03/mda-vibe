"""Generate the small WAV fixtures used by the vocoder / talkbox wasmtests.

These files are test signals only; the firmware never loads media at runtime.
Run from the repository root:  python tools/make_test_inputs.py
"""

import math
import os
import struct
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "firmware", "mda-vibe")
SR = 48000
SECONDS = 8.0


def synthesize(pitch, shift):
    n = int(SR * SECONDS)
    samples = []
    for i in range(n):
        t = i / SR
        vowel = 0.5 + 0.5 * math.sin(2 * math.pi * 3.1 * t + shift)
        f1 = 520.0 + 320.0 * vowel + shift * 40.0
        f2 = 1050.0 + 620.0 * (1.0 - vowel) + shift * 80.0
        f3 = 2450.0 + 250.0 * vowel
        value = 0.0
        for h in range(1, 31):
            f = h * pitch
            amp = (
                0.9 * math.exp(-((f - f1) / 190.0) ** 2)
                + 0.65 * math.exp(-((f - f2) / 230.0) ** 2)
                + 0.35 * math.exp(-((f - f3) / 420.0) ** 2)
                + 0.018 / h
            )
            value += amp * math.sin(2 * math.pi * f * t + 0.17 * h + shift)
        syllable = max(0.0, math.sin(2 * math.pi * 2.6 * t + shift)) ** 2
        samples.append(value * (0.14 + 0.86 * syllable))

    peak = max(abs(v) for v in samples) or 1.0
    gain = 0.72 / peak
    return b"".join(struct.pack("<h", int(max(-1.0, min(1.0, v * gain)) * 32767)) for v in samples)


def write(name, pitch, shift):
    path = os.path.join(OUT, name)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(synthesize(pitch, shift))
    print("%s: %.1f s, %d Hz" % (name, SECONDS, SR))


def main():
    write("wasmtest-mod-in1.wav", 112.0, 0.0)
    write("wasmtest-mod-in2.wav", 164.0, 1.7)


if __name__ == "__main__":
    main()
