"""Generate original, deterministic gameplay cues using NumPy.

Run from any directory. Only the filenames declared below are written; the
earlier movement/mechanism assets are owned by generate_mechanic_audio.py.
Use --check to verify committed PCM and its format/level/boundary checks without
writing files. Each filename has its own seed, so adding a cue does not change
existing cues. All output is mono, 44.1 kHz, signed 16-bit PCM.
"""

from dataclasses import dataclass
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import argparse
import json
import wave

import numpy as np


RATE = 44100
SEED = "sokoban-gameplay-audio-20261130-v1"
OUTPUT = Path(__file__).resolve().parents[1] / "assets/custom/audio"


@dataclass(frozen=True)
class Cue:
    sound_set: str
    stem: str
    duration: float
    peak: float
    volume: float
    variants: int = 1
    attack: float = 0.004
    release: float = 0.045


CUES = (
    Cue("turret-fire", "turretFire", 0.38, 0.42, 0.40, 2, release=0.09),
    Cue("enemy-attack", "enemyAttack", 0.26, 0.42, 0.40, 2),
    Cue("hero-death", "heroDeath", 0.76, 0.48, 0.45, attack=0.012, release=0.12),
    Cue("void-fall", "voidFall", 0.82, 0.38, 0.42, attack=0.015, release=0.16),
    Cue("unit-destroyed", "unitDestroyed", 0.30, 0.46, 0.38, 2),
    Cue("hero-landing", "heroLanding", 0.16, 0.38, 0.25, 2),
    Cue("stone-impact", "stoneImpact", 0.27, 0.48, 0.36, 2),
    Cue("metal-impact", "metalImpact", 0.32, 0.42, 0.32, 2, release=0.08),
    Cue("wood-impact", "woodImpact", 0.22, 0.42, 0.32, 2),
    Cue("ice-impact", "iceImpact", 0.32, 0.40, 0.32, 2, release=0.08),
    Cue("water-splash-light", "waterSplashLight", 0.34, 0.40, 0.32, 2, release=0.08),
    Cue("water-splash-heavy", "waterSplashHeavy", 0.56, 0.48, 0.38, 2, release=0.13),
    Cue("water-skip", "waterSkip", 0.18, 0.34, 0.28, 2),
    Cue("witch-swap", "witchSwap", 0.46, 0.42, 0.42, attack=0.012, release=0.09),
    Cue("crystal-form", "crystalForm", 0.42, 0.40, 0.34, 2, attack=0.012, release=0.09),
    Cue("crystal-release", "crystalRelease", 0.34, 0.38, 0.32, 2, attack=0.008, release=0.09),
    Cue("wardrobe-change", "wardrobeChange", 0.32, 0.34, 0.32, release=0.07),
    Cue("protection-on", "protectionOn", 0.48, 0.40, 0.34, attack=0.015, release=0.10),
    Cue("protection-off", "protectionOff", 0.34, 0.36, 0.32, attack=0.010, release=0.09),
    Cue("protection-hit", "protectionHit", 0.25, 0.42, 0.38, 2, release=0.08),
    Cue("puzzle-complete", "puzzleComplete", 1.26, 0.46, 0.42, attack=0.008, release=0.18),
    Cue("campaign-complete", "campaignComplete", 2.44, 0.50, 0.45, attack=0.015, release=0.30),
)


def filtered_noise(rng, count, low, high):
    spectrum = np.fft.rfft(rng.standard_normal(count))
    frequencies = np.fft.rfftfreq(count, 1 / RATE)
    spectrum *= np.exp(-((frequencies / high) ** 4))
    spectrum *= 1 - np.exp(-((frequencies / max(low, 1)) ** 4))
    signal = np.fft.irfft(spectrum, n=count)
    return signal / max(float(np.std(signal)), 1e-9)


def edge_window(count, attack, release):
    window = np.ones(count)
    attack_count = min(count, max(2, round(attack * RATE)))
    release_count = min(count, max(2, round(release * RATE)))
    window[:attack_count] *= np.sin(np.linspace(0, np.pi / 2, attack_count)) ** 2
    window[-release_count:] *= np.sin(np.linspace(np.pi / 2, 0, release_count)) ** 2
    return window


def pluck(t, onset, frequency, decay, amplitude=1.0):
    local = np.maximum(t - onset, 0)
    attack = np.minimum(local / 0.004, 1) ** 2
    body = np.sin(2 * np.pi * frequency * local)
    body += 0.15 * np.sin(2 * np.pi * frequency * 2.002 * local)
    return amplitude * body * attack * np.exp(-local / decay) * (t >= onset)


def impact(t, rng, frequency, weight=1.0):
    phase = 2 * np.pi * (frequency * t - frequency * 0.22 * t**2 / max(t[-1], 0.01))
    body = np.sin(phase) * np.exp(-t * 27 / weight)
    ring = np.sin(phase * 2.73) * np.exp(-t * 43)
    grit = filtered_noise(rng, len(t), 350, 5100) * np.exp(-t * 45)
    return 0.62 * body + 0.14 * ring + 0.16 * grit


def water(t, rng, heavy=False, skip=False, variant=0):
    weight = 0.65 if skip else (1.4 if heavy else 1.0)
    wash = filtered_noise(rng, len(t), 180 if heavy else 420, 4400)
    wash *= np.exp(-t * (12 if skip else (6.5 if heavy else 10)))
    body = np.sin(2 * np.pi * (95 if heavy else 180) * t) * np.exp(-t * 28)
    signal = wash * 0.32 + body * (0.30 if heavy else 0.12)
    bubble_count = 2 if skip else (6 if heavy else 4)
    for index in range(bubble_count):
        onset = 0.015 + index * 0.035 * weight + variant * 0.003
        frequency = (500 + index * 170 + variant * 43) / weight
        local = np.maximum(t - onset, 0)
        phase = 2 * np.pi * (frequency * local + frequency * local**2 * 4)
        bubble = np.sin(phase) * np.exp(-local * 48 / weight)
        bubble *= np.minimum(local / 0.003, 1) ** 2 * (t >= onset)
        signal += bubble * (0.10 if skip else 0.15)
    return signal


def synthesize(cue, variant, rng):
    t = np.arange(round(cue.duration * RATE)) / RATE
    detune = 1.0 + (variant - 0.5) * 0.035
    kind = cue.sound_set
    if kind == "turret-fire":
        breath = filtered_noise(rng, len(t), 200, 6500)
        rumble = filtered_noise(rng, len(t), 45, 850)
        signal = (0.40 * breath + 0.22 * rumble) * np.exp(-t * 4.5)
        signal += 0.10 * np.sin(2 * np.pi * 74 * detune * t) * np.exp(-t * 11)
    elif kind == "enemy-attack":
        swish = filtered_noise(rng, len(t), 550, 5200)
        signal = 0.30 * swish * np.exp(-((t - 0.045) / 0.035) ** 2)
        local = np.maximum(t - 0.065, 0)
        signal += 0.48 * np.sin(2 * np.pi * 148 * detune * local)
        signal *= np.where(t < 0.065, 1.0, np.exp(-local * 34))
    elif kind == "hero-death":
        phase = 2 * np.pi * (215 * t - 90 * t**2 / cue.duration)
        signal = 0.22 * np.sin(phase) * np.exp(-t * 4)
        signal += 0.10 * filtered_noise(rng, len(t), 300, 2300) * np.exp(-t * 8)
        for onset, frequency in ((0.0, 293.665), (0.16, 261.626), (0.31, 220.0)):
            signal += pluck(t, onset, frequency, 0.13, 0.16)
    elif kind == "void-fall":
        phase = 2 * np.pi * 720 * cue.duration / 2.5 * (1 - np.exp(-2.5 * t / cue.duration))
        signal = 0.12 * np.sin(phase) + 0.15 * filtered_noise(rng, len(t), 350, 3300)
        signal *= np.exp(-t * 3.8)
    elif kind == "unit-destroyed":
        signal = impact(t, rng, 104 * detune, 0.85)
        for onset in (0.045, 0.095, 0.155):
            local = np.maximum(t - onset, 0)
            crack = filtered_noise(rng, len(t), 650, 5800) * np.exp(-local * 72)
            signal += 0.15 * crack * np.minimum(local / 0.002, 1) * (t >= onset)
    elif kind == "hero-landing":
        signal = impact(t, rng, 132 * detune, 0.65)
    elif kind == "stone-impact":
        signal = impact(t, rng, 78 * detune, 1.35)
        signal += 0.09 * filtered_noise(rng, len(t), 180, 2400) * np.exp(-t * 15)
    elif kind == "metal-impact":
        signal = impact(t, rng, 122 * detune, 0.75) * 0.55
        for frequency, decay, amplitude in ((640, 0.075, 0.21), (1093, 0.055, 0.10), (1877, 0.035, 0.05)):
            signal += pluck(t, 0, frequency * detune, decay, amplitude)
    elif kind == "wood-impact":
        signal = impact(t, rng, 176 * detune, 0.65) * 0.65
        signal += pluck(t, 0, 410 * detune, 0.022, 0.14)
        signal += 0.12 * filtered_noise(rng, len(t), 280, 1900) * np.exp(-t * 42)
    elif kind == "ice-impact":
        signal = impact(t, rng, 215 * detune, 0.5) * 0.30
        for onset, frequency in ((0, 1160), (0.025, 1923), (0.055, 2517)):
            signal += pluck(t, onset, frequency * detune, 0.045, 0.12)
        signal += 0.09 * filtered_noise(rng, len(t), 1400, 7500) * np.exp(-t * 24)
    elif kind.startswith("water-"):
        signal = water(t, rng, kind.endswith("heavy"), kind == "water-skip", variant)
    elif kind == "witch-swap":
        phase = 2 * np.pi * (480 * t - 850 * t**2 + 1100 * t**3)
        signal = 0.20 * np.sin(phase) * np.sin(np.pi * t / cue.duration) ** 2
        signal += 0.13 * filtered_noise(rng, len(t), 700, 3800) * np.sin(np.pi * t / cue.duration) ** 2
        signal += pluck(t, 0.15, 587.33, 0.10, 0.13) + pluck(t, 0.23, 880, 0.10, 0.09)
    elif kind in ("crystal-form", "crystal-release"):
        frequencies = (587.33, 880, 1174.66) if kind == "crystal-form" else (1174.66, 880, 587.33)
        signal = np.zeros_like(t)
        for index, frequency in enumerate(frequencies):
            signal += pluck(t, index * 0.045, frequency * detune, 0.11, 0.19 / (1 + index * 0.2))
        signal += 0.035 * filtered_noise(rng, len(t), 1800, 6500) * np.exp(-t * 13)
    elif kind == "wardrobe-change":
        rustle = filtered_noise(rng, len(t), 450, 3300)
        shape = np.exp(-((t - 0.055) / 0.035) ** 2)
        shape += 0.7 * np.exp(-((t - 0.135) / 0.045) ** 2)
        signal = 0.32 * rustle * shape + pluck(t, 0.20, 260, 0.035, 0.08)
    elif kind in ("protection-on", "protection-off"):
        frequencies = (293.665, 440, 587.33) if kind == "protection-on" else (587.33, 440, 293.665)
        signal = np.zeros_like(t)
        for index, frequency in enumerate(frequencies):
            signal += pluck(t, index * 0.045, frequency, 0.14, 0.16)
        signal += 0.03 * filtered_noise(rng, len(t), 1000, 4200) * np.exp(-t * 9)
    elif kind == "protection-hit":
        signal = pluck(t, 0, 1318.51 * detune, 0.065, 0.25)
        signal += pluck(t, 0.012, 880 * detune, 0.055, 0.12)
        signal += impact(t, rng, 175, 0.5) * 0.14
    elif kind in ("puzzle-complete", "campaign-complete"):
        # Related D-major motifs identify success without a loud fanfare.
        notes = ((0, 587.33), (0.16, 659.255), (0.33, 880), (0.53, 1174.66))
        if kind == "campaign-complete":
            notes = ((0, 293.665), (0.22, 440), (0.44, 587.33),
                     (0.68, 739.989), (0.92, 880), (1.22, 1174.66))
        signal = np.zeros_like(t)
        for onset, frequency in notes:
            signal += pluck(t, onset, frequency, 0.24 if len(notes) == 4 else 0.38, 0.18)
        if kind == "campaign-complete":
            signal += pluck(t, 1.22, 587.33, 0.43, 0.10)
    else:
        raise ValueError("Unknown gameplay sound set: " + kind)
    return signal


def encode(cue, variant, filename):
    seed = int.from_bytes(sha256((SEED + filename).encode()).digest()[:8], "little")
    signal = synthesize(cue, variant, np.random.default_rng(seed))
    window = edge_window(len(signal), cue.attack, cue.release)
    # Remove DC before the final envelope; both edges remain exactly silent.
    signal -= np.sum(signal * window) / np.sum(window)
    signal *= window
    signal *= cue.peak / max(float(np.max(np.abs(signal))), 1e-9)
    pcm = np.rint(signal * 32767).astype("<i2")
    assert np.isfinite(signal).all() and np.max(np.abs(pcm.astype(np.int32))) < 32767
    assert np.sqrt(np.mean(signal**2)) > 0.001
    assert pcm[0] == 0 and pcm[-1] == 0
    output = BytesIO()
    with wave.open(output, "wb") as stream:
        stream.setnchannels(1)
        stream.setsampwidth(2)
        stream.setframerate(RATE)
        stream.writeframes(pcm.tobytes())
    data = output.getvalue()
    report = {
        "set": cue.sound_set, "file": filename, "seconds": len(pcm) / RATE,
        "peak_dbfs": round(float(20 * np.log10(np.max(np.abs(signal)))), 2),
        "rms_dbfs": round(float(20 * np.log10(np.sqrt(np.mean(signal**2)))), 2),
        "full_scale_samples": int(np.count_nonzero(np.abs(pcm.astype(np.int32)) >= 32767)),
        "first_sample": int(pcm[0]), "last_sample": int(pcm[-1]),
        "sha256": sha256(data).hexdigest(),
    }
    return data, report


def manifest_entries():
    return [{"name": cue.sound_set,
             "files": ["custom/audio/" + filename(cue, variant) for variant in range(cue.variants)],
             "volume": cue.volume} for cue in CUES]


def filename(cue, variant):
    return cue.stem + (str(variant + 1) if cue.variants > 1 else "") + ".wav"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify committed WAV bytes without writing")
    parser.add_argument("--manifest-entries", action="store_true", help="print sound-set entries without writing")
    args = parser.parse_args()
    if args.manifest_entries:
        print(json.dumps(manifest_entries(), indent=2))
        return
    if not args.check:
        OUTPUT.mkdir(parents=True, exist_ok=True)
    for cue in CUES:
        for variant in range(cue.variants):
            name = filename(cue, variant)
            data, report = encode(cue, variant, name)
            path = OUTPUT / name
            if args.check:
                if not path.is_file() or path.read_bytes() != data:
                    raise SystemExit("Generated PCM differs or is missing: " + str(path))
            else:
                path.write_bytes(data)
            print(json.dumps(report))


if __name__ == "__main__":
    main()
