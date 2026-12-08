"""Which step makes late frames late? Usage: late.py file.csv"""
import sys
import numpy as np
a = np.loadtxt(sys.argv[1], delimiter=",", skiprows=1)
gap = a[:, 2] - a[:, 1]
i = np.where(gap > np.median(gap) + 1)[0]
print("late:", len(i), "of", len(a), "| frames", i[:20])
print("gap, wait overshoot, second present (ms)")
print(np.round(np.c_[gap, a[:, 3], a[:, 4]][i][:12], 2))
