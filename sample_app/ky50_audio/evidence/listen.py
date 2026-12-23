"""Recreate the KY50 listening comparisons from the original prompt."""
from pathlib import Path
import subprocess
import sys
import wave

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from design_clear import coefficients

source = Path("build/runtime/custom.wav")
out = Path("build/listen")
out.mkdir(exist_ok=True)
with wave.open(str(source)) as f:
    assert (f.getframerate(), f.getnchannels(), f.getsampwidth()) == (24000, 1, 2)
    mono = np.frombuffer(f.readframes(f.getnframes()), "<i2").astype(float)


def render(gain=100, clear=False):
    args = ["build/host_play", "--stdout"]
    if clear:
        args.append("--clear")
    data = subprocess.check_output([*args, source, str(gain)])
    return np.frombuffer(data, "<i2")[::2].astype(float)


def save(name, samples):
    with wave.open(str(out / (name + ".wav")), "wb") as f:
        f.setparams((1, 2, 48000, 0, "NONE", ""))
        f.writeframes(np.rint(samples).astype("<i2").tobytes())
    print("%s peak %.0f rms %.1f" % (name, max(abs(samples)), np.mean(samples**2)**.5))


def tone(hz, seconds=1.5, peak=2800):
    t = np.arange(round(seconds * 48000)) / 48000
    fade = np.clip(np.minimum(t, seconds - t) * 40, 0, 1)
    return np.rint(peak * np.sin(2 * np.pi * hz * t) * fade)


def candidate(taps):
    x = np.zeros(len(mono) * 2)
    x[::2] = mono
    y = np.convolve(x, taps)[256:256 + len(x)]
    blocks = np.pad(y, (0, -len(y) % 120)).reshape(-1, 120)
    peaks = np.pad(np.max(abs(blocks), axis=1), (5, 5))
    local = np.maximum.reduce([peaks[i:i + len(blocks)] for i in range(11)])
    gain = np.minimum(1, 10200 / np.maximum(np.repeat(local, 120)[:len(y)], 1))
    smooth = np.convolve(np.pad(gain, (240, 240), "edge"), np.ones(481) / 481, "valid")
    return y * smooth


gap = np.zeros(96000)
save("diagnose", np.concatenate([np.zeros(14400), tone(400), np.zeros(144000),
                                 tone(1000), gap, render(), gap]))
hz = [0, 120, 230, 380, 600, 980, 1400, 2200, 3200, 4500, 5600, 7000, 8000, 10000, 24000]
levels = [0, 0, .29, .62, .75, .96, 1.04, 1.22, 1.31, 1.02, .84, .50, .08, 0, 0]
response = np.interp(np.fft.rfftfreq(8192, 1 / 48000), hz, levels)
a = render(65)
b = candidate(2 * np.roll(np.fft.irfft(response), 256)[:513] * np.blackman(513))
c = candidate(coefficients())
save("ABC", np.concatenate([a, gap, b, gap, c]))
quiet = render(100, True)
loud = render(180, True)
save("clear-100", quiet)
save("clear-180", loud)
print("C vs clear-100 max sample delta", max(abs(np.rint(c) - quiet)))
# Attenuate only after the limiter. Y and Z have exactly the same envelope
# apart from rounding, X and Y have almost identical overall digital RMS.
matched = np.rint(loud * .70)
save("XYZ", np.concatenate([quiet, gap, matched, gap, loud]))
print("Y peak %.0f rms %.1f" % (max(abs(matched)), np.mean(matched**2)**.5))
# Fixed level and long plateaus for hardware measurements. Never auto-play.
save("bench", np.concatenate([gap, tone(400, 16, 4096), gap, tone(1000, 16, 4096), gap]))
