#!/usr/bin/env python3
"""Order of the Sinking Star puzzles in our game: builds them as boards of ours,
plays their saved solutions with our rules, and compares every move.

docs/sinking-star-checks.md says how to use it and how to read what it prints.
Needs only Python 3.9 and the program sokoban_sinking_star_check.
"""
import argparse
import collections
import concurrent.futures
import json
import os
import pathlib
import re
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import study  # noqa: E402

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
PUZZLES = REPOSITORY.parent / "puzzle-solutions" / "Areas"

# ------------------------------------------------- Their names and our names

HEROES = {"pusher": "paladin", "warrior": "knight", "thief": "thief", "wizard": "witch",
          "priestess": "cleric", "bard": "bard", "druid": "druid", "beamer": "engineer"}
FACING = {0: "east", 1: "north", 2: "west", 3: "south"}
MIRROR_FACING = {0: "south-west", 1: "south-east", 2: "north-east", 3: "north-west"}
LIGHT = {0: "red", None: "red", 1: "green", 2: "yellow", 3: "orange", 4: "blue", 5: "pink"}
KEYS = {"N": "U", "S": "D", "E": "R", "W": "L", "A": "A", "T": "G"}
ARTIFACTS = {"wand": "force push", "torc": "rotator", "prism": "prism"}
GATE_COLORS = {"A": "yellow", "B": "cyan", "C": "purple", "D": "green"}
# Which gate letter a plate of each letter opens. C and D are crossed in all
# puzzles but one, so both ways are tried on the recorded boards.
PLATE_LETTERS = ({"A": "A", "B": "B", "C": "D", "D": "C"}, {"A": "A", "B": "B", "C": "C", "D": "D"})
# These have no place on our boards, or are drawn as something else.
NOT_UNITS = {"Door", "Switch", "Gem_Slot", "Gate", "Rubble", "Checkpoint", "Fence", "Annihilator", "Artifact"}
WEIGHTS = {"Guy", "Rock", "Monster", "Mirror", "Promesst_Light", "Rover", "Gem", "Tree"}

# What the files do not say. Only for puzzles where the recorded boards show it.
SPECIAL = {
    # Each enemy gate counts the enemies of its own room: 12 columns from the
    # one before the gate.
    "heroes-and-mirrors-18": {"room_columns": 12},
    # The second of two quick keys does nothing, as the mirror is still at work.
    "mirrors-and-stones-22": {"idle_keys": [58]},
}


class CannotShow(Exception):
    """A board of ours cannot show this one. The text says why."""


def known(names, name):
    if name not in names:
        raise CannotShow(f"we do not know what {name} is")
    return names[name]


# -------------------------------------------------------------- Their files


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)


def natural(name):
    return re.sub(r"-\d+$", "", name), int(name.rsplit("-", 1)[1])


def all_names():
    return sorted((path.stem for path in PUZZLES.glob("*/*/p/*.json")), key=natural)


def chosen_names(patterns):
    """Whole names, or the start of a name for all of an area."""
    names = all_names()
    if not names:
        sys.exit(f"no puzzles in {PUZZLES}: give their folder with --puzzles")
    if not patterns:
        return names
    chosen = [name for name in names
              if any(name == p or (not p[-1].isdigit() and name.startswith(p)) for p in patterns)]
    if not chosen:
        sys.exit("no puzzle has such a name; list them with: sinking_star.py list")
    return chosen


def files_of(name):
    """The board and the solution as they are in the files. The solution is None if there is none."""
    folder = next(PUZZLES.glob(f"*/{name}"))
    solution = folder / "s" / f"{name}.json"
    return (json.loads((folder / "p" / f"{name}.json").read_text("utf-8")),
            json.loads(solution.read_text("utf-8")) if solution.exists() else None)


class Puzzle:
    """One puzzle: its board, its recorded solution, and how both look here."""

    def __init__(self, name):
        self.name = name
        self.board, solution = files_of(name)
        if solution is None:
            raise CannotShow("it has no solution yet")
        self.moves = solution["moves"]
        self.frames = solution["frames"]
        self.groups = solution.get("groups") or []
        # Recorded while something was still falling: [number of the board, layers].
        self.during_falls = [entry[0] for entry in solution.get("mid_fall") or []]
        # Microseconds from each key to the next one, where the file has them.
        self.key_times = (solution.get("timing") or {}).get("action_ticks") or []
        self.objects = self.board["objs"]
        self.special = SPECIAL.get(name, {})
        # Heights with solid ground, by column. A ground block is at the height
        # that something in its place would have, so z = -1 is under the floor.
        self.ground = {tuple(map(int, at.split(","))): set(heights)
                       for at, heights in self.board["cols"].items() if heights}
        self.water = {tuple(cell) for cell in self.board["water"]}
        self._find_extent()
        self._find_groups()
        self._find_gems()
        self._find_artifacts()
        self._find_gates()
        self._find_origins()

    # Our boards count from the top left corner and from the lowest layer.
    def cell(self, thing):
        return self.at(thing["p"])

    def at(self, position):
        x, y, z = position
        return x - self.left, self.top - y, z - self.lowest

    def _find_extent(self):
        places = [o["p"] for frame in self.frames for o in frame if not o.get("dead")]
        places += [o["p"] for o in self.objects if o["t"] not in ("Annihilator", "Fence", "Tree", "Checkpoint")]
        margin = 3
        self.left = min(p[0] for p in places) - margin
        self.right = max(p[0] for p in places) + margin
        self.bottom = min(p[1] for p in places) - margin
        self.top = max(p[1] for p in places) + margin
        heights = [p[2] for p in places]
        visited = {tuple(o["p"][:2]) for frame in self.frames for o in frame}
        under = [z for column in visited & set(self.ground) if self.inside(*column) for z in self.ground[column]]
        under += [-1] if self.water else []
        self.lowest = max(min(under or [-1]), min(heights) - 1)
        self.highest = max(heights) + 2

    def inside(self, x, y):
        return self.left <= x <= self.right and self.bottom <= y <= self.top

    def _find_groups(self):
        """The name that moves each hero that is in no group of the file, by the hero's id: the
        one whose moves move them most often."""
        self.moved_by = {}
        ids = {group["name"]: group["toid"] for group in self.groups}
        times = collections.defaultdict(collections.Counter)
        for moving, before, after in zip(self.moves, self.frames, self.frames[1:]):
            who, move = moving.split(":")
            if move not in ("N", "S", "E", "W") or who not in ids:
                continue
            old = {o["id"]: o["p"] for o in before if o["t"] == "Guy" and not o.get("dead")}
            for o in after:
                if o["t"] == "Guy" and o["id"] in old and o.get("group", o["id"]) not in ids.values():
                    times[o["id"]][ids[who]] += 1 if o["p"] != old[o["id"]] else -1
        for hero, counts in times.items():
            best, count = counts.most_common(1)[0]
            if count > 0:
                self.moved_by[hero] = best

    def _find_gems(self):
        """The gems that heroes carry on each recorded board, in the order in which they took them."""
        self.carried = []
        order = []
        for frame in self.frames:
            now = {o["id"]: o["carriedBy"] for o in frame if o["t"] == "Gem" and o.get("carriedBy") is not None}
            order = [gem for gem in order if gem in now] + [gem for gem in now if gem not in order]
            self.carried.append([(gem, now[gem]) for gem in order])

    def _find_artifacts(self):
        """The artifacts that heroes have on each recorded board, as [(artifact, hero)]."""
        self.owned = [[]]
        for before, after in zip(self.frames, self.frames[1:]):
            left = {o["id"] for o in after if o["t"] == "Artifact"}
            taken = [(o, next((hero["id"] for hero in after if hero["t"] == "Guy" and hero["p"] == o["p"]), None))
                     for o in before if o["t"] == "Artifact" and o["id"] not in left]
            self.owned.append(self.owned[-1] + [(o["id"], hero) for o, hero in taken])

    def _artifact(self, id):
        return known(ARTIFACTS, next(o["k"] for o in self.objects if o["id"] == id))

    def _find_gates(self):
        """Which plates open which gates, and which gates are open until then."""
        gates = [o for o in self.objects if o["t"] == "Gate"]
        plates = [(o["k"][-1], tuple(o["p"])) for o in self.objects if o["t"] == "Switch"]
        best = None
        for letters in PLATE_LETTERS:
            inverted, wrong = set(), 0
            for gate in gates:
                kind = gate["k"]
                if kind.startswith("Promesst") or "room_columns" in self.special:
                    continue
                agrees = collections.Counter()
                for frame in self.frames:
                    is_open = next((o["open"] for o in frame if o["id"] == gate["id"]), None)
                    if is_open is None:
                        continue
                    if kind.startswith("Monster"):
                        active = not any(o["t"] == "Monster" and not o.get("dead") for o in frame)
                    else:
                        pressed = {tuple(o["p"]) for o in frame if o["t"] in WEIGHTS and not o.get("dead")}
                        own = [cell in pressed for letter, cell in plates if letters.get(letter) == kind[0]]
                        active = bool(own) and all(own)
                    agrees[is_open == active] += 1
                if agrees[False] > agrees[True]:
                    inverted.add(gate["id"])
                wrong += min(agrees.values()) if len(agrees) == 2 else 0
            if best is None or wrong < best[0]:
                best = wrong, letters, inverted
        _, self.plate_letters, self.inverted_gates = best

    def _find_origins(self):
        """What each crystal was before a Druid changed it, by its id."""
        self.origins = {}
        for before, after in zip(self.frames, self.frames[1:]):
            old = {o["id"]: o for o in before if not o.get("dead")}
            new = {o["id"]: o for o in after if not o.get("dead")}
            gone = [o for id, o in old.items() if id not in new and (o["t"] == "Monster" or o.get("k") in HEROES)]
            for id, thing in new.items():
                if id in old or thing["t"] != "Rock" or thing.get("k") != "crystal":
                    continue
                here = [o for o in gone if o["p"][:2] == thing["p"][:2]]
                if len(here) == 1:
                    self.origins[id] = self.our_name(here[0])

    def our_name(self, thing):
        kind, detail = thing["t"], thing.get("k")
        if kind == "Guy":
            return known(HEROES, detail)
        if kind == "Rock":
            # The board file knows better than the recording what a rock is.
            shape = next((o.get("k") for o in self.objects if o["id"] == thing["id"]), None) or thing.get("shape")
            if detail == "crystal" and "stone" in (shape, detail):
                return "skipping crystal"
            return {"crystal": "crystal", "stone": "round rock"}.get(shape or detail, "rock")
        if kind == "Monster":
            return "enemy" if detail == "goblin" else "turret " + FACING[thing["d"]]
        if kind == "Mirror":
            magic = {"magic": "magic mirror ", "mirrorable": "crystal magic mirror "}.get(detail, "mirror ")
            upright = thing.get("vertical")
            if not upright:
                return magic + MIRROR_FACING[thing["d"]]
            return f"{magic}{upright} {FACING[thing['d'] if upright == 'up' else (thing['d'] + 2) % 4]}"
        if kind == "Promesst_Light":
            upright = thing.get("v") or 0
            facing = "up" if upright > 0 else "down" if upright < 0 else FACING[thing["d"]]
            return f"{known(LIGHT, thing.get('c'))} beam emitter {facing}"
        if kind == "Gem":
            return "gem"
        if kind == "Lily":
            return "lily pad"
        if kind == "Tree":
            return "tree"
        if kind == "Rover":
            return "robot " + FACING[thing["d"]]
        if kind == "Elevator_Platform":
            stops = sorted({o["p"][2] for o in self.objects if o["t"] == "Stairs" and o["p"][:2] == thing["p"][:2]})
            if len(stops) == 2:
                return "elevator %d %d" % tuple(height - self.lowest for height in stops)
        if kind == "Stairs":
            return None
        raise CannotShow(f"we have nothing for a {kind}")

    # ---------------------------------------------------------- Our board

    def job(self, number, with_goals):
        """Our board of the recorded board `number`, of which 0 is the start.

        A single move is played on a board whose only goal is out of reach."""
        frame = self.frames[number]
        cells = {}          # what fills a cell: ground, water, grate floor or a list of things
        things = collections.defaultdict(list)
        job = collections.defaultdict(list)
        elsewhere = []      # things that a drawing cannot have in their place
        pads = {tuple(o["p"]) for o in frame if o["t"] == "Lily" and not o.get("dead")}

        for (x, y), heights in self.ground.items():
            if self.inside(x, y):
                cells.update({(x, y, z): "ground" for z in heights if self.lowest <= z <= self.highest})
        for x, y in self.water:
            if self.inside(x, y) and self.lowest <= -1:
                cells.setdefault((x, y, -1), "water")
        plates = {}
        for o in self.objects:
            place = tuple(o["p"])
            if o["t"] == "Gem_Slot":
                plates[place] = "gem receiver"
            elif o["t"] == "Switch":
                plates[place] = "plate " + known(GATE_COLORS, self.plate_letters.get(o["k"][-1]))
            elif o["t"] == "Elevator_Platform":
                self.our_name(o)    # says so if we cannot show it
        for o in frame:
            if o["t"] == "Artifact":
                plates[tuple(o["p"])] = self._artifact(o["id"])
        goals = {tuple(o["p"]) for o in self.objects if o["t"] == "Door"} if with_goals else set()

        for o in frame:
            place = tuple(o["p"])
            if o.get("dead") or o["t"] in NOT_UNITS or place[2] < self.lowest or o.get("carriedBy") is not None:
                continue
            name = self.our_name(o)
            if place in pads and o["t"] != "Lily":
                place = (*place[:2], place[2] + 1)      # drawn above its pad
            if name is None or (name == "tree" and name in things[place]):
                continue
            if name.startswith("elevator"):
                plates[place] = name
                continue
            if o["t"] in ("Rock", "Mirror", "Promesst_Light") and cells.get(place) == "water":
                # Under water: a step for heroes, unless light or a Bard can
                # still do something with it.
                if name == "crystal" or "mirror" in name or place in plates:
                    elsewhere.append((place, name, True))
                else:
                    cells[place] = "ground"
                continue
            things[place].append(name)
            if name == "crystal" and o["id"] in self.origins:
                job["origins"].append({"cell": self.at(place), "was": self.origins[o["id"]]})
        for place, names in list(things.items()):
            if len(names) == 2 and "gem" in names:      # an Engineer over a gem
                names.remove("gem")
                elsewhere.append((place, "gem", False))
            if len(names) > 1:
                raise CannotShow("two things in one cell")
            if not names:
                del things[place]
        for place, plate in plates.items():
            things[place].append(plate)

        for o in self.objects:
            if o["t"] != "Fence" or o["f"].get("belongs_to_tree") or not self.inside(*o["p"][:2]):
                continue    # our rules grow the roots of a tree themselves
            x, y, z = o["p"]
            if not o["f"]["is_floor"]:
                fence = [*self.at(o["p"]), FACING[o["d"]]]
                if fence not in job["fences"]:
                    job["fences"].append(fence)
                continue
            below = x, y, z - 1
            if not self.lowest <= z - 1 <= self.highest or cells.get(below) == "ground":
                continue
            if below in things or below in goals:
                job["grates"].append(self.at(below))
            else:
                cells[below] = "grate floor"

        for o in self.objects:
            if o["t"] != "Gate":
                continue
            kind, place = o["k"], tuple(o["p"])
            ours = self.at(place)
            if cells.get(place) not in (None, "water"):
                raise CannotShow("a gate in the ground")
            if o["id"] in self.inverted_gates:
                job["openGates"].append(ours)
            if len(kind) == 1:      # the kinds that rise instead of sinking
                job["liftingGates"].append(ours)
            if kind.startswith("Monster") and "room_columns" in self.special:
                job["gateAreas"].append([*ours, ours[0] - 1, 0, ours[0] - 2 + self.special["room_columns"], 99])
            for name in things.pop(place, []):
                elsewhere.append((place, name, False))
            things[place] = ["enemy gate" if kind.startswith("Monster") else "gate red" if kind.startswith("Promesst")
                             else "gate " + known(GATE_COLORS, kind[0])]

        for place in [place for place in things if cells.get(place) == "ground"]:   # walks in green light
            elsewhere += [(place, name, False) for name in things.pop(place)]
        for goal in goals:
            things[goal].append("goal")
        for place, names in things.items():
            if cells.get(place) == "water" and len(names) == 1 and names[0].startswith("plate"):
                cells[place] = "water on " + names[0]
            elif place in cells and cells[place] != "grate floor" and "gate" not in names[0]:
                raise CannotShow(f"{names[0]} in {cells[place]}")
            else:
                cells[place] = " on ".join(names)   # a gate in water takes the place of the water

        # What has no place of its own starts in the air, far from everything.
        corner = self.left, self.top
        if not with_goals:
            height = max([z for x, y, z in cells if (x, y) == corner] or [self.lowest - 1]) + 1
            if height == self.lowest:
                cells[(*corner, height)] = "ground"
                height += 1
            cells[(*corner, min(height, self.highest))] = "goal"
        for index, (place, name, sunk) in enumerate(elsewhere):
            spare = self.left + 1 + index, self.top, self.highest
            if spare in cells:
                raise CannotShow("no room for what stands in gates and water")
            cells[spare] = name
            to = self.at(place)
            job["put"].append({"from": self.at(spare), "to": [to[0], to[1], to[2] + sunk], "sunk": sunk})
        heroes = {o["id"]: o for o in frame if o["t"] == "Guy" and not o.get("dead")}
        for index, (_, hero) in enumerate(self.carried[number]):
            spare = self.left + 1 + len(elsewhere) + index, self.top, self.highest
            if spare in cells or hero not in heroes:
                raise CannotShow("no room for a carried gem")
            cells[spare] = "gem"
            job["carried"].append({"gem": self.at(spare), "by": self.hero_cell(heroes[hero], pads)})

        for artifact, hero in self.owned[number]:
            if hero in heroes:
                job["owned"].append({"by": self.hero_cell(heroes[hero], pads), "power": self._artifact(artifact)})
        job["drawing"] = self._draw(cells)
        # Every hero of a level looks south at the start. In the middle of a solution it counts where they look.
        job["heroes"] = [[*self.hero_cell(o, pads), self.group(o), *([] if with_goals else [FACING[o["d"]]])]
                         for o in frame if o["t"] == "Guy" and not o.get("dead")]
        return dict(job)

    def hero_cell(self, hero, pads):
        x, y, z = self.cell(hero)
        return x, y, z + (tuple(hero["p"]) in pads)

    def _draw(self, cells):
        symbols = {"ground": "%", "water": "=", "grate floor": ":"}
        pool = iter("abcdefghijklmnopqrstuwxyzABDFHJKMOQSTUVWXYZ0123456789!$&*+-/;?@(),[]{}|")
        rows = []
        for z in range(self.lowest, self.highest + 1):
            rows.append("floor" if z == self.lowest else "board" if z == self.lowest + 1 else "above")
            for y in range(self.top, self.bottom - 1, -1):
                row = ""
                for x in range(self.left, self.right + 1):
                    what = cells.get((x, y, z))
                    if what is not None and what not in symbols:
                        symbols[what] = next(pool)
                    row += symbols[what] if what else "_"
                rows.append(row)
        keys = [f"key {symbol}  {what}" for what, symbol in symbols.items() if symbol not in "%=:"]
        return "\n".join(["hero lorekeeper", *keys, *rows]) + "\n"

    # ---------------------------------------------------------- Its moves

    def group(self, hero):
        """A number for the heroes that one key moves together."""
        names = {group["toid"]: group["name"] for group in self.groups}
        own = self.moved_by.get(hero["id"], hero.get("group", hero["id"]))
        if own not in names:
            same = [id for id, name in names.items() if name.split("#")[0] == hero["k"]]
            if len(same) == 1:
                own = same[0]
        return own % 100000

    def key(self, number, board=None):
        """[group, key of ours] for one move, or nothing for a wait. The heroes
        are those of the recorded board `board`, or of the one before the move."""
        who, move = self.moves[number].split(":")
        key = KEYS.get(move)
        if key is None:
            return None
        named = [group["toid"] % 100000 for group in self.groups if group["name"] == who]
        heroes = [o for o in self.frames[number if board is None else board] if o["t"] == "Guy" and not o.get("dead")]
        acting = [o for o in heroes if self.group(o) in named] or [o for o in heroes if o["k"] == who.split("#")[0]]
        if not acting:
            raise CannotShow("the hero of this move is not on the board")
        if move == "T":     # it also sends off the elevator that the hero stands on
            on = [o["p"] for o in self.frames[number] if o["t"] == "Elevator_Platform"]
            gems = [o["p"] for o in self.frames[number] if o["t"] == "Gem" and o.get("carriedBy") is None]
            own = [o["p"] for o in self.frames[number] if o["t"] == "Guy" and o["id"] in {hero["id"] for hero in acting}]
            if any(place in on and place not in gems for place in own):
                key = "A"
        return [self.group(acting[0]), key]

    # ------------------------------------------- Comparing with the recording

    def recorded(self, number):
        """The recorded board as a count of (what, x, y, z), in their numbers."""
        found = collections.Counter()
        for o in self.frames[number]:
            x, y, z = o["p"]
            if o["t"] == "Gate":
                found["gate open" if o["open"] else "gate shut", x, y, z] += 1
                continue
            if o.get("dead") or o["t"] in NOT_UNITS or o["t"] in ("Elevator_Platform", "Stairs", "Rover") \
                    or o.get("carriedBy") is not None:
                continue
            name = plain_name(self.our_name(o) if o["t"] != "Gem" else "gem")
            if name == "tree":
                found[name, x, y, z] = 1
            elif z == -1 and (x, y) in self.water and o["t"] != "Guy" and name != "crystal" \
                    and -1 not in self.ground.get((x, y), ()):
                continue    # sunk for good
            elif z >= self.lowest:
                found["raft" if z == -1 and (x, y) in self.water and name == "crystal" else name, x, y, z] += 1
        return found

    def ours(self, described):
        """The same count of a board of ours."""
        found = collections.Counter()
        for name, x, y, z, sunk, dead in described:
            place = x + self.left, self.top - y, z + self.lowest
            name = plain_name(name)
            if dead or name.startswith("robot"):
                continue
            if not sunk:
                found[(name, *place)] += 1
            elif name == "crystal":
                found["raft", place[0], place[1], place[2] - 1] += 1
        return found


def plain_name(name):
    """Without what the two games turn or call differently."""
    if name.startswith("hero "):
        return name[5:]
    if "mirror" in name:
        return "magic mirror" if "magic" in name else "mirror"
    if "emitter" in name:
        return "lamp"
    return "rock" if name == "round rock" else name


# --------------------------------------------------------- The check program


def find_program(given):
    if given:
        return pathlib.Path(given)
    built = [path for path in (REPOSITORY / "out").glob("*/tools/**/sokoban_sinking_star_check*")
             if path.suffix in ("", ".exe")]
    if not built:
        sys.exit("build it first: cmake --build --preset dev-fast --target sokoban_sinking_star_check")
    newest = max(built, key=lambda path: path.stat().st_mtime)
    if "Debug" in newest.parts:
        print("the newest build is a slow Debug one; dev-fast takes a tenth of the time", file=sys.stderr)
    return newest


def ask(jobs):
    """Plays jobs with our rules, one after another in one process."""
    if not jobs:
        return []
    text = "".join(json.dumps(job) + "\n" for job in jobs)
    done = subprocess.run([str(PROGRAM)], input=text, capture_output=True, encoding="utf-8")
    answers = [json.loads(line) for line in done.stdout.splitlines()]
    if len(answers) != len(jobs):
        sys.exit(f"the check program stopped at job {len(answers) + 1} of {len(jobs)}\n{done.stderr[-2000:]}")
    return answers


def for_each(names, work):
    """The results in order. Each piece of work waits for a process of its own."""
    with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) - 1)) as pool:
        yield from zip(names, pool.map(work, names))


# ---------------------------------------------------------------- Commands


def compare_moves(name):
    """[(move number, 'start' or 'move', only theirs, only ours)], moves compared, moves left out."""
    jobs, left_out = [], []
    try:
        puzzle = Puzzle(name)
    except CannotShow as reason:
        return [], 0, [("-", str(reason))]
    for number in range(len(puzzle.moves)):
        try:
            key = puzzle.key(number)
            if key is None:
                raise CannotShow("a wait")
            jobs.append({**puzzle.job(number, with_goals=False), "id": number, "do": "play", "keys": [key]})
        except CannotShow as reason:
            left_out.append((number + 1, str(reason)))
    different = []
    for answer in ask(jobs):
        number = answer["id"]
        try:
            if "error" in answer:
                raise CannotShow(answer["error"])
            recorded = puzzle.recorded(number), puzzle.recorded(number + 1)
        except CannotShow as reason:
            left_out.append((number + 1, str(reason)))
            continue
        for when, theirs, described in (("start", recorded[0], answer["before"]), ("move", recorded[1], answer["after"])):
            ours = puzzle.ours(described)
            if theirs != ours:
                different.append((number + 1, when, sorted((theirs - ours).elements()), sorted((ours - theirs).elements())))
                break
    return different, len(puzzle.moves) - len(left_out), left_out


def compare(options):
    before = json.loads(options.against.read_text("utf-8")) if options.against else None
    total = same = new = 0
    record = {}
    for name, (different, count, left_out) in for_each(chosen_names(options.names), compare_moves):
        total += count
        same += count - len(different)
        record[name] = [[number, when] for number, when, _, _ in different]
        old = {number for number, _ in before.get(name, [])} if before is not None else set()
        for number, when, theirs, ours in different:
            if number not in old:
                new += 1
                print(f"{name} move {number}{' (already before it)' if when == 'start' else ''}: "
                      f"there {listed(theirs)}; here {listed(ours)}")
        for number, reason in left_out:
            if options.names or before is None:
                print(f"{name} move {number}: not compared, {reason}")
        for number in sorted(old - {number for number, _, _, _ in different}):
            print(f"{name} move {number}: is the same now")
    print(f"{same} of {total} moves end with the same board")
    if options.save:
        write(options.save, json.dumps(record, indent=1))
    return new == 0 and total > 0


def listed(things):
    return ", ".join(f"{name} at {x},{y},{z}" for name, x, y, z in things) or "nothing"


def solve_whole(name, search=True, slacks=(0, 3, 8)):
    puzzle = Puzzle(name)
    # The recorded board before each key. A wait is not a key of ours.
    idle = puzzle.special.get("idle_keys", [])
    boards = [number for number in range(len(puzzle.moves)) if puzzle.key(number, 0) and number not in idle]
    keys = [puzzle.key(number, 0) for number in boards]
    job = {**puzzle.job(0, with_goals=True), "id": name, "keys": keys}
    answer = ask([{**job, "do": "play"}])[0]
    if answer.get("solved") or "error" in answer or not search:
        return answer

    def cells(number, *kinds):
        return [puzzle.cell(o) for o in puzzle.frames[number]
                if o["t"] in kinds and not o.get("dead") and o["p"][2] >= puzzle.lowest]

    recorded = [{"heroes": cells(number, "Guy"), "things": cells(number, "Rock", "Tree", "Mirror", "Lily"),
                 "robots": cells(number, "Rover")} for number in boards]
    falling = {near for number in puzzle.during_falls for near in (number - 1, number, number + 1)}
    # Two keys in a moment leave one board, which has what both did.
    ticks = puzzle.key_times
    falling |= {number + 1 for number, each in enumerate(ticks) if each < 250_000}
    loose = [index for index, number in enumerate(boards) if number in falling]
    # The time before a key is that of the one before it, in microseconds.
    longest = [max(1500, round(ticks[number - 1] * 80 / 1e6)) if 0 < number <= len(ticks) else 1500
               for number in boards]
    best = None
    for slack, at_once, run in ((0, True, False), *((slack, False, run) for slack in slacks for run in (False, True))):
        answer = ask([{**job, "do": "search", "recorded": recorded, "loose": loose, "slack": slack, "run": run,
                       "longest": longest,
                       "atOnce": at_once, "frames": 200_000 if at_once else 400_000}])[0]
        if "error" in answer or answer["solved"]:
            return answer
        best = max(answer, best or answer, key=lambda each: each["used"])
    return best


def play_one(name, options):
    try:
        return solve_whole(name, not options.at_rest)
    except CannotShow as reason:
        return {"error": str(reason)}


def after(frames):
    return f"after {frames / 60:.2f} s" if frames else "at once"


def play(options):
    count = collections.Counter()
    for name, answer in for_each(chosen_names(options.names), lambda name: play_one(name, options)):
        keys = 0 if "error" in answer else len(Puzzle(name).moves)
        if "error" in answer:
            result = "cannot be played: " + answer["error"]
        elif not answer["solved"]:
            result = f"NOT solved, stuck at key {answer['used'] + 1} of {keys}" if "early" in answer else "NOT solved with every key at rest"
        elif answer.get("early"):
            result = "solved, with early keys: " + ", ".join(f"{key} {after(wait)}" for key, wait in answer["early"])
        else:
            result = f"solved, {answer['used']} of {keys} keys"
        count[result.split(",")[0].split(":")[0]] += 1
        print(f"{name}: {result}")
    print(", ".join(f"{number} {result}" for result, number in count.items()))
    return set(count) == {"solved"}


def build(options):
    for name, line in for_each(chosen_names(options.names), lambda name: build_one(name, options)):
        print(f"{name}: {line}")


def build_one(name, options):
    try:
        puzzle = Puzzle(name)
        job = puzzle.job(min(options.move, len(puzzle.moves)), with_goals=True)
    except CannotShow as reason:
        return f"cannot be built, {reason}"
    answer = ask([{**job, "do": "board"}])[0]
    if "error" in answer:
        return f"cannot be built, {answer['error']}"
    path = options.folder / f"{name}.scr"
    write(path, answer["board"])
    if job.get("put"):
        return f"{path}, but what stands in a gate or under water is in the air beside the board"
    if options.move:
        return str(path)
    played = solve_whole(name, search=False)
    if not played.get("solved"):
        return f"{path}, its solution needs keys at the right moment (see play)"
    keys = path.with_suffix(".keys.txt")
    write(keys, played["pressed"] + "\n")
    return f"{path} and {keys.name}"


def show(options):
    puzzle = Puzzle(chosen_names([options.name])[0])
    number = min(options.move, len(puzzle.moves))
    job = puzzle.job(number, with_goals=False)
    print(job["drawing"])
    for name, value in job.items():
        if name != "drawing":
            print(f"{name}: {json.dumps(value)}")
    if number == len(puzzle.moves):
        return
    key = puzzle.key(number)
    print(f"\nmove {number + 1} of {len(puzzle.moves)}: {puzzle.moves[number]}" + (f", our key {key[1]}" if key else ""))
    print_change("there", puzzle.recorded(number), puzzle.recorded(number + 1))
    if key:
        answer = ask([{**job, "do": "play", "keys": [key]}])[0]
        if "error" in answer:
            print("here: ", answer["error"])
        else:
            print_change("here ", puzzle.ours(answer["before"]), puzzle.ours(answer["after"]))


def print_change(where, before, after):
    print(f"{where} it takes away {listed(sorted((before - after).elements()))}")
    print(f"{where} it adds       {listed(sorted((after - before).elements()))}")


def list_names(options):
    ledger, seen, to_study = study.load_ledger(), {}, 0
    for name in all_names():
        board, solution = files_of(name)
        prints = study.fingerprints(board, solution)
        work, text = study.status(name, prints, ledger, seen)
        seen[name] = prints
        to_study += work
        if text != "studied" or not options.new:
            heroes = sorted({HEROES.get(o["k"], o["k"]) for o in board["objs"] if o["t"] == "Guy"})
            print(f"{name}: {len(solution['moves']) if solution else 'no'} moves, {', '.join(heroes)}. {text}")
    print(f"{len(seen)} puzzles in the folder, {len(ledger)} studied so far, {to_study} to study")


def read(options):
    print(study.LEGEND)
    for name in chosen_names(options.names):
        board, solution = files_of(name)
        print(f"\n### {name}\n")
        if solution:
            print(study.first_line(board, solution, HEROES), end="\n\n")
        print(study.drawn(board))
        print(study.told(solution)[0] if solution else "  no solution yet")


def studied(options):
    ledger, in_catalog, ready = study.load_ledger(), set(study.catalog_names()), True
    for name in chosen_names(options.names):
        board, solution = files_of(name)
        if name not in in_catalog:
            print(f"{name}: write its entry in docs/sinking-star-puzzles.md first")
            ready = False
        elif solution is None:
            print(f"{name}: has no solution yet, so it was not studied")
            ready = False
        else:
            prints = study.fingerprints(board, solution)
            print(f"{name}: " + ("was there already" if ledger.get(name) == prints else "written down"))
            ledger[name] = prints
    study.save_ledger(ledger, natural)
    return ready


def index(options):
    unknown, untagged = study.refresh_index()
    for tag in unknown:
        print(f"`{tag}` has no line under 'Find a puzzle by its idea'")
    for name in untagged:
        print(f"{name} has no tag")
    return not unknown and not untagged


def main():
    global PUZZLES, PROGRAM
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--puzzles", type=pathlib.Path, default=PUZZLES, help="the folder with the areas")
    parser.add_argument("--program", help="the check program, if not the newest one in out/")
    commands = parser.add_subparsers(required=True, metavar="COMMAND")

    def command(name, run, text, names=True):
        made = commands.add_parser(name, help=text, description=text)
        made.set_defaults(run=run)
        if names:
            made.add_argument("names", nargs="*", help="puzzles, or the start of their names; all without any")
        return made

    command("list", list_names, "the puzzles that are there, and which of them were studied", names=False).add_argument(
        "--new", action="store_true", help="only those that were not studied as they are now")
    command("read", read, "prints each board from above and what every move of its solution does, to study it")
    command("studied", studied, "remembers the board and the solution of puzzles that are in the catalog now")
    command("index", index, "writes 'Find a puzzle by its idea' in the catalog again, from the tags of its entries", names=False)
    made = command("compare", compare, "plays every single move from its recorded board and compares the board after it")
    made.add_argument("--save", type=pathlib.Path, help="write the moves that differ to this file")
    made.add_argument("--against", type=pathlib.Path, help="print only what changed since such a file")
    command("play", play, "plays the saved solutions from start to end").add_argument(
        "--at-rest", action="store_true", help="do not look for keys that have to be pressed early")
    made = command("build", build, "writes the puzzles as boards of our game, and the keys that solve them")
    made.add_argument("--folder", type=pathlib.Path, default=REPOSITORY / "out" / "sinking-star")
    made.add_argument("--move", type=int, default=0, help="the board after this many moves")
    made = command("show", show, "prints one board as a drawing, and what the next move does there and here", names=False)
    made.add_argument("name")
    made.add_argument("move", type=int, nargs="?", default=0, help="how many moves have been made")
    options = parser.parse_args()
    PUZZLES = options.puzzles
    PROGRAM = None if options.run in (list_names, read, studied, index) else find_program(options.program)
    if options.run(options) is False:
        sys.exit(1)     # something differs, for whoever runs this in a script


if __name__ == "__main__":
    main()
