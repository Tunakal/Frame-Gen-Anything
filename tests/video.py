"""Per-frame change of a screen recording. Usage: video.py file.mp4 out.npz [x0 y0 x1 y1 (0..1)]"""
import sys
import av
import numpy as np
c = av.open(sys.argv[1]); s = c.streams.video[0]; s.thread_type = "AUTO"
print(s.codec_context.name, s.width, s.height, "avg fps", float(s.average_rate), "duration", float(s.duration * s.time_base), "start", c.metadata)
t, g = [], []
for f in c.decode(s):
    t.append(float(f.pts * s.time_base))
    g.append(f.reformat(width=480, height=300, format="gray").to_ndarray()[:, :480].copy())
g = np.array(g)
d = np.abs(np.diff(g.astype(np.int16), axis=0)).mean((1, 2))
np.savez(sys.argv[2], t=np.array(t), d=d)
t = np.array(t)
print(len(t), "frames; pts step ms: median %.2f min %.2f max %.2f" % tuple(1000 * f(np.diff(t)) for f in (np.median, np.min, np.max)))
for k in range(int(t[-1]) + 1):
    m = (t[1:] >= k) & (t[1:] < k + 1)
    if m.any():
        print("%3d s: %3d frames, unchanged %3d, mean change %.2f" % (k, m.sum(), (d[m] < 0.15).sum(), d[m].mean()))
