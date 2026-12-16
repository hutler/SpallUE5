"""Recreate the demo's mono WAV files with Python 3. No recorded samples are used."""
import math
import random
import struct
import wave
from pathlib import Path

RATE = 44100
OUT = Path(__file__).resolve().parents[1] / "RawAssets" / "Sounds"
# Resonant modes (Hz), decay time, noise mix, number of secondary contacts.
PROFILES = {
    "Drywall_Hit": ((135, 282, 810), 0.045, 0.85, 6),
    "Drywall_Blast": ((64, 112, 220), 0.14, 0.76, 24),
    "Debris_Fall": ((230, 711, 1380), 0.045, 0.54, 35),
    "Glass_Hole": ((1270, 2370, 4110), 0.095, 0.30, 5),
    "Glass_Shatter": ((910, 1800, 3150, 5620), 0.12, 0.36, 44),
    "Metal_Hit": ((451, 1074, 1950, 3760), 0.16, 0.22, 1),
    "Wood_Hit": ((184, 364, 890), 0.064, 0.46, 3),
    "Wood_Stud_Break": ((153, 276, 1190), 0.05, 0.73, 14),
}


def synthesize(name, modes, decay, noise, count):
    rng = random.Random(name)
    spread = min(1.05, count * 0.024)
    samples = [0.0] * int(RATE * (spread + 6 * decay))
    for k in range(count + 1):
        offset = int(RATE * spread * rng.random() ** 1.6) if k else 0
        gain = rng.uniform(0.15, 0.55) * math.exp(-offset / RATE) if k else 1.0
        pitch = rng.uniform(0.7, 1.8) if k else rng.uniform(0.93, 1.07)
        tau = decay * (rng.uniform(0.22, 0.85) if k else 1.0)
        phases = [2 * math.pi * f * pitch / RATE for f in modes]
        low = 0.0
        for i in range(int(6 * RATE * tau)):
            t = i / RATE
            low += (rng.uniform(-1, 1) - low) * (0.86 if modes[0] > 400 else 0.33)
            body = sum(math.sin(i * w) / (j + 1) for j, w in enumerate(phases))
            tone = (1 - noise) * body + noise * low * (1 + 2 * math.exp(-t / 0.008))
            samples[offset + i] += gain * min(1, i / 12) * math.exp(-t / tau) * tone
    scale = 24000 / max(map(abs, samples))
    with wave.open(str(OUT / (name + ".wav")), "wb") as file:
        file.setparams((1, 2, RATE, 0, "NONE", "NONE"))
        file.writeframes(struct.pack(f"<{len(samples)}h", *(round(x * scale) for x in samples)))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for base, profile in PROFILES.items():
        variants = ("_1", "_2") if base.endswith(("Hit", "Hole", "Shatter")) else ("",)
        for suffix in variants:
            synthesize(base + suffix, *profile)
