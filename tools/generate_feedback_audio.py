"""Generate quiet original interaction/UI cues and periodic travel loops.

Requires NumPy. Run without arguments to write only this script's new WAVs;
--check regenerates in memory and verifies bytes without changing assets.
--manifest-entries prints the corresponding sound-set records. The shared
primitives are imported from generate_gameplay_audio without running it.
Each filename owns a stable seed. Output is mono 44.1 kHz, 16-bit PCM.
"""

from dataclasses import dataclass
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import argparse
import json
import wave

import numpy as np

from generate_gameplay_audio import RATE, edge_window, filtered_noise, pluck


OUTPUT = Path(__file__).resolve().parents[1] / "assets/custom/audio"
SEED = "sokoban-feedback-audio-20261130-v1"


@dataclass(frozen=True)
class Cue:
    sound_set: str
    stem: str
    duration: float
    peak: float
    volume: float
    variants: int = 1
    loop: bool = False
    attack: float = 0.004
    release: float = 0.04


CUES = (
    Cue("blocked-bump", "blockedBump", 0.13, 0.28, 0.22, 2),
    Cue("hero-select", "heroSelect", 0.24, 0.30, 0.25),
    Cue("undo", "undo", 0.19, 0.28, 0.24),
    Cue("restart", "restart", 0.40, 0.32, 0.28, release=0.08),
    Cue("lock-engage", "lockEngage", 0.16, 0.30, 0.28),
    Cue("lock-release", "lockRelease", 0.18, 0.30, 0.28),
    Cue("goal-enter", "goalEnter", 0.32, 0.32, 0.28, release=0.08),
    Cue("goal-leave", "goalLeave", 0.24, 0.28, 0.25, release=0.06),
    Cue("lever-on", "leverOn", 0.19, 0.32, 0.30),
    Cue("lever-off", "leverOff", 0.19, 0.30, 0.28),
    Cue("minecart-depart", "minecartDepart", 0.30, 0.32, 0.30, release=0.06),
    Cue("minecart-arrive", "minecartArrive", 0.27, 0.34, 0.32, release=0.06),
    Cue("elevator-depart", "elevatorDepart", 0.30, 0.30, 0.28, release=0.06),
    Cue("elevator-arrive", "elevatorArrive", 0.26, 0.32, 0.30),
    Cue("minecart-gate-close", "minecartGateClose", 0.32, 0.34, 0.32, release=0.06),
    Cue("robot-reverse", "robotReverse", 0.24, 0.28, 0.25),
    Cue("bard-move", "bardMove", 0.23, 0.28, 0.20, 2, release=0.07),
    Cue("ladder-step", "ladderStep", 0.14, 0.28, 0.22, 2),
    Cue("robot-travel", "robotTravelLoop", 2.0, 0.24, 0.20, loop=True),
    Cue("ice-slide", "iceSlideLoop", 2.0, 0.22, 0.18, loop=True),
    Cue("lily-drift", "lilyDriftLoop", 4.0, 0.18, 0.18, loop=True),
    Cue("ui-navigate", "uiNavigate", 0.075, 0.24, 0.17, 2, release=0.025),
    Cue("ui-confirm", "uiConfirm", 0.18, 0.28, 0.22),
    Cue("ui-back", "uiBack", 0.16, 0.26, 0.20),
    Cue("ui-adjust", "uiAdjust", 0.065, 0.22, 0.16, release=0.025),
    Cue("ui-error", "uiError", 0.22, 0.26, 0.22, release=0.06),
    Cue("ui-binding-accepted", "uiBindingAccepted", 0.28, 0.30, 0.24, release=0.07),
    Cue("book-open", "bookOpen", 0.30, 0.28, 0.25, release=0.07),
    Cue("book-close", "bookClose", 0.22, 0.30, 0.25),
    Cue("book-page", "bookPage", 0.20, 0.24, 0.22, release=0.06),
    Cue("world-enter", "worldEnter", 0.62, 0.34, 0.30, attack=0.015, release=0.13),
    Cue("world-return", "worldReturn", 0.46, 0.30, 0.28, attack=0.01, release=0.10),
    Cue("world-discover", "worldDiscover", 0.72, 0.36, 0.32, attack=0.01, release=0.14),
)


def latch(t, rng, frequency, variant=0):
    pitch = frequency * (1 + (variant - 0.5) * 0.035)
    body = np.sin(2 * np.pi * pitch * t) * np.exp(-t * 40)
    ring = np.sin(2 * np.pi * pitch * 2.47 * t) * np.exp(-t * 65)
    tick = filtered_noise(rng, len(t), 700, 4400) * np.exp(-t * 95)
    return 0.42 * body + 0.10 * ring + 0.10 * tick


def notes(t, frequencies, spacing=0.045, decay=0.075):
    signal = np.zeros_like(t)
    for index, frequency in enumerate(frequencies):
        signal += pluck(t, index * spacing, frequency, decay, 0.18)
    return signal


def synthesize(cue, variant, rng):
    t = np.arange(round(cue.duration * RATE)) / RATE
    kind = cue.sound_set
    if kind == "robot-travel":
        # Integer oscillations and periodic FFT noise meet at the boundary.
        phase = 2 * np.pi * 86 * t + 0.20 * np.sin(2 * np.pi * t)
        signal = 0.14 * np.sin(phase) + 0.035 * np.sin(2 * np.pi * 258 * t)
        signal *= 0.85 + 0.15 * np.cos(2 * np.pi * 4 * t)
        signal += 0.035 * filtered_noise(rng, len(t), 100, 1700)
        return signal
    if kind == "ice-slide":
        signal = 0.12 * filtered_noise(rng, len(t), 1300, 6800)
        signal *= 0.85 + 0.15 * np.cos(2 * np.pi * 0.5 * t)
        signal += 0.022 * np.sin(2 * np.pi * 630 * t) + 0.01 * np.sin(2 * np.pi * 1260 * t)
        return signal
    if kind == "lily-drift":
        phase = 2 * np.pi * 140 * t + 0.35 * np.sin(2 * np.pi * 0.5 * t)
        signal = 0.025 * np.sin(phase) + 0.08 * filtered_noise(rng, len(t), 100, 1350)
        signal *= 0.70 + 0.30 * np.cos(2 * np.pi * 0.25 * t)
        return signal
    if kind == "blocked-bump":
        signal = latch(t, rng, 112, variant)
    elif kind == "hero-select":
        signal = notes(t, (587.33, 880), decay=0.065)
    elif kind == "undo":
        signal = notes(t, (587.33, 440), spacing=0.04, decay=0.055)
    elif kind == "restart":
        signal = notes(t, (440, 293.665, 440, 587.33), spacing=0.065, decay=0.07)
    elif kind in ("lock-engage", "lock-release", "lever-on", "lever-off", "minecart-gate-close"):
        frequencies = {"lock-engage": 245, "lock-release": 360,
                       "lever-on": 210, "lever-off": 165, "minecart-gate-close": 155}
        signal = latch(t, rng, frequencies[kind])
        if kind.startswith("lever-"):
            signal += pluck(t, 0.055, 370 if kind.endswith("on") else 285, 0.025, 0.08)
        if kind == "minecart-gate-close":
            phase = 2 * np.pi * (420 * t - 210 * t**2 / cue.duration)
            signal += 0.12 * np.sin(phase) * np.exp(-t * 10)
            signal += pluck(t, 0.19, 112, 0.025, 0.14)
    elif kind in ("goal-enter", "goal-leave"):
        signal = notes(t, (587.33, 880) if kind.endswith("enter") else (880, 587.33),
                       spacing=0.055, decay=0.10)
    elif kind in ("minecart-depart", "elevator-depart", "robot-reverse"):
        base = 110 if kind == "minecart-depart" else (145 if kind == "elevator-depart" else 195)
        phase = 2 * np.pi * (base * t + 120 * t**2)
        signal = 0.15 * np.sin(phase) * np.sin(np.pi * t / cue.duration) ** 2
        signal += 0.065 * filtered_noise(rng, len(t), 250, 2500) * np.exp(-t * 9)
        signal += latch(t, rng, 150) * 0.22
    elif kind in ("minecart-arrive", "elevator-arrive"):
        signal = latch(t, rng, 100 if kind.startswith("minecart") else 175)
        signal += 0.09 * filtered_noise(rng, len(t), 400, 3300) * np.exp(-t * 17)
        signal += pluck(t, 0.10, 185 if kind.startswith("minecart") else 290, 0.035, 0.10)
    elif kind == "bard-move":
        signal = notes(t, (293.665 if variant == 0 else 440,), decay=0.055)
    elif kind == "ladder-step":
        signal = latch(t, rng, 180, variant) * 0.60
        signal += pluck(t, 0, (560 if variant == 0 else 590), 0.025, 0.10)
    elif kind.startswith("ui-"):
        ui_notes = {
            "ui-navigate": (490 if variant == 0 else 520,),
            "ui-confirm": (587.33, 880), "ui-back": (440, 293.665),
            "ui-adjust": (440,), "ui-error": (233.082, 220),
            "ui-binding-accepted": (440, 587.33, 880),
        }
        signal = notes(t, ui_notes[kind], spacing=0.035, decay=0.035)
    elif kind.startswith("book-"):
        paper = filtered_noise(rng, len(t), 650, 4300)
        center = 0.08 if kind == "book-open" else 0.06
        signal = 0.22 * paper * np.exp(-((t - center) / 0.045) ** 2)
        if kind == "book-open":
            signal += 0.10 * paper * np.exp(-((t - 0.17) / 0.04) ** 2)
        if kind == "book-close":
            signal += latch(t, rng, 155) * 0.40
    elif kind.startswith("world-"):
        frequencies = {"world-enter": (293.665, 440, 587.33),
                       "world-return": (587.33, 440, 293.665),
                       "world-discover": (587.33, 880, 1174.66)}
        signal = notes(t, frequencies[kind], spacing=0.09, decay=0.13)
        signal += 0.025 * filtered_noise(rng, len(t), 600, 2600) * np.sin(np.pi * t / cue.duration) ** 2
    else:
        raise ValueError("Unknown feedback sound set: " + kind)
    return signal


def filename(cue, variant):
    return cue.stem + (str(variant + 1) if cue.variants > 1 else "") + ".wav"


def manifest_entries():
    return [{"name": cue.sound_set,
             "files": ["custom/audio/" + filename(cue, variant) for variant in range(cue.variants)],
             "volume": cue.volume} for cue in CUES]


def encode(cue, variant, name):
    seed = int.from_bytes(sha256((SEED + name).encode()).digest()[:8], "little")
    signal = synthesize(cue, variant, np.random.default_rng(seed))
    if cue.loop:
        signal -= np.mean(signal)
    else:
        window = edge_window(len(signal), cue.attack, cue.release)
        signal -= np.sum(signal * window) / np.sum(window)
        signal *= window
    signal *= cue.peak / max(float(np.max(np.abs(signal))), 1e-9)
    pcm = np.rint(signal * 32767).astype("<i2")
    integers = pcm.astype(np.int32)
    rms = float(np.sqrt(np.mean(signal**2)))
    assert np.isfinite(signal).all() and np.max(np.abs(integers)) < 32767
    assert rms > 0.001
    if cue.loop:
        wrap = abs(int(integers[0]) - int(integers[-1]))
        adjacent = int(np.max(np.abs(np.diff(integers))))
        assert wrap <= adjacent + 2
    else:
        assert pcm[0] == 0 and pcm[-1] == 0
    output = BytesIO()
    with wave.open(output, "wb") as stream:
        stream.setnchannels(1)
        stream.setsampwidth(2)
        stream.setframerate(RATE)
        stream.writeframes(pcm.tobytes())
    data = output.getvalue()
    report = {"set": cue.sound_set, "file": name, "seconds": len(pcm) / RATE,
              "peak_dbfs": round(float(20 * np.log10(np.max(np.abs(signal)))), 2),
              "rms_dbfs": round(float(20 * np.log10(rms)), 2),
              "full_scale_samples": int(np.count_nonzero(np.abs(integers) >= 32767)),
              "first_sample": int(pcm[0]), "last_sample": int(pcm[-1]),
              "sha256": sha256(data).hexdigest()}
    if cue.loop:
        report["wrap_delta"] = wrap / 32768
        report["largest_adjacent_delta"] = adjacent / 32768
    return data, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify committed WAVs without writing")
    parser.add_argument("--manifest-entries", action="store_true", help="print sound-set entries only")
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
