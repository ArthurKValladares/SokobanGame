"""Stage the three wall sets in an independent copy of the game, using the dev content tool."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

from bake import ASSETS

ROOT = ASSETS.parent
DEV = ROOT / "out/dev"
LAB = ROOT / "out/biome-playtest"
SOURCE = LAB / "source"
PUZZLES = (4, 12, 10, 2, 7, 15, 40)

# A second, zoomed set for inspecting the joins. The two props have no
# authored campaign placements. Use identical placements in BOTH detail sets.
DETAILS = {
    4: ((6, 3, 1), (3, 2, 1), 1.04, 49, -56, ("SceneryCanyonHoodoo", [5.9, 3.5, 1], .51)),
    10: ((3, 4, 1), (3, 3, 1), .91, 48, -57, ("SceneryVolcanicBasaltSteps", [3.41, 5.73, 1], .71)),
    12: ((14, 7, 2), (5, 4, 1), .92, 48, -34, None),
    2: ((4, 3, 1), (3, 3, 1), .99, 42, 33, None),
}


def campaign(detail):
    if not detail:
        return ROOT / "campaign"
    dest = LAB / "close-campaign"
    shutil.copytree(ROOT / "campaign", dest, dirs_exist_ok=True)
    for number, (cell, size, scale, pitch, yaw, prop) in DETAILS.items():
        path = dest / f"puzzles/puzzle{number}.scr"
        # Maps contain single-byte tile symbols that aren't valid UTF-8.
        rows = path.read_bytes().split(b"\n")
        rows = [r for r in rows if not r.startswith((b"@zoom ", b"@camera "))]
        header = ["@camera " + json.dumps(dict(pitch=pitch, yaw=yaw)),
                  "@zoom " + json.dumps(dict(cell=cell, size=size, scale=scale))]
        if prop:
            key, position, s = prop
            header.append("@decoration " + json.dumps(dict(model=key, position=position,
                                                           rotation=[0, 0, 0], scale=[s, s, s])))
        path.write_bytes(b"\n".join([h.encode() for h in header] + rows))
    return dest


def stage(source, dest, detail):
    folder = LAB / dest
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy2(DEV / "Debug/sokoban.exe", folder / "sokoban.exe")
    subprocess.run([DEV / "tools/Debug/sokoban_content_tool.exe", "--assets", source,
                    "--campaign", campaign(detail), "--shaders", DEV / "generated/shaders",
                    "--texture-cache", DEV / "content-cache/Debug", "--version", "0.1.0",
                    "--output", folder / "assets", "--refresh"], check=True)


def copy_sources():
    # Copy only the runtime dependencies, not the editable .blend libraries.
    for line in (DEV / "Debug/assets.stage-record").read_text(encoding="utf-8").splitlines():
        if line.startswith("file "):
            path = Path(line.split(" <- ")[1])
            if path.is_relative_to(ASSETS):
                target = SOURCE / path.relative_to(ASSETS)
                target.parent.mkdir(exist_ok=True, parents=True)
                shutil.copy2(path, target)
    assert (SOURCE / "manifest.json").read_bytes() == (ASSETS / "manifest.json").read_bytes()


def capture(version):
    """Use the game's own evidence renderer and keep each set of saves local."""
    folder = DEV / "Debug" if version == "before" else LAB / version
    close = version.endswith("-close")
    for number in DETAILS if close else PUZZLES:
        name = f"{version}-puzzle{number}"
        with (LAB / f"{name}.log").open("wb") as log:
            subprocess.run([folder / "sokoban.exe", "--smoke-frames", "100" if close else "96",
                            "--save-directory", f"{version}-save", "--evidence-puzzle", str(number),
                            "--evidence-output", name, "--evidence-render-scale", "100",
                            "--evidence-msaa", "4", "--evidence-disable-profiler", "--require-validation",
                            *(["--evidence-animate"] if close else [])],
                           stdout=log, stderr=subprocess.STDOUT, cwd=LAB, check=True)
        print("Captured", name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", choices=["original-close", "after", "after-close", "all"])
    parser.add_argument("--capture", action="store_true", help="Run Vulkan captures after staging")
    args = parser.parse_args()
    if args.version in ("original-close", "all"):
        stage(ASSETS, "original-close", True)
    if args.version in ("after", "all"):
        from joined import build_models
        copy_sources()
        build_models(SOURCE)
        stage(SOURCE, "after", False)
    if args.version in ("after-close", "all"):
        stage(SOURCE, "after-close", True)
    if args.capture:
        for version in (("before", "after", "original-close", "after-close")
                        if args.version == "all" else (args.version,)):
            capture(version)
