"""Check the JX10 / vocoder / talkbox / input-fallback wasmtest renders.

Usage: python tools/check_new_fx.py [build-dir]

The four renders are made by:

  wasmtest-jx10.json
  wasmtest-vocoder.json
  wasmtest-talkbox.json
  wasmtest-input-fallback.json

The checks are deliberately musical rather than byte-exact: the release tails of
earlier notes overlap the next passage, so identical dry settings have the same
level and spectrum but not the same samples.  Every window is taken well inside
a sustained note.  The vocoder and talkbox must be audible, must change the
spectrum of the carrier and must return to the dry level when their mix is set
back to zero.  The fallback render has no audio inputs at all and must still be
audible, which is the point of the instrument-output fallback.
"""

import os
import sys

import numpy as np

from check_dx_vibrato import read_float_wav

RENDERS = {
    "jx10": ("mda-vibe-jx10", [(0.10, 1.35), (1.60, 2.85), (3.20, 4.45),
                                (4.80, 6.05), (6.40, 7.65)]),
    "vocoder": ("mda-vibe-vocoder", [(0.10, 1.35), (1.60, 2.85), (3.20, 4.45),
                                      (4.80, 6.05), (6.40, 7.65)]),
    "talkbox": ("mda-vibe-talkbox", [(0.10, 1.35), (1.60, 2.85), (3.20, 4.45),
                                      (4.80, 6.05), (6.40, 7.65)]),
    "fallback": ("mda-vibe-fallback", [(0.10, 1.35), (1.60, 2.85),
                                        (3.20, 4.45), (4.80, 6.05)]),
}


def features(x, sr):
    x = np.asarray(x, dtype=np.float64)
    rms = float(np.sqrt(np.mean(x * x)))
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    zcr = float(np.mean(np.diff(np.signbit(x)) != 0) * sr * 0.5)
    n = 1 << 17
    spectrum = np.abs(np.fft.rfft(x * np.hanning(len(x)), n=n))
    freqs = np.fft.rfftfreq(n, 1.0 / sr)
    total = float(np.sum(spectrum)) + 1.0e-20
    centroid = float(np.sum(freqs * spectrum) / total)
    low = np.sqrt(np.mean(spectrum[(freqs >= 100) & (freqs < 1000)] ** 2))
    high = np.sqrt(np.mean(spectrum[(freqs >= 2500) & (freqs < 9000)] ** 2))
    return {"rms": rms, "peak": peak, "zcr": zcr, "centroid": centroid,
            "lohi": float(low / (high + 1.0e-20))}


def load(root, key):
    name, windows = RENDERS[key]
    path = os.path.join(root, name, "audio.wav")
    if not os.path.isfile(path):
        raise FileNotFoundError(path)
    rate, left, right = read_float_wav(path)
    if rate <= 0 or len(left) < rate:
        raise ValueError("%s: too short or invalid rate" % path)
    result = []
    for a, b in windows:
        result.append(features(left[int(a * rate):int(b * rate)], rate))
    whole = features(left, rate)
    return rate, whole, result


def check(ok, message, failures):
    print("  %s  %s" % ("PASS" if ok else "FAIL", message))
    if not ok:
        failures.append(message)


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join("sdk", "build")
    failures = []
    data = {key: load(root, key) for key in RENDERS}

    for key in RENDERS:
        rate, whole, windows = data[key]
        print("%s: %d Hz, peak %.3f" % (key, rate, whole["peak"]))
        check(whole["peak"] <= 1.5, "%s output stays in range" % key, failures)
        for i, f in enumerate(windows):
            print("  window %d  rms %.5f  zcr %7.1f  centroid %7.0f Hz  lo/hi %7.2f" %
                  (i + 1, f["rms"], f["zcr"], f["centroid"], f["lohi"]))

    jx = data["jx10"][2]
    check(min(f["rms"] for f in jx) > 0.015, "JX10 passages are audible", failures)
    check(max(f["rms"] for f in jx) / min(f["rms"] for f in jx) > 1.5,
          "JX10 programs have distinct levels", failures)
    check(max(f["zcr"] for f in jx) - min(f["zcr"] for f in jx) > 50.0,
          "JX10 programs have distinct brightness", failures)

    voc = data["vocoder"][2]
    dry, in1, in2, band8, back = voc
    check(abs(back["rms"] - dry["rms"]) <= 0.12 * dry["rms"],
          "vocoder returns to the dry level", failures)
    for name, f in (("IN 1", in1), ("IN 2", in2), ("8 band", band8)):
        check(f["rms"] > 0.012, "vocoder %s is audible" % name, failures)
        check(abs(f["rms"] - dry["rms"]) > 0.35 * dry["rms"],
              "vocoder %s changes the carrier level" % name, failures)
        check(abs(f["centroid"] - dry["centroid"]) > 300.0,
              "vocoder %s changes the carrier spectrum" % name, failures)
    check(abs(in1["centroid"] - in2["centroid"]) > 250.0 or
          abs(in1["rms"] - in2["rms"]) > 0.015,
          "IN 1 and IN 2 are different modulators", failures)

    talk = data["talkbox"][2]
    dry, wet1, wet2, mix, back = talk
    check(abs(back["rms"] - dry["rms"]) <= 0.12 * dry["rms"],
          "talkbox returns to the dry level", failures)
    for name, f in (("IN 1", wet1), ("IN 2", wet2), ("wet/dry", mix)):
        check(f["rms"] > 0.020, "talkbox %s is audible" % name, failures)
        distance = max(abs(f["centroid"] - dry["centroid"]) / dry["centroid"],
                       abs(np.log(f["lohi"] / dry["lohi"])))
        check(distance > 0.40, "talkbox %s reshapes the spectrum" % name, failures)
    check(wet2["rms"] < 0.80 * dry["rms"] and mix["rms"] < 0.80 * dry["rms"],
          "talkbox IN 2 and wet/dry differ in level from dry", failures)

    fb = data["fallback"][2]
    dry, vocoder, talkbox, both = fb
    check(min(f["rms"] for f in fb) > 0.004,
          "all no-input fallback passages are audible", failures)
    check(vocoder["rms"] > 1.5 * dry["rms"],
          "vocoder works with no audio input", failures)
    check(both["rms"] > 2.0 * dry["rms"],
          "both processors work with no audio input", failures)

    print("%s: %d checks failed" % ("FAILED" if failures else "PASSED", len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
