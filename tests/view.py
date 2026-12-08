"""Side by side: ours, truth, error x4. Usage: view.py dir scene out.png"""
import sys
import numpy as np
from PIL import Image
d, s, o = sys.argv[1:4]
a, b = (np.asarray(Image.open(f"{d}/{s}_{k}.ppm")).astype(int) for k in ("ours", "true"))
e = np.clip(abs(a - b) * 4, 0, 255)
im = np.concatenate([np.concatenate([a, b], 1), np.concatenate([e, e * 0], 1)], 0).astype("uint8")
Image.fromarray(im).resize((im.shape[1] // 2, im.shape[0] // 2)).save(o)
