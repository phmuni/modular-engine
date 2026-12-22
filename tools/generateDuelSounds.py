#!/usr/bin/env python3
"""Makes the sounds of the duel (examples/assets/games/duel/sounds): a swing, a hit, a blow on a shield, a guard
that breaks, a slam on the ground and a roar. Synthesized here, so they are original. Standard library only.

  python3 tools/generateDuelSounds.py
"""
import array
import math
import os
import random
import wave

RATE = 44100
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "examples", "assets", "games", "duel", "sounds")


def noise(seconds, cutoff):
    """White noise through a one-pole low-pass whose cutoff (Hz) follows cutoff(share of the sound)."""
    count, low, out = int(seconds * RATE), 0.0, []
    for i in range(count):
        low += (random.uniform(-1, 1) - low) * min(1.0, 2 * math.pi * cutoff(i / count) / RATE)
        out.append(low)
    return out


def ring(seconds, partials, decay):
    """A struck piece of metal: partials (Hz, level), the higher ones dying sooner."""
    return [sum(level * math.sin(2 * math.pi * hz * i / RATE) * math.exp(-i / RATE * decay * (1 + hz / 3000))
                for hz, level in partials) for i in range(int(seconds * RATE))]


def shaped(samples, envelope):
    return [s * envelope(i / RATE) for i, s in enumerate(samples)]


def mix(*tracks):
    return [sum(t[i] for t in tracks if i < len(t)) for i in range(max(map(len, tracks)))]


def write(name, samples, level):
    peak = max(map(abs, samples))
    data = array.array("h", (int(32767 * level * s / peak) for s in samples))
    with wave.open(os.path.join(OUT, name + ".wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(data.tobytes())


def main():
    random.seed(3)
    os.makedirs(OUT, exist_ok=True)
    write("swing", shaped(noise(0.28, lambda t: 500 + 2500 * math.sin(math.pi * t)), lambda t: math.sin(math.pi * t / 0.28) ** 2), 0.5)
    thud = shaped([math.sin(2 * math.pi * (55 * t + 6 * (1 - math.exp(-t * 30)))) for t in (i / RATE for i in range(RATE // 4))],
                  lambda t: math.exp(-t * 22))
    write("hit", mix(thud, shaped(noise(0.2, lambda t: 2200 * (1 - t) + 200), lambda t: 1.6 * math.exp(-t * 30))), 0.8)
    clang = [(523, 1), (1187, .8), (1893, .6), (2741, .5), (3967, .3)]
    write("block", mix(ring(0.6, clang, 9), shaped(noise(0.08, lambda t: 6000), lambda t: 2 * math.exp(-t * 60))), 0.7)
    low = [(197, 1), (431, .9), (887, .7), (1613, .5), (2503, .3)]
    write("guard_break", mix(ring(1.0, low, 5), thud, shaped(noise(0.3, lambda t: 5000 * (1 - t) + 300), lambda t: 2 * math.exp(-t * 14))), 0.9)
    boom = shaped([math.sin(2 * math.pi * (34 * t + 5 * (1 - math.exp(-t * 18)))) for t in (i / RATE for i in range(RATE))], lambda t: math.exp(-t * 6))
    write("slam", mix(boom, shaped(noise(0.7, lambda t: 1800 * (1 - t) + 120), lambda t: 1.8 * math.exp(-t * 9))), 0.95)
    growl = [math.copysign(abs(math.sin(math.pi * (62 + 14 * math.sin(2 * math.pi * t / 1.4)) * t)) ** 0.5, math.sin(2 * math.pi * 31 * t))
             * (0.7 + 0.3 * math.sin(2 * math.pi * 23 * t)) for t in (i / RATE for i in range(int(1.4 * RATE)))]
    write("roar", shaped(mix(growl, noise(1.4, lambda t: 900)), lambda t: math.sin(math.pi * min(t / 1.4, 1)) ** 0.7), 0.85)


if __name__ == "__main__":
    main()
