"""Read the F10 marker from a recording: which displayed frames are generated (G) or real (R). Usage: marker.py file x1 y1 x2 y2"""
import sys
import av
import numpy as np
x1, y1, x2, y2 = map(int, sys.argv[2:6])
c = av.open(sys.argv[1]); s = c.streams.video[0]; s.thread_type = "AUTO"
q, t, prev, same = "", [], None, []
for f in c.decode(s):
    a = f.to_ndarray(format="gray")
    l, r = a[y1-4:y1+4, x1-4:x1+4].mean(), a[y2-4:y2+4, x2-4:x2+4].mean()
    q += "G" if l > 220 and r < 40 else "R" if r > 220 and l < 40 else "."
    t.append(float(f.pts * s.time_base))
np.save("run/vid/q.npy", np.array(list(q)))
for k in range(int(t[-1]) + 1):
    p = "".join(q[i] for i in range(len(q)) if k <= t[i] < k + 1)
    if "G" in p:
        runs = [len(x) for x in p.replace(".", "").replace("GR", "G R").replace("RG", "R G").split()]
        print(f"{k:3d}s G {p.count('G'):3d} R {p.count('R'):3d} | runs of 1: {runs.count(1)}, 2: {runs.count(2)}, 3+: {sum(r > 2 for r in runs)} | alternations {len(runs)}")
