#!/usr/bin/env python3
"""Genera data/sounds/rhinochat-message.wav, el sonido de mensaje nuevo.

Dos notas cortas tipo marimba (mi y la, una cuarta arriba), sintetizadas
acá mismo: no hay grabaciones de terceros. El sonido es parte de RhinoChat
y va con la misma licencia que el logo: CC BY-SA 4.0.

    python3 tools/gen-sound.py
"""
import math, struct, wave, os

RATE = 22050
OUT = os.path.join(os.path.dirname(__file__), '..', 'data', 'sounds', 'rhinochat-message.wav')

def note(freq, start, dur, amp, buf):
    n0 = int(start * RATE)
    for i in range(int(dur * RATE)):
        t = i / RATE
        # ataque de 4 ms y caída exponencial; armónicos de marimba (1, 4, 10)
        env = min(1.0, t / 0.004) * math.exp(-t * 9.0)
        s = (math.sin(2 * math.pi * freq * t)
             + 0.25 * math.exp(-t * 30) * math.sin(2 * math.pi * freq * 4 * t)
             + 0.08 * math.exp(-t * 60) * math.sin(2 * math.pi * freq * 10 * t))
        if n0 + i < len(buf):
            buf[n0 + i] += amp * env * s

total = 0.55
buf = [0.0] * int(total * RATE)
note(659.25, 0.00, 0.45, 0.42, buf)   # mi 5
note(880.00, 0.11, 0.44, 0.42, buf)   # la 5
# fundido final para que no haga clic
fade = int(0.03 * RATE)
for i in range(fade):
    buf[-1 - i] *= i / fade
peak = max(abs(x) for x in buf)
with wave.open(OUT, 'wb') as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(b''.join(struct.pack('<h', int(32767 * 0.8 * x / peak)) for x in buf))
print(OUT)
