"""Compare read-only DAC DEM population statistics with the playback PCM."""
import gzip
import sys

import numpy as np

with gzip.open(sys.argv[1], "rb") as f:
    data = np.frombuffer(f.read(), dtype=[("us", "<u4"), ("sum", "<u2"), ("count", "<u2")])
samples = np.fromfile(sys.argv[2], "<i2")[1::2].astype(float)
rate = 16000
t = np.arange(0, data["us"][-1] / 1e6, 1 / rate)
observed = np.interp(t, data["us"] / 1e6, data["sum"] / data["count"]) - 4
# 24575520 Hz is the board's reported clk_aud3. See the board logs.
fs = 24575520 / 512
reference = np.interp(np.arange(0, len(samples) / fs, 1 / rate), np.arange(len(samples)) / fs, samples)
reference -= reference.mean()
n = 1 << (len(t) + len(reference)).bit_length()
corr = np.fft.irfft(np.fft.rfft(observed, n) * np.conj(np.fft.rfft(reference, n)))
index = np.argmax(abs(corr[:len(observed) - len(reference) + 1]))
print("windows", len(data), "median reads/window", np.median(data["count"]))
print("Start offset (s)", index / rate)
print("Fixed-rate correlation %.4f" % np.corrcoef(observed[index:index + len(reference)], reference)[0, 1])

# The ARM monotonic clock and audio clock are independent. Estimate a single
# linear time mapping for the whole utterance. No individual word realignment.
lags = []
for i in range(0, len(reference) - 3200, 3200):
    chunk = reference[i:i+3200]
    scores = [np.corrcoef(chunk, observed[index+i+d:index+i+d+len(chunk)])[0, 1] for d in range(-6, 7)]
    m = np.argmax(scores)
    if 0 < m < 12 and scores[m] > .8:
        a, b, c = scores[m-1:m+2]
        lags.append((i+1600, m - 6 + (a-c)/(2*(a-2*b+c))))
if len(lags) < 3:
    raise ValueError("Insufficient correlated segments to estimate clock drift")
drift, offset = np.polyfit(*zip(*lags), 1)
print("Fitted lag change %.1f ppm, offset %.2f samples, %d windows" % (drift * 1e6, offset, len(lags)))
seg = np.interp(index + offset + np.arange(len(reference)) * (1+drift), np.arange(len(observed)), observed)
print("Time-adjusted correlation %.4f" % np.corrcoef(seg, reference)[0, 1])


def band(x, limit):
    fr = np.fft.rfftfreq(len(x), 1/rate)
    return np.fft.irfft(np.fft.rfft(x) * ((fr > 100) & (fr < limit)), len(x))


for hz in (1000, 3500, 6800):
    a, b = band(reference, hz), band(seg, hz)
    print("100..%d Hz correlation %.4f" % (hz, np.corrcoef(a, b)[0, 1]))
    if hz == 3500:
        print("0.4 s segments", [round(float(np.corrcoef(a[i:i+6400], b[i:i+6400])[0, 1]), 3)
                                 for i in range(0, len(a)-3200, 6400)])
print("Diagnostic proxy only. No acoustic capture.")
