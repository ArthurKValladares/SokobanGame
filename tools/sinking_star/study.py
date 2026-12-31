"""What was studied already, and help with studying the rest: the commands `list`,
`read`, `index` and `studied` of sinking_star.py.

studied.json has a fingerprint of the board and of the solution of every puzzle in
docs/sinking-star-puzzles.md. So a puzzle that comes back under another name is
recognized, and so is one whose board or solution is not the one that was studied. It
is in git, and the catalog is not.
"""
import collections
import hashlib
import json
import pathlib
import re
import textwrap

LEDGER = pathlib.Path(__file__).resolve().parent / "studied.json"
CATALOG = pathlib.Path(__file__).resolve().parents[2] / "docs" / "sinking-star-puzzles.md"

# ------------------------------------------------------------- Fingerprints

# Things whose direction changes nothing. Roots come with their tree, and the
# others are only for the look of a board or for its editor.
ROUND = {"Guy", "Rock", "Gate", "Switch", "Door", "Tree", "Gem", "Gem_Slot"}
NO_PIECES = {"Annihilator", "Checkpoint", "Rubble"}
SETTINGS = ("is_floor", "is_vertical", "is_vertical_downward", "color", "vertical_up")


def short_hash(value):
    text = json.dumps(value, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(text.encode()).hexdigest()[:16]


def fingerprints(board, solution):
    """{'board', 'room', 'solution'}: the same for the same puzzle, wherever its corner is,
    in whatever order its things are listed and whatever their numbers are. `room` leaves the
    heroes out."""
    ground = [(*map(int, at.split(",")), sorted(heights)) for at, heights in board["cols"].items() if heights]
    left = min((x for x, _, _ in ground), default=0)
    bottom = min((y for _, y, _ in ground), default=0)

    def pieces(with_heroes):
        for o in board["objs"]:
            details = o.get("f") or {}
            if o["t"] in NO_PIECES or details.get("belongs_to_tree") or (o["t"] == "Guy" and not with_heroes):
                continue
            x, y, z = o["p"]
            yield [o["t"], o.get("k") or "", x - left, y - bottom, z, 0 if o["t"] in ROUND else o.get("d", 0),
                   [details.get(name) or 0 for name in SETTINGS]]

    place = [sorted([x - left, y - bottom, heights] for x, y, heights in ground),
             sorted([x - left, y - bottom] for x, y in board["water"])]
    return {"board": short_hash([place, sorted(pieces(True))]),
            "room": short_hash([place, sorted(pieces(False))]),
            "solution": short_hash(solution["moves"]) if solution else None}


def load_ledger():
    return json.loads(LEDGER.read_text("utf-8")) if LEDGER.exists() else {}


def save_ledger(ledger, order):
    lines = (f'  {json.dumps(name)}: {json.dumps(ledger[name])}' for name in sorted(ledger, key=order))
    with open(LEDGER, "w", encoding="utf-8", newline="\n") as file:
        file.write("{\n" + ",\n".join(lines) + "\n}\n")


def status(name, prints, ledger, others):
    """(whether there is something to study, what to say). `others` has the
    fingerprints of the puzzles in the folder that come before this one."""
    if name in ledger:
        old = ledger[name]
        if prints["board"] != old["board"]:
            return True, "CHANGED: its board is not the one that was studied"
        if prints["solution"] is None or prints["solution"] == old["solution"]:
            return False, "studied"
        return True, "CHANGED: the board that was studied, with another solution"
    known = {**{n: p for n, p in others.items() if n not in ledger}, **ledger}
    same = [n for n, old in known.items() if old["board"] == prints["board"]]
    if same:
        return False, f"the same board as {same[0]}, nothing to study"
    if prints["solution"] is None:
        return False, "new, but it has no solution yet"
    room = [n for n, old in known.items() if old["room"] == prints["room"]]
    return True, "NEW" + (f": the room of {room[0]} with other heroes" if room else "")


# --------------------------------------------------------------- The catalog


def catalog_names():
    return re.findall(r"^### (\S+)", CATALOG.read_text("utf-8"), re.M) if CATALOG.exists() else []


def wrapped(text, first="", rest=""):
    return "\n".join(textwrap.wrap(text, 88, initial_indent=first, subsequent_indent=rest,
                                   break_long_words=False, break_on_hyphens=False))


def refresh_index():
    """Writes the lists of puzzles under 'Find a puzzle by its idea' again, from the tags of
    the entries, and how many puzzles each area has. Returns tags that have no line there,
    and entries without a tag."""
    text = CATALOG.read_text("utf-8")
    start = text.index("## Find a puzzle by its idea")
    end = text.index("\n## ", start + 4)
    short = {}
    for part in re.split(r"^(?=## )", text[end:], flags=re.M):
        called = re.search(r"called (\S+) 1 to", part)
        for area, count in re.findall(r"^### (\S+)-(\d+)$", part, re.M):
            short[f"{area}-{count}"] = (called[1] if called else area), count
    tagged, untagged = collections.defaultdict(list), []
    for entry in re.split(r"^(?=### )", text[end:], flags=re.M)[1:]:
        name = entry.split(None, 2)[1]
        header = entry.split("\n\n")[1] if entry.count("\n\n") > 1 else ""
        tags = re.findall(r"`([a-z-]+)`", header)
        if not tags:
            untagged.append(name)
        for tag in tags:
            tagged[tag].append((*short[name], "**Works in our game" in entry))
    index = text[start:end]

    def line(match):
        listed, last = [], None
        for area, count, works in tagged.pop(match["tag"], []):
            label = count if area == last else f"{area} {count}"
            listed.append(f"**{label}**" if works else label)
            last = area
        about = " ".join(match["about"].split())
        return wrapped(f"{about} {', '.join(listed)}.", "- ", "  ") + "\n"

    index = re.sub(r"^- (?P<about>\*\*[^*]+\*\*\s+\(`(?P<tag>[a-z-]+)`\)\.[^*]*?)\s+(?:\*\*)?[A-Z][a-z]+\s+\d+.*?\.\n(?=- |\n|\Z)",
                   line, index + "\n", flags=re.M | re.S)[:-1]
    rest = text[end:]
    for area in {name.rsplit("-", 1)[0] for name in short}:
        numbers = [int(name.rsplit("-", 1)[1]) for name in short if name.rsplit("-", 1)[0] == area]
        works = len(re.findall(rf"^### {area}-\d+\n(?:(?!^### ).)*?\*\*Works in our game", rest, re.M | re.S))
        called = short[f"{area}-{numbers[0]}"][0]
        rest = re.sub(rf"^\d+ puzzles, called {called} 1 to {called} \d+ in\s+other\s+places\. The\s+saved\s+solution\s+of\s+\d+\s+works\s+in\s+our\s+game\.",
                      wrapped(f"{len(numbers)} puzzles, called {called} 1 to {called} {max(numbers)} in other places. "
                              f"The saved solution of {works} works in our game."), rest, flags=re.M)
    with open(CATALOG, "w", encoding="utf-8", newline="\n") as file:
        file.write(text[:start] + index + rest)
    return sorted(tagged), untagged


# ------------------------------------------------------------ Reading a puzzle

SYMBOLS = {"Guy": {"pusher": "P", "warrior": "K", "thief": "T", "wizard": "W", "priestess": "C", "bard": "B",
                   "druid": "D", "beamer": "E"},
           "Rock": {"crystal": "c", "stone": "o"}, "Monster": {"goblin": "g"}}
PLAIN = {"Guy": "?", "Rock": "r", "Mirror": "m", "Promesst_Light": "l", "Rover": "R", "Gem": "*", "Tree": "t", "Gate": "G",
         "Switch": "p", "Door": "!", "Gem_Slot": "s", "Elevator_Platform": "e"}
LEGEND = ("P Paladin, K Knight, T Thief, W Witch, C Cleric, B Bard, D Druid, E Engineer; ! goal, p plate, G gate; c crystal, "
          "r rock, o round rock, g enemy, > ^ < v turret, m mirror, l lamp, t tree, * gem, s its receiver, R robot, e elevator; "
          ". floor, # one layer higher, 2 to 9 higher still, , one or two lower, _ deeper, ~ water, : grate")
STEPS = {"N": (0, 1, 0), "S": (0, -1, 0), "E": (1, 0, 0), "W": (-1, 0, 0)}
ARROWS = {"N": "^", "S": "v", "E": ">", "W": "<"}


def symbol(o):
    if o["t"] == "Monster" and o.get("k") != "goblin":
        return ">^<v"[o.get("d", 0)]
    return SYMBOLS.get(o["t"], {}).get(o.get("k"), PLAIN.get(o["t"], "?"))


def drawn(board):
    """The board from above, one character for each column."""
    pieces = [o for o in board["objs"] if o["t"] in PLAIN or o["t"] == "Monster"]
    order = list(PLAIN)
    pieces.sort(key=lambda o: order.index(o["t"]) if o["t"] in PLAIN else 1)
    ground = {tuple(map(int, at.split(","))): heights for at, heights in board["cols"].items() if heights}
    water = {tuple(cell) for cell in board["water"]}
    grates = {tuple(o["p"][:2]) for o in board["objs"] if o["t"] == "Fence" and o["f"].get("is_floor")}
    standing = collections.Counter(o["p"][2] - 1 for o in pieces if o["t"] in ("Guy", "Door"))
    floor = standing.most_common(1)[0][0] if standing else -1
    across, down = [o["p"][0] for o in pieces], [o["p"][1] for o in pieces]
    rows = [f"corner {min(across) - 2},{max(down) + 2}, floor under height {floor + 1}"]
    for y in range(max(down) + 2, min(down) - 3, -1):
        row = ""
        for x in range(min(across) - 2, max(across) + 3):
            here = [o for o in pieces if tuple(o["p"][:2]) == (x, y)]
            if here:
                row += symbol(here[0])
            elif (x, y) in grates:
                row += ":"
            elif (x, y) in ground and (top := max(ground[x, y]) - floor) >= 0:
                row += "." if top == 0 else "#" if top == 1 else str(min(top, 9))
            else:
                row += "~" if (x, y) in water else " " if (x, y) not in ground else "," if top > -3 else "_"
        rows.append(row.rstrip())
    heights = {o["p"][2] for o in pieces}
    if len(heights) > 1:
        rows.append("heights: " + " ".join(f"{symbol(o)}{o['p'][0]},{o['p'][1]},{o['p'][2]}" for o in pieces))
    linked = [o for o in pieces if o["t"] in ("Gate", "Switch")]
    if len({o["k"][-1] if o["t"] == "Switch" else o["k"] for o in linked}) > 2:
        rows.append("links: " + " ".join(f"{symbol(o)}{o['p'][0]},{o['p'][1]}={o['k']}" for o in linked))
    return "\n".join(row for row in rows if row)


def changes(before, after, moving):
    """What a move does, apart from the step of the hero who makes it."""
    who, move = moving.split(":")
    old, new = ({o["id"]: o for o in frame} for frame in (before, after))
    found = collections.Counter()
    for id in [*old, *(id for id in new if id not in old)]:
        was, now = old.get(id), new.get(id)
        if was is None or now is None:
            found[("+" if was is None else "-") + symbol(now or was)] += 1
        elif now["t"] == "Gate":
            if was.get("open") != now.get("open"):
                found["G opens" if now["open"] else "G shuts"] += 1
        elif now.get("dead") and not was.get("dead"):
            found[symbol(now) + " dies"] += 1
        elif was["p"] != now["p"]:
            way = tuple(b - a for a, b in zip(was["p"], now["p"]))
            if way != STEPS.get(move):
                found["%s to %s,%s,%s" % (symbol(now), *now["p"])] += 1
            elif not (now["t"] == "Guy" and now["k"] == who.split("#")[0]):
                found[symbol(now)] += 1
    return ", ".join(f"{count} {what}" if count > 1 else what for what, count in sorted(found.items()))


def told(solution):
    """The solution in a few lines: `>3` is three steps, and `>2{c}` two that take a crystal along.
    Returns it and the number of moves that change more than where the hero stands."""
    steps, changing = [], 0
    for number, moving in enumerate(solution["moves"]):
        who, move = moving.split(":")
        what = changes(solution["frames"][number], solution["frames"][number + 1], moving)
        # Where a mirror or a fall takes the hero who moves is told, but is still only where that hero stands.
        own = next((SYMBOLS["Guy"].get(kind) for kind in [who.split("#")[0]]), None)
        changing += any(not re.fullmatch(rf"{own} to [-\d,]+", part) for part in what.split(", ") if part)
        if steps and steps[-1][:3] == [who, move, what] and " to " not in what:
            steps[-1][3] += 1
        else:
            steps.append([who, move, what, 1])
    text, last = [], None
    for who, move, what, count in steps:
        if who != last:
            text.append(f"[{who}]")
            last = who
        text.append(ARROWS.get(move, move) + (str(count) if count > 1 else "") + (f"{{{what}}}" if what else ""))
    return wrapped(" ".join(text), "  ", "  "), changing


PLURALS = {"enemy": "enemies", "Thief": "Thieves", "Witch": "Witches"}
LIGHTS = {1: "green", 2: "yellow", 3: "orange", 4: "blue", 5: "pink"}


def piece_name(o):
    kind, detail, details = o["t"], o.get("k") or "", o.get("f") or {}
    if kind == "Rock":
        return {"crystal": "crystal", "stone": "round rock"}.get(detail, "rock")
    if kind == "Monster":
        return "enemy" if detail == "goblin" else "turret"
    if kind == "Mirror":
        return ("vertical " if details.get("is_vertical") else "") + ("magic mirror" if detail.startswith("magic") else "plain mirror")
    if kind == "Promesst_Light":
        return LIGHTS.get(o.get("c"), "red") + " lamp"
    if kind == "Gate":
        return "enemy gate" if detail.startswith("Monster") else "red gate" if detail.startswith("Promesst") else "gate"
    return {"Switch": "plate", "Tree": "tree", "Gem": "gem", "Gem_Slot": "receiver", "Rover": "robot", "Door": "goal",
            "Elevator_Platform": "elevator",
            "Lily": "lily pad",
            "Artifact": {"wand": "Force Push", "torc": "Rotator", "prism": "Prism"}.get(detail)}.get(kind)


def first_line(board, solution, hero_names):
    """The first line of an entry in the catalog, without its tags."""
    # A stone that the recording calls a crystal is one that also skips.
    crystals = {o["id"] for frame in solution["frames"][:1] for o in frame if o["t"] == "Rock" and o.get("k") == "crystal"}

    def name_of(o):
        name = piece_name(o)
        return "skipping crystal" if name == "round rock" and o["id"] in crystals else name

    def listed(names, last=()):
        counts = collections.Counter(names)
        order = sorted(counts, key=lambda name: (name in last, -counts[name]))
        return ", ".join(name if counts[name] == 1 else f"{counts[name]} {PLURALS.get(name, name + 's')}" for name in order)

    heroes = listed(hero_names.get(o["k"], o["k"]).capitalize() for o in board["objs"] if o["t"] == "Guy")
    pieces = listed((name for o in board["objs"] if o["t"] != "Guy" and (name := name_of(o))), last=("goal",))
    changing = told(solution)[1]
    return wrapped(f"{heroes}. {pieces[:1].upper()}{pieces[1:]}. {len(solution['moves'])} moves, "
                   + ("no change" if not changing else "1 change" if changing == 1 else f"{changing} changes") + ". `TAGS`")
