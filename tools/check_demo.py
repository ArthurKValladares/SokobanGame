"""Plays the recorded solution of every level in a demo, in the demo itself.

    python tools/check_demo.py [ZIP]

Without a ZIP it takes the newest in out/demo-package. It unpacks the ZIP into a
new folder, collects the solutions with sokoban_level_tool and lets the game
play them all with --check-solutions. One game is quicker than several at once:
they would only share the graphics card. See docs/demo.md.
"""

import argparse
import re
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ("out/demo/tools/Release", "out/dev-fast/tools/RelWithDebInfo", "out/dev/tools/Debug")


def newest(paths, what):
    found = [path for path in paths if path.is_file()]
    if not found:
        raise SystemExit(f"There is no {what}.")
    return max(found, key=lambda path: path.stat().st_mtime)


def parse_arguments():
    parser = argparse.ArgumentParser(description="Checks that every level of a demo can still be solved.")
    parser.add_argument("zip", nargs="?", type=Path, help="the demo, if not the newest in out/demo-package")
    parser.add_argument("--solutions", type=Path, default=ROOT / "solutions", help="the recorded solutions")
    parser.add_argument("--level-tool", type=Path, help="sokoban_level_tool, if not the newest that was built")
    parser.add_argument("--timeout", type=int, default=600, help="seconds after which the game is stopped")
    return parser.parse_args()


def check(demo, options, folder):
    with zipfile.ZipFile(demo) as archive:
        archive.extractall(folder / "demo")
    package = next((folder / "demo").glob("**/assets/campaign/demo.json")).parents[2]
    game = next(package.glob("*.exe"))

    tool = options.level_tool or newest([ROOT / path / "sokoban_level_tool.exe" for path in TOOLS], "sokoban_level_tool")
    # 1 means that some levels have no solution that works. The game can still
    # check the others.
    route = subprocess.run(
        [tool, "route", package / "assets" / "campaign", folder / "route", "--solutions", options.solutions.resolve()],
        cwd=ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    print(route.stdout.strip(), flush=True)
    if not (folder / "route" / "route.json").is_file():
        return False

    try:
        played = subprocess.run(
            [game, "--solution-route", folder / "route" / "route.json", "--solutions-directory", folder / "route",
             "--check-solutions", "--save-directory", folder / "state"],
            cwd=package, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=options.timeout)
    except subprocess.TimeoutExpired:
        print(f"The game did not finish in {options.timeout} seconds.")
        return False
    log = played.stdout + played.stderr
    works = len(re.findall(r"Solution of puzzle \d+ works", log))
    print(f"{works} levels were solved in the game.")
    if played.returncode == 2 and "--check-solutions" in log:
        print("This demo was built before the game knew --check-solutions. Build it again.")
    elif played.returncode != 0:
        print(f"The game ended with exit code {played.returncode}:")
        print("\n".join(line for line in log.splitlines() if "[ERROR]" in line) or log[-2000:])
    return route.returncode == 0 and played.returncode == 0


def main():
    options = parse_arguments()
    demo = options.zip or newest((ROOT / "out" / "demo-package").glob("*.zip"), "demo in out/demo-package")
    started = time.monotonic()
    print(f"Checking {demo}", flush=True)
    with tempfile.TemporaryDirectory(prefix="sokoban-demo-check-", ignore_cleanup_errors=True) as folder:
        good = check(demo, options, Path(folder))
    print(f"{'Every level can be solved' if good else 'NOT every level can be solved'} "
          f"({time.monotonic() - started:.0f} s).")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
