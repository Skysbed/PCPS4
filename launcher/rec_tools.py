import subprocess, numpy as np, os
SR = 48000; HERE = os.path.dirname(os.path.abspath(__file__))
def load(i):
    f = [x for x in os.listdir(os.path.join(HERE, "recordings")) if x.startswith(str(i) + "_")][0]
    r = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(HERE, "recordings", f), "-f", "f32le", "-ac", "2", "-ar", str(SR), "-"], capture_output=True, check=True).stdout
    return np.frombuffer(r, np.float32).reshape(-1, 2).astype(np.float64)
def onsets(x, thr=10, gap=.06):
    m = np.abs(x).max(1); h = 240; n = len(m) // h
    e = 20 * np.log10(np.sqrt((m[: n * h].reshape(n, h) ** 2).mean(1)) + 1e-7)
    out = []; last = -1e9
    for i in range(3, n):
        if e[i] - np.min(e[max(0, i - 6):i]) > thr and e[i] > -55 and (i - last) * h / SR > gap:
            j = i + int(np.argmax(e[i:i + 4])); out.append(i); last = i
    return [o * h / SR for o in out], e
def centroid(s):
    f = np.abs(np.fft.rfft(s * np.hanning(len(s)))); k = np.fft.rfftfreq(len(s), 1 / SR); return float((f * k).sum() / (f.sum() + 1e-9))
def pitch(s):
    f = np.abs(np.fft.rfft(s * np.hanning(len(s)), 1 << 16)); k = np.fft.rfftfreq(1 << 16, 1 / SR); f[k < 60] = 0; i = int(np.argmax(f)); return float(k[i])
