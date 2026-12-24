#!/usr/bin/env python3
"""test_sound.py <out.wav>: SOUND.COM's four notes, in order and at their pitch."""
import array
import sys
import wave

w = wave.open(sys.argv[1])
a = array.array("h", w.readframes(w.getnframes()))
r = w.getframerate()
b = r // 20
runs = []
for i in range(0, len(a) - b, b):
    if max(map(abs, a[i:i + b])) > 300:
        if runs and runs[-1][1] == i:
            runs[-1][1] = i + b
        else:
            runs.append([i, i + b])


def pitch(s):
    m = sum(s) / len(s)
    s = [x - m for x in s]
    c = [sum(s[i] * s[i + k] for i in range(1500)) for k in range(300)]
    top = max(c[20:])
    k = next(k for k in range(21, 299) if c[k] > .95 * top and c[k] >= c[k - 1] and c[k] >= c[k + 1])
    return r / k


got = [pitch(a[(x + y) // 2 - 1000:(x + y) // 2 + 1000]) for x, y in runs]
ok = len(got) == 4 and all(abs(g / h - 1) < .03 for g, h in zip(got, (440, 440, 500, 1000)))
print("ok" if ok else "FAIL", "speaker, AdLib, Sound Blaster 8 and 16 bits:", " ".join("%.0f Hz" % g for g in got))
sys.exit(not ok)
