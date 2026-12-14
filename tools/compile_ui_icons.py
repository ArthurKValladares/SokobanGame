#!/usr/bin/env python3
"""Compile filled SVG paths into ordered layers for the UI curve atlas."""

import argparse
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET


THEMES = ("Keyboard & Mouse", "Generic", "Xbox Series", "PlayStation Series",
          "Nintendo Switch", "Nintendo Gamecube", "Steam Deck")
NUMBER = r"[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?"
COMMANDS = {"M": ("Move", 2), "L": ("Line", 2), "H": ("Line", 1),
            "V": ("Line", 1), "Q": ("Quadratic", 4), "C": ("Cubic", 6)}


def read_xml(path):
    try:
        return ET.parse(path).getroot()
    except ET.ParseError as error:
        raise ValueError(f"{path}: {error}") from error


def sources(assets):
    files = list((assets / "ui/icons").glob("*.svg"))
    for theme in THEMES:
        folder = assets / "kenney_input-prompts_1.5" / theme
        sheet = folder / (theme.lower().replace(" ", "-") + "_sheet_default.xml")
        roster = read_xml(sheet).findall("SubTexture")
        if not roster or any(not item.get("name") for item in roster):
            raise ValueError(f"{sheet}: expected named SubTexture entries")
        vectors = {path.stem: path for path in (folder / "Vector").glob("*.svg")}
        for item in roster:
            name = item.get("name")
            if name not in vectors:
                raise ValueError(f"{sheet}: missing Vector/{name}.svg")
        files.extend(vectors.values())
    seen = {}
    for path in sorted(files, key=lambda p: p.stem):
        if not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]*", path.stem):
            raise ValueError(f"{path}: use letters, digits, underscores, hyphens or dots for icon IDs")
        if path.stem in seen:
            raise ValueError(f"{path}: duplicate icon ID also defined by {seen[path.stem]}")
        seen[path.stem] = path
        yield path


def number(value):
    if not re.fullmatch(NUMBER, value) or not math.isfinite(float(value)):
        raise ValueError(f"expected a finite number, got {value!r}")
    return float(value)


def canvas(root):
    if "viewBox" in root.attrib:
        values = re.split(r"[\s,]+", root.get("viewBox").strip())
        if len(values) != 4:
            raise ValueError("viewBox requires left, top, width and height")
        left, top, width, height = map(number, values)
    else:
        if not (root.get("width") and root.get("height")):
            raise ValueError("provide viewBox or both width and height")
        left = top = 0
        width, height = (number(root.get(key).removesuffix("px")) for key in ("width", "height"))
    if width <= 0 or height <= 0 or not 0 < width / height <= 7:
        raise ValueError("expected positive canvas dimensions within the curve encoder range")
    return left, top, width, height


def linear_rgb(fill):
    if fill.lower() in ("white", "currentcolor"):
        return (1.0, 1.0, 1.0)
    if fill.lower() == "black":
        return (0.0, 0.0, 0.0)
    if not re.fullmatch(r"#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6})", fill):
        raise ValueError(f"unsupported fill {fill!r}, use #RGB, #RRGGBB or currentColor")
    rgb = fill[1:] if len(fill) == 7 else "".join(ch * 2 for ch in fill[1:])
    channels = (b / 255.0 for b in bytes.fromhex(rgb))
    return tuple(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in channels)


def parse_path(data, box):
    left, top, _, height = box

    def point(x, y):
        # Match inline text placement: one em tall, 85% above the baseline.
        px, py = (x - left) / height, 0.85 - (y - top) / height
        if not (abs(px) <= 7 and abs(py) <= 7):
            raise ValueError("path coordinate outside the curve encoder range")
        return px, py

    # Keep all subpaths in one layer so their winding preserves holes.
    tokens = re.findall(rf"{NUMBER}|[^\s,]", data)
    result = []
    x = y = 0.0
    start = None
    op = ""
    i = 0
    while i < len(tokens):
        if tokens[i].isalpha():
            op = tokens[i]
            i += 1
        kind = op.upper()
        if kind == "Z":
            if start is None:
                raise ValueError("unexpected closepath")
            result.append(("Close", ()))
            x, y = start
            start = None
            op = ""
            continue
        if kind not in COMMANDS:
            raise ValueError(f"unsupported path command {op!r}, use M L H V Q C Z")
        label, count = COMMANDS[kind]
        if i + count > len(tokens):
            raise ValueError(f"incomplete {op} command")
        args = list(map(number, tokens[i:i + count]))
        i += count
        if kind == "H":
            args.append(0 if op.islower() else y)
        elif kind == "V":
            args.insert(0, 0 if op.islower() else x)
        ox, oy = (x, y) if op.islower() else (0, 0)
        if kind == "M":
            if start is not None:
                result.append(("Close", ()))
            start = args[0] + ox, args[1] + oy
            op = "l" if op.islower() else "L"
        elif start is None:
            if not result:
                raise ValueError("a path must begin with M or m")
            start = x, y
            result.append(("Move", (point(x, y),)))
        result.append((label, tuple(point(a + ox, b + oy) for a, b in zip(args[::2], args[1::2]))))
        x, y = args[-2] + ox, args[-1] + oy
    if start is not None:
        result.append(("Close", ()))
    if not any(kind not in ("Move", "Close") for kind, _ in result):
        raise ValueError("empty path")
    return result


def read_icon(path):
    root = read_xml(path)
    layers = []

    def visit(node, fill):
        tag = node.tag.removeprefix("{http://www.w3.org/2000/svg}")
        allowed = {"id", "fill", "stroke", "fill-rule"}
        if node is root:
            if tag != "svg":
                raise ValueError("expected <svg> root")
            allowed.update(("width", "height", "viewBox", "version"))
        elif tag == "path":
            allowed.add("d")
        elif tag not in ("g", "defs"):
            raise ValueError(f"unsupported <{tag}> element, convert shapes to filled paths")
        if len(node) and tag in ("path", "defs"):
            raise ValueError(f"unsupported children of <{tag}>")
        for key in node.attrib:
            if key not in allowed:
                raise ValueError(f"unsupported {key!r} attribute on <{tag}>")
        if node.get("stroke", "none") != "none":
            raise ValueError("unsupported stroke, convert strokes to filled paths")
        if node.get("fill-rule", "nonzero") != "nonzero":
            raise ValueError("only nonzero fill-rule is supported")
        fill = node.get("fill", fill)
        if tag == "path":
            layers.append((parse_path(node.get("d", ""), box), linear_rgb(fill)))
        for child in node:
            visit(child, fill)

    try:
        box = canvas(root)
        visit(root, "black")
        if not layers:
            raise ValueError("no filled paths")
        return box[2] / box[3], layers
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error


def literal(value):
    text = format(value, ".9g")
    return text + ("f" if "." in text or "e" in text else ".0f")


def generate(assets):
    paths, layers, icons = [], [], []
    for path in sources(assets):
        advance, parts = read_icon(path)
        icons.append(f'    {{ "{path.stem}", {{layers + {len(layers)}, {len(parts)}}}, {literal(advance)} }},')
        for commands, color in parts:
            rgb = ", ".join(map(literal, color))
            layers.append(f"    {{ {{paths + {len(paths)}, {len(commands)}}}, {{{rgb}, 1.0f}} }},")
            for kind, points in commands:
                coords = ", ".join(f"{{{literal(x)}, {literal(y)}}}" for x, y in points)
                paths.append(f"    {{IconPathCommand::Kind::{kind}, {{{coords}}}}},")
    return "\n".join(("// Generated by tools/compile_ui_icons.py.",
                      "constexpr IconPathCommand paths[] = {", *paths, "};",
                      "constexpr SvgLayer layers[] = {", *layers, "};",
                      "constexpr SvgIcon icons[] = {", *icons, "};", ""))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        data = generate(args.assets)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(data.encode("ascii"))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
