"""Checks that `list` recognizes puzzles that were studied, on copies of the example puzzles."""
import copy
import json
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import study  # noqa: E402

EXAMPLE = pathlib.Path(__file__).resolve().parent / "example" / "example" / "example-1"


def moved(board, by):
    """The same board with its corner elsewhere, other numbers and another order."""
    other = copy.deepcopy(board)
    other["cols"] = {"%d,%d" % tuple(int(n) + by for n in at.split(",")): heights for at, heights in board["cols"].items()}
    other["water"] = [[x + by, y + by] for x, y in reversed(board["water"])]
    for o in other["objs"]:
        o["p"] = [o["p"][0] + by, o["p"][1] + by, o["p"][2]]
        o["id"] += 1000
    other["objs"].reverse()
    return other


def main():
    board = json.loads((EXAMPLE / "p" / "example-1.json").read_text("utf-8"))
    solution = json.loads((EXAMPLE / "s" / "example-1.json").read_text("utf-8"))
    ledger = {"example-1": study.fingerprints(board, solution)}
    changed = copy.deepcopy(board)
    hero = next(o for o in changed["objs"] if o["t"] == "Guy")
    hero["p"][0] += 1
    other_hero = copy.deepcopy(board)
    next(o for o in other_hero["objs"] if o["t"] == "Guy")["k"] = "bard"
    longer = {**solution, "moves": solution["moves"] + solution["moves"][-1:]}

    def says(name, board, solution, expected, work, others=None):
        found = study.status(name, study.fingerprints(board, solution), ledger, others or {})
        if found[0] != work or expected not in found[1]:
            sys.exit(f"{name}: expected {work} and '{expected}', got {found}")

    says("example-1", board, solution, "studied", False)
    says("example-1", moved(board, 7), solution, "studied", False)
    says("example-1", board, None, "studied", False)
    says("example-1", changed, solution, "CHANGED: its board", True)
    says("example-1", board, longer, "another solution", True)
    says("other-1", moved(board, -4), solution, "the same board as example-1", False)
    says("other-1", changed, None, "no solution yet", False)
    says("other-1", other_hero, solution, "NEW: the room of example-1", True)
    # Two new files with one board: only the first has to be studied.
    first = {"other-1": study.fingerprints(changed, solution)}
    says("other-2", moved(changed, 3), solution, "the same board as other-1", False, first)

    # Every puzzle of the catalog has its fingerprints, wherever the catalog is.
    missing = set(study.catalog_names()) - set(study.load_ledger())
    if missing:
        sys.exit(f"in the catalog, but not in studied.json: {', '.join(sorted(missing))}. Run: sinking_star.py studied NAME...")
    print("recognizes the studied puzzles")


if __name__ == "__main__":
    main()
