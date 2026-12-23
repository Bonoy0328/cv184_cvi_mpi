"""Exercise the same RIFF parser and resampler as the ARM player, without hardware."""
import array
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

import numpy as np


def render(path):
    return subprocess.check_output(["build/host_play", "--stdout", path])


source = Path(sys.argv[1])
with wave.open(str(source)) as f:
    assert f.getnchannels() == 1 and f.getsampwidth() == 2
    mono = array.array("h", f.readframes(f.getnframes()))
    ratio = 48000 // f.getframerate()
out = array.array("h", render(source))
assert len(out) == len(mono) * ratio * 2
assert out[::2] == out[1::2] and out[::2*ratio] == mono
for i, x in enumerate(mono):
    y = mono[min(i + 1, len(mono)-1)]
    for j in range(1, ratio):
        assert out[2*(ratio*i + j)] == x + int((y-x)*j/ratio)
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "test.wav"
    original = source.read_bytes()
    extra = b"JUNK" + struct.pack("<I", 3) + b"abc\0"
    padded = b"RIFF" + struct.pack("<I", len(original)+len(extra)-8) + b"WAVE" + extra + original[12:]
    path.write_bytes(padded)
    assert render(path) == out.tobytes()
    for data in (b"", original[:-1], original[:12], padded[:16] + b"\xff"*4 + padded[20:],
                 original.replace(b"fmt ", b"JUNK", 1)):
        path.write_bytes(data)
        p = subprocess.run(["build/host_play", "--stdout", path], capture_output=True)
        assert p.returncode == 1 and not p.stdout
    for rate, channels in [(16000, 1), (48000, 1), (44100, 1), (24000, 2)]:
        with wave.open(str(path), "wb") as f:
            f.setparams((channels, 2, rate, 0, "NONE", ""))
            f.writeframes(struct.pack("<hh", -32768, 32767))
        if channels == 1 and rate != 44100:
            assert len(render(path)) == 8 * (48000 // rate)
        else:
            assert subprocess.run(["build/host_play", "--stdout", path], capture_output=True).returncode == 1
print("WAV conversion, padding, rate and invalid-input checks passed")
boost = array.array("h", subprocess.check_output(["build/host_play", "--stdout", source, "180"]))
gain = min(180, max(100, 3276700 // max(1, max(map(abs, out)))))
assert list(boost) == [int(s * gain / 100) for s in out]
print("Gain and sample peak check passed")
if ratio == 2:
    voice = array.array("h", subprocess.check_output(["build/host_play", "--stdout", "--speech", source, "180"]))
    assert len(voice) == len(out) and voice[::2] == voice[1::2]
    assert max(map(abs, voice)) <= 32767
    print("Speech mode frame, channel and peak checks passed")


DEFAULT_CLEAR_GAIN = 200
CLEAR_PEAK = 32767


def check_clear(path, x, gain=100, rate=24000):
    with wave.open(str(path), "wb") as f:
        f.setparams((1, 2, rate, 0, "NONE", ""))
        f.writeframes(np.asarray(x, dtype="<i2").tobytes())
    result = subprocess.run(["build/host_play", "--stdout", "--clear", path, str(gain)],
                            capture_output=True)
    if rate != 24000 or not 1 <= gain <= 200:
        assert result.returncode != 0 and not result.stdout
        return
    result.check_returncode()
    pcm = np.frombuffer(result.stdout, dtype="<i2").astype(float)
    assert len(pcm) == len(x) * 4 and np.array_equal(pcm[::2], pcm[1::2])
    assert np.max(abs(pcm)) <= CLEAR_PEAK
    return pcm[::2]


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'chunks.wav'
    rng = np.random.default_rng(50)
    for n in (1, 719, 720, 2399, 2400, 3119, 3120, 3121, 5520, 13800, 61799, 61800):
        x = rng.integers(-32768, 32768, n, dtype='<i2')
        x[n//3:n//2] //= 16
        full_level = check_clear(path, x, DEFAULT_CLEAR_GAIN)
        for level in ('1', '4', '8'):
            base = ['build/host_play', '--stdout', '--clear', '--level', level]
            ref = subprocess.run(base + [path], capture_output=True, check=True).stdout
            actual = subprocess.run(base + ['--stream', '0'], input=x.tobytes(),
                                    capture_output=True, check=True).stdout
            assert actual == ref, (n, level)
            assert np.array_equal(np.frombuffer(ref, dtype='<i2')[::2],
                                  np.trunc(full_level * int(level) / 8)), (n, level)
    for bad in (b'', b'x', b'abc'):
        assert subprocess.run(base + ['--stream', '0'], input=bad, capture_output=True).returncode
print("Stream and complete-file PCM identical across FIR/limiter boundaries")


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "clear.wav"
    for n in (1, 2, 59, 60, 61, 119, 120, 121, 257, 2047):
        assert not check_clear(path, np.zeros(n)).any()
        check_clear(path, np.resize([32767, -32768, 0, 32767, 0, 0, -32768], n), 200)
    for rate in (16000, 48000):
        check_clear(path, [1], rate=rate)
    for gain in (0, 201):
        check_clear(path, [1], gain)

    # Low tones are attenuated, consonants retained, high hiss suppressed.
    t = np.arange(12000) / 24000
    quiet = np.rint(2000 * np.sin(2 * np.pi * 1000 * t))
    unity = check_clear(path, quiet, 100)
    boosted = check_clear(path, quiet, DEFAULT_CLEAR_GAIN)
    assert np.array_equal(boosted, 2 * unity)
    for hz, lo, hi in [(200, .11, .15), (1000, .97, 1.03), (2100, 1.20, 1.27),
                       (4800, .28, .34), (7000, 0, .004)]:
        y = check_clear(path, np.rint(2000 * np.sin(2 * np.pi * hz * t)))
        assert lo <= np.sqrt(2 * np.mean(y[480:-480] ** 2)) / 2000 <= hi
    impulse = np.zeros(1201)
    impulse[600] = 8192
    y = check_clear(path, impulse)
    assert abs(y).argmax() == 1200 and np.array_equal(y[:-1], y[-2::-1]) and y[-1] == 0
    loud = np.rint(28000 * np.sin(2 * np.pi * 1000 * t))
    y = check_clear(path, loud, 180)[960:-960]
    assert max(abs(y)) >= CLEAR_PEAK - 2
    # A peak limiter should reduce the gain of a hot sine without flat tops.
    assert np.corrcoef(y, np.sin(2 * np.pi * 1000 * np.arange(len(y)) / 48000))[0, 1] > .99999
print("Clear mode timing, passband, stopband, peak and boundary checks passed")

if ratio == 2:
    cmd = ["build/host_play", "--stdout", "--clear"]
    reference = np.frombuffer(subprocess.check_output(cmd + [source]), dtype="<i2").astype(float)
    for level in range(1, 9):
        result = subprocess.check_output(cmd + ["--level", str(level), source])
        assert np.array_equal(np.frombuffer(result, dtype="<i2"), np.trunc(reference * level / 8))
    for invalid in ("0", "9", "11", "-1", "", "2a"):
        result = subprocess.run(cmd + ["--level", invalid, source], capture_output=True)
        assert result.returncode == 2 and not result.stdout
    print("All eight levels match the post-limiter PCM, invalid levels rejected")
