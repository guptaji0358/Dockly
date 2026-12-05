"""Writes Dockly's sound cues (48 kHz, 16 bit, mono) next to this file.

The cues are synthesised here, so they are the project's own work. Run it again after changing a
recipe and commit the new .wav files:  python scripts/Sounds/make_sounds.py
"""
import math
import struct
import wave
from pathlib import Path

RATE = 48000
PEAK = 10 ** (-12 / 20)  # -12 dBFS


def tone(freq, length, decay):
    """A soft mallet-like note: sine plus a quiet second partial, quick attack, exponential decay."""
    out = []
    for i in range(int(RATE * length)):
        t = i / RATE
        attack = min(1.0, t / 0.004)
        release = min(1.0, (length - t) / 0.012)  # ends at zero: no click
        env = attack * release * math.exp(-t / decay)
        out.append(env * (math.sin(2 * math.pi * freq * t) + 0.18 * math.sin(4 * math.pi * freq * t)))
    return out


def mix(notes):
    """notes: (start seconds, freq, length, decay, gain)"""
    total = max(int(RATE * start) + int(RATE * length) for start, _, length, _, _ in notes)
    out = [0.0] * total
    for start, freq, length, decay, gain in notes:
        offset = int(RATE * start)
        for i, v in enumerate(tone(freq, length, decay)):
            out[offset + i] += v * gain
    return out


# all in C major pentatonic
C4, G4, A4, C5, E5, G5, C6 = 261.63, 392.00, 440.00, 523.25, 659.25, 783.99, 1046.50

CUES = {
    "success": [(0.00, E5, 0.16, 0.070, 1.0), (0.08, G5, 0.20, 0.080, 1.0)],
    "attention": [(0.00, A4, 0.11, 0.050, 1.0), (0.13, A4, 0.14, 0.060, 0.8)],
    "error": [(0.00, G4, 0.14, 0.070, 1.0), (0.10, C4, 0.19, 0.090, 1.0)],
    "done": [(0.00, C5, 0.29, 0.110, 1.0), (0.00, C6, 0.29, 0.060, 0.25)],
    "tick": [(0.00, C6, 0.035, 0.010, 0.45)],
}


def main():
    here = Path(__file__).resolve().parent
    loudest = max(max(abs(v) for v in mix(notes)) for notes in CUES.values())
    for name, notes in CUES.items():
        samples = mix(notes)
        scale = PEAK / loudest * 32767  # one scale for all: the quiet cue stays quiet
        with wave.open(str(here / f"{name}.wav"), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(b"".join(struct.pack("<h", int(round(v * scale))) for v in samples))
        print(f"{name}.wav  {len(samples) / RATE * 1000:.0f} ms")


if __name__ == "__main__":
    main()
