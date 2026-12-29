"""Dresses a level: ground, rock, walls, decorations, light, sky and weather.

    python tools/dress_level.py BOARD.scr OUT.scr --theme meadow [options]
    python tools/dress_level.py --themes

It follows docs/level-decorating.md and changes only what a level looks like.
The same board, theme and seed give the same level. Whatever dress the board
had before is taken off first, so a level can be dressed again.

  --theme NAME          one of the table below
  --seed N              other places for the patches and the plants
  --crossings FILE      what `sokoban_level_tool play BOARD MOVES --crossings`
                        printed for the solution. No wall or fence goes where a
                        hero or a rock crosses in it
  --fences SIDES        where fences may stand: of N, E and W, or none.
                        The usual is NEW: all sides but the one in front
  --weather KIND[:N]    a weather, and how strong from 0 to 1. The usual is 0.12
  --name NAME           what the mood is called in the Maker
  --set KEY=JSON        changes one entry of the theme, such as rock or coverage

Afterwards run `sokoban_level_tool check OUT.scr` and `... islands OUT.scr`,
and look at a picture.
"""
import argparse
import io
import json
import math
import os
import random

import numpy as np
from PIL import Image

GROUND = set('.AFSVXYZac')
STONE = set('#dfhikmr')
CLIFF = set('ux')
WATER = set('\'",`')
WALL_FAMILIES = {
    'hedge': 0x99, 'sandstone': 0x9d, 'basalt': 0xa1, 'mossyruin': 0xa5, 'palisade': 0xa9,
    'adobe': 0xad, 'slate': 0xb1, 'ice': 0xb5, 'packedsnow': 0xb9,
}
WALLS = {chr(first + i) for first in WALL_FAMILIES.values() for i in range(4)} | STONE | CLIFF
SIDES = 'NESW'
OFFSETS = ((0, -1), (1, 0), (0, 1), (-1, 0))
EMITTERS = {'n': 0, 'e': 1, 's': 2, 'w': 3}
MIRRORS = set('1234')
# The sides that each layout of a tile decoration covers before it is turned.
LAYOUTS = {'Edge': 1, 'Corner': 3, 'Strip': 5, 'End': 11}
FENCES = ('LogRail', 'Rope', 'Wattle', 'IronRailing', 'SnowFence')
# Rubble and drifts, which look like low walls as well.
BANKS = ('Scree', 'SnowDrift', 'SandDrift')
FENCE_INSET = .09
TEXELS = 32


def mood(name, base, sun, sun_strength, ambient, ambient_strength, air, sky, fog, fog_color, azimuth=-122.5, tilt=52):
    return {'azimuth': azimuth, 'tilt': tilt, 'mood': base, 'customMood': {'name': name, 'palette': {
        'sunColor': sun, 'sunIntensity': sun_strength, 'ambientColor': ambient, 'ambientIntensity': ambient_strength,
        'atmosphereColor': air, 'skyTint': sky, 'groundFog': fog, 'groundFogColor': fog_color}}}


# ground:    up to four textures. The first is what most of the floor is made of
# coverage:  how much of the floor each of the others takes
# rim:       which of the others gather along walls and edges, where nobody walks
# wall:      what lies at the foot of a wall. edge: what grows at an edge.
#            water: the same beside water. open: what may grow on open floor
# top:       what lies on top of walls
THEMES = {
    'meadow': dict(
        ground=['GroundFlowerMeadowGrass', 'GroundPackedDirt', 'GroundSpringMeadowGrass'], coverage=[.12, .2], rim=[],
        body='ledges', rock=[.80, .68, .48], islands='meadow', walls='hedge',
        wall=['Flowers', 'Grass'], edge=['Grass', 'Flowers', 'Grass'], open=['Grass', 'Flowers'], fence='Wattle',
        light=mood('Summer Afternoon', 'daylight', [1, .86, .62], 1.7, [.45, .5, .75], .6,
                   [.7, .7, .75], [1.05, 1, .95], .08, [.9, .88, .8], -120, 50)),
    'garden': dict(
        ground=['GroundSpringMeadowGrass', 'GroundPackedDirt', 'GroundFlowerMeadowGrass'], coverage=[.12, .2], rim=[1],
        body='earth', rock=[.50, .36, .26], islands='marble', walls='hedge',
        wall=['Flowers', 'Leaves'], edge=['Flowers', 'Grass'], water=['Reeds'], open=['Grass'], fence='Hedge',
        light=mood('Garden Morning', 'daylight', [1, .93, .8], 1.6, [.55, .65, .6], .75,
                   [.75, .82, .78], [1, 1, 1], .15, [.85, .9, .85], -100, 40)),
    'farm': dict(
        ground=['GroundSpringMeadowGrass', 'GroundPackedDirt', 'GroundFlowerMeadowGrass'], coverage=[.2, .15], rim=[1],
        body='earth', rock=[.52, .425, .325], islands='meadow', walls='palisade',
        wall=['Grass', 'Flowers'], edge=['Grass', 'Flowers'], open=['Grass'], fence='LogRail',
        light=mood('Spring Morning', 'daylight', [1, .95, .85], 1.6, [.5, .6, .85], .65,
                   [.7, .8, .9], [1, 1.08, 1.1], .18, [.85, .92, .9], -60, 48)),
    'forest': dict(
        ground=['GroundForestMoss', 'GroundPackedDirt'], coverage=[.25], rim=[],
        body='boulders', rock=[.44, .41, .32], islands='woodland', walls='palisade',
        wall=['Ferns', 'Pine'], edge=['Pine', 'Ferns'], open=['Ferns'], fence='LogRail',
        light=mood('Forest Shade', 'daylight', [1, .86, .6], 1.35, [.36, .5, .45], .62,
                   [.45, .55, .5], [.9, 1, .9], .25, [.56, .68, .58], -100, 45)),
    'forest-night': dict(
        ground=['GroundForestMoss', 'GroundPackedDirt'], coverage=[.2], rim=[],
        body='boulders', rock=[.40, .42, .42], islands='woodland', walls='palisade',
        wall=['Ferns', 'Pine'], edge=['Ferns', 'Pine'], open=['Ferns'], fence='LogRail',
        light=mood('Forest Night', 'moonlight', [.62, .72, 1], .85, [.34, .44, .6], .74,
                   [.2, .3, .4], [.35, .5, .62], .3, [.34, .46, .52], 150, 42)),
    'bog': dict(
        ground=['GroundForestMoss', 'GroundWetMud', 'GroundRiverGravel'], coverage=[.3, .06], rim=[],
        body='earth', rock=[.33, .28, .23], islands='bog', walls='palisade',
        wall=['Ferns', 'Reeds'], edge=['Reeds', 'Ferns'], open=['Ferns'], fence='Wattle',
        light=mood('Bog Mist', 'overcast', [.82, .86, .7], .9, [.45, .55, .45], .8,
                   [.5, .58, .5], [.8, .9, .8], .45, [.62, .7, .6], -122.5, 40)),
    'jungle': dict(
        ground=['GroundMossyLimestone', 'GroundForestMoss', 'GroundWetMud'], coverage=[.22, .05], rim=[1],
        body='boulders', rock=[.53, .565, .43], islands='jungle', walls='mossyruin',
        wall=['Ferns', 'Moss', 'Leaves'], edge=['Ferns', 'Leaves'], water=['Reeds', 'Ferns'], open=['Leaves'],
        top=['Moss'], fence='Rope',
        light=mood('Jungle Haze', 'overcast', [.95, 1, .8], 1.3, [.4, .58, .45], .8,
                   [.5, .65, .5], [.85, 1, .85], .4, [.6, .72, .6], -122.5, 62)),
    'temple': dict(
        ground=['GroundMossyLimestone', 'GroundFieldStones', 'GroundForestMoss'], coverage=[.2, .1], rim=[2],
        body='crags', rock=[.60, .58, .50], islands='jungle', walls='mossyruin',
        wall=['Moss', 'Leaves'], edge=['Ferns', 'Moss'], water=['Reeds', 'Moss'], open=['Leaves'],
        top=['Moss'], fence='IronRailing',
        light=mood('Temple Dusk', 'golden-hour', [1, .62, .36], 1.6, [.45, .36, .6], .6,
                   [.7, .5, .55], [1.05, .8, .75], .3, [.75, .6, .55], -80, 60)),
    'marble': dict(
        ground=['GroundWhiteMarble', 'GroundMossyLimestone', 'GroundSpringMeadowGrass'], coverage=[.18, .06], rim=[2],
        body='ledges', rock=[.85, .84, .815], islands='marble', walls='hedge',
        wall=['Grass', 'Moss'], edge=['Grass', 'Flowers'], open=['Moss'], fence='IronRailing',
        light=mood('Marble Noon', 'daylight', [1, .97, .9], 1.45, [.55, .6, .8], .55,
                   [.7, .75, .85], [1, 1.05, 1.1], .1, [.9, .92, .95], -140, 34)),
    'highland': dict(
        ground=['GroundAlpineGrass', 'GroundBlueSlate'], coverage=[.22], rim=[1],
        body='crags', rock=[.47, .505, .56], islands='highland', walls='slate',
        wall=['Scree', 'Tufts'], edge=['Tufts', 'Scree'], open=['Tufts'], fence='DryStone',
        light=mood('Highland Wind', 'daylight', [.96, .95, 1], 1.5, [.45, .55, .8], .65,
                   [.55, .62, .78], [.9, 1, 1.1], .2, [.75, .8, .9], -135, 52)),
    'steppe': dict(
        ground=['GroundDrySteppeGrass', 'GroundFieldStones', 'GroundPackedDirt'], coverage=[.1, .16], rim=[1],
        body='boulders', rock=[.62, .55, .44], islands='highland', walls='slate',
        wall=['Tufts'], edge=['Tufts', 'Grass'], water=['Reeds', 'Tufts'], open=['Tufts'], fence='Wattle',
        light=mood('Prairie Haze', 'golden-hour', [1, .76, .46], 1.7, [.55, .46, .55], .6,
                   [.85, .7, .5], [1.1, .95, .75], .3, [.9, .78, .6], -110, 56)),
    'desert': dict(
        ground=['GroundDesertSand', 'GroundPackedDirt', 'GroundCrackedClay'], coverage=[.16, .08], rim=[],
        body='earth', rock=[.56, .37, .24], islands='desert', walls='adobe',
        wall=['SandDrift', 'SandDrift', 'Tufts'], edge=['Tufts', 'SandDrift'], open=['Tufts'], fence='Rope',
        light=mood('Dusty Afternoon', 'golden-hour', [1, .78, .5], 1.8, [.6, .5, .45], .6,
                   [.85, .68, .5], [1.05, .9, .75], .3, [.88, .74, .58], -145, 45)),
    'desert-dusk': dict(
        ground=['GroundDesertSand', 'GroundCrackedClay'], coverage=[.2], rim=[],
        body='boulders', rock=[.76, .60, .40], islands='desert', walls='adobe',
        wall=['SandDrift', 'SandDrift', 'Tufts'], edge=['Tufts', 'SandDrift'], open=['Tufts'], fence='Rope',
        light=mood('Desert Sunset', 'golden-hour', [1, .58, .34], 1.7, [.55, .4, .55], .62,
                   [.8, .5, .4], [1.1, .8, .65], .15, [.88, .62, .46], -122.5, 56)),
    'canyon': dict(
        ground=['GroundDesertSand', 'GroundRedSandstone', 'GroundDrySteppeGrass'], coverage=[.14, .08], rim=[2],
        body='ledges', rock=[.775, .47, .30], islands='canyon', walls='sandstone',
        wall=['SandDrift', 'Tufts'], edge=['Tufts', 'SandDrift'], open=['Tufts'], fence='Rope',
        light=mood('Desert Noon', 'daylight', [1, .9, .72], 2.1, [.62, .55, .6], .6,
                   [.9, .76, .56], [1.1, 1, .85], .18, [.93, .81, .62], -150, 28)),
    'volcanic': dict(
        ground=['GroundCrackedClay', 'GroundDarkBasalt'], coverage=[.24], rim=[1],
        body='ledges', rock=[.50, .40, .39], islands='volcanic', walls='basalt',
        wall=['Scree'], edge=['Tufts', 'Scree'], open=['Tufts'], fence='IronRailing',
        light=mood('Ashfall', 'golden-hour', [1, .56, .34], 1.7, [.46, .34, .36], .62,
                   [.45, .33, .32], [.75, .52, .48], .4, [.5, .38, .36], -160, 54)),
    'beach': dict(
        ground=['GroundBeachSand', 'GroundRiverGravel'], coverage=[.1], rim=[1],
        body='earth', rock=[.78, .68, .52], islands='beach', walls='sandstone',
        wall=['Shore'], edge=['Shore'], water=['Shore', 'Shore', 'Reeds'], open=['Shore'], fence='Rope',
        light=mood('Seaside Morning', 'daylight', [1, .88, .75], 1.6, [.45, .6, .85], .62,
                   [.6, .75, .9], [.95, 1.05, 1.15], .12, [.8, .9, .98], -60, 50)),
    'coast': dict(
        ground=['GroundBeachSand', 'GroundRiverGravel', 'GroundDrySteppeGrass'], coverage=[.12, .12], rim=[1, 2],
        body='crags', rock=[.36, .36, .38], islands='beach', walls='slate',
        wall=['Shore'], edge=['Reeds', 'Shore', 'Tufts'], water=['Shore'], open=['Shore'], fence='Rope',
        light=mood('Sea Mist', 'overcast', [.92, .93, .95], 1.0, [.55, .65, .78], .78,
                   [.62, .7, .78], [.85, .95, 1], .35, [.78, .84, .9], -122.5, 52)),
    'snow': dict(
        ground=['GroundSoftSnow', 'GroundFrostedGrass'], coverage=[.14], rim=[],
        body='boulders', rock=[.58, .62, .68], islands='snow', walls='packedsnow',
        wall=['SnowDrift'], edge=['SnowDrift', 'Pine'], water=['SnowDrift'], open=['Pine'], fence='SnowFence',
        light=mood('Snowy Overcast', 'overcast', [.86, .9, 1], .95, [.7, .78, .9], .85,
                   [.75, .82, .92], [.9, .97, 1.05], .35, [.86, .9, .97], -122.5, 48)),
    'polar-night': dict(
        ground=['GroundSoftSnow', 'GroundFrozenPondIce'], coverage=[.14], rim=[],
        body='crags', rock=[.70, .74, .78], islands='snow', walls='ice',
        wall=['SnowDrift'], edge=['SnowDrift', 'Pine'], water=['SnowDrift'], open=['Pine'], fence='SnowFence',
        light=mood('Polar Night', 'moonlight', [.5, .62, 1], .7, [.32, .38, .72], .5,
                   [.2, .27, .52], [.3, .4, .7], .3, [.4, .5, .75], 150, 40)),
    'alpine': dict(
        ground=['GroundAlpineGrass', 'GroundSoftSnow', 'GroundBlueSlate'], coverage=[.3, .06], rim=[1],
        body='ledges', rock=[.50, .54, .62], islands='snow', walls='packedsnow',
        wall=['SnowDrift', 'Pine'], edge=['Pine', 'SnowDrift'], open=['Pine'], fence='LogRail',
        light=mood('Alpine Morning', 'daylight', [1, .93, .84], 1.7, [.5, .6, .9], .6,
                   [.62, .72, .9], [.95, 1.05, 1.2], .3, [.86, .91, 1], -70, 52)),
    'frost': dict(
        ground=['GroundFrostedGrass', 'GroundSoftSnow', 'GroundBlueSlate'], coverage=[.2, .05], rim=[1],
        body='crags', rock=[.50, .52, .55], islands='frozen', walls='basalt',
        wall=['SnowDrift', 'Scree'], edge=['Tufts', 'SnowDrift'], open=['Tufts'], fence='LogRail',
        light=mood('Frost Dawn', 'daylight', [1, .72, .6], 1.3, [.45, .5, .7], .65,
                   [.6, .6, .75], [.95, .85, .95], .4, [.78, .74, .82], -70, 36)),
    'autumn': dict(
        ground=['GroundForestMoss', 'GroundAutumnGrass', 'GroundPackedDirt'], coverage=[.4, .1], rim=[1],
        body='earth', rock=[.42, .31, .22], islands='autumn', walls='palisade',
        wall=['Leaves', 'Ferns'], edge=['Leaves', 'Tufts'], water=['Reeds', 'Leaves'], open=['Leaves'], fence='Wattle',
        light=mood('Autumn River', 'golden-hour', [1, .74, .48], 1.65, [.5, .48, .5], .64,
                   [.8, .64, .46], [1.08, .92, .74], .25, [.88, .74, .56], -105, 52)),
}

DRESS = ('@groundsplat ', '@groundpaint ', '@lighting ', '@weather ', '@waterlook ', '@level ', '@islands ',
         '@decoration ')


def read_board(path):
    header, layers, rows = [], [], None
    for line in open(path, 'rb').read().decode('latin-1').split('\n'):
        line = line.rstrip('\r')
        if line.startswith('@layer '):
            rows = []
            layers.append(rows)
        elif rows is None:
            header.append(line)
        else:
            rows.append(line)
    for rows in layers:
        while rows and not rows[-1]:
            rows.pop()
    return [line for line in header if line], layers


def write_board(path, header, layers):
    text = '\n'.join(header) + '\n\n' + '\n'.join(
        '@layer %d\n%s\n' % (z, '\n'.join(rows)) for z, rows in enumerate(layers))
    open(path, 'wb').write(text.encode('latin-1'))


def record(kind, value):
    return '@%s %s' % (kind, json.dumps(value, separators=(',', ':'), sort_keys=True))


def value_of(header, kind):
    for line in header:
        if line.startswith('@%s ' % kind):
            return json.loads(line[len(kind) + 2:])
    return None


class Board:
    def __init__(self, header, layers):
        self.layers = layers
        self.water = value_of(header, 'water')
        # Floor that breaks and leaves what stood on it in the air, bars that
        # nothing grows on, and portals, whose rings stand on an edge themselves.
        self.kept_bare = {tuple(json.loads(line.split(' ', 1)[1])['cell']) for line in header
                          if line.startswith(('@crumble ', '@grate ', '@portal '))}
        self.depth = len(layers)
        self.height = max(len(rows) for rows in layers)
        self.width = max(len(row) for rows in layers for row in rows)

    def at(self, x, y, z):
        if not (0 <= z < self.depth and 0 <= x and 0 <= y < len(self.layers[z])):
            return ' '
        row = self.layers[z][y]
        return row[x] if x < len(row) else ' '

    def inside(self, x, y):
        return 0 <= x < self.width and 0 <= y < self.height

    def cells(self):
        for z in range(self.depth):
            for y in range(self.height):
                for x in range(self.width):
                    yield x, y, z

    def dry_ground(self, x, y, z):
        return self.at(x, y, z - 1) in GROUND and (self.water is None or z > self.water) and \
            not {(x, y, z), (x, y, z - 1)} & self.kept_bare

    def bare_floor(self, x, y, z):
        """An empty place on dry ground: nothing stands or lies here."""
        return self.at(x, y, z) == ' ' and self.dry_ground(x, y, z)

    def fenceable(self, x, y, z):
        """A place on dry ground that a fence may go past, whatever stands there but a device of its own height."""
        return self.at(x, y, z) not in WALLS | GROUND | set(EMITTERS) | {'G'} and self.dry_ground(x, y, z)

    def beside(self, x, y, z, side):
        """What is next to a place: wall, floor, water, a ledge that one can walk off down to floor, or a drop."""
        nx, ny = x + OFFSETS[side][0], y + OFFSETS[side][1]
        if self.at(nx, ny, z) in WALLS | GROUND:
            return 'wall'
        below = self.at(nx, ny, z - 1)
        if below in WATER or (below == ' ' and self.water is not None and self.water >= z - 1):
            return 'water'
        if below != ' ':
            return 'floor'
        for level in range(z - 2, -1, -1):
            tile = self.at(nx, ny, level)
            if tile in WATER or (tile == ' ' and level == self.water):
                return 'drop'
            if tile != ' ':
                return 'ledge'
        return 'drop'

    def nothing_beyond(self, x, y, side):
        """Whether the level ends here: nothing further on in this direction."""
        dx, dy = OFFSETS[side]
        x, y = x + dx, y + dy
        while self.inside(x, y):
            if any(self.at(x, y, z) != ' ' for z in range(self.depth)):
                return False
            x, y = x + dx, y + dy
        return True


def crossed_edges(path):
    """The lines between cells, and their heights, that something crosses in the solution."""
    edges = set()
    text = open(path, 'rb').read() if path else b''
    # Windows PowerShell writes UTF-16 when it sends output to a file.
    for line in text.decode('utf-16' if text.startswith(b'\xff\xfe') else 'utf-8-sig').splitlines():
        cells = [cell.split(',') for cell in line.split()]
        if len(cells) == 2 and all(len(cell) == 3 for cell in cells):
            (ax, ay, az), (bx, by, _) = (map(int, cell) for cell in cells)
            edges.add((frozenset(((ax, ay), (bx, by))), az))
    return edges


class Noise:
    """A smooth field over the board, from 0 to 1, to group things by."""
    def __init__(self, rng, width, height, size):
        self.size = size
        self.grid = [[rng.random() for _ in range(int(width / size) + 3)] for _ in range(int(height / size) + 3)]

    def __call__(self, x, y):
        x, y = x / self.size, y / self.size
        ix, iy = int(x), int(y)
        fx, fy = (t * t * (3 - 2 * t) for t in (x - ix, y - iy))
        a, b = self.grid[iy][ix:ix + 2], self.grid[iy + 1][ix:ix + 2]
        return (a[0] * (1 - fx) + a[1] * fx) * (1 - fy) + (b[0] * (1 - fx) + b[1] * fx) * fy


def ground_mask(board, theme, seed):
    """Where each ground texture lies, as the PNG that a board keeps its own mask in."""
    rng = np.random.default_rng(seed)
    width, height = board.width * TEXELS, board.height * TEXELS

    def field():
        total = np.zeros((height, width))
        for size, share in ((2.4, 1.0), (1.2, .5), (.55, .3), (.25, .16)):
            grid = rng.random((int(board.height / size) + 3, int(board.width / size) + 3))
            picture = Image.fromarray((grid * 255).astype(np.uint8))
            step = size * TEXELS
            total += share * np.asarray(picture.resize(
                (int(grid.shape[1] * step), int(grid.shape[0] * step)), Image.BICUBIC), float)[:height, :width] / 255
        return total

    # How far each spot is from the nearest place that is not open floor.
    solid = Image.new('L', (board.width + 2, board.height + 2), 255)
    for y in range(board.height):
        for x in range(board.width):
            if board.at(x, y, 0) in GROUND and board.at(x, y, 1) not in WALLS:
                solid.putpixel((x + 1, y + 1), 0)
    # Softened over about a tile.
    rim = np.asarray(solid.resize((width + 2 * TEXELS, height + 2 * TEXELS), Image.BICUBIC), float) / 255
    rim = np.clip(rim[TEXELS:-TEXELS, TEXELS:-TEXELS], 0, 1)
    floor = np.asarray(solid.resize(((board.width + 2) * TEXELS, (board.height + 2) * TEXELS), Image.NEAREST))[
        TEXELS:-TEXELS, TEXELS:-TEXELS] == 0

    weights = [np.ones((height, width))]
    for index, coverage in enumerate(theme['coverage'], 1):
        patch = field() + (.9 * rim if index in theme['rim'] else 0)
        edge = np.quantile(patch[floor], 1 - coverage)
        layer = np.clip((patch - edge) / .09 + .5, 0, 1)
        weights = [weight * (1 - layer) for weight in weights] + [layer]
    while len(weights) < 4:
        weights.append(np.zeros((height, width)))
    file = io.BytesIO()
    Image.fromarray((np.clip(np.stack(weights, -1), 0, 1) * 255 + .5).astype(np.uint8), 'RGBA').save(
        file, 'PNG', optimize=True)
    return file.getvalue().hex()


def decoration(model, x, y, z, turn=0.0, scale=(1, 1, 1)):
    return record('decoration', {'model': 'TileDecoration' + model, 'position': [round(v, 4) for v in (x, y, z)],
                                 'rotation': [0, 0, round(turn, 3)], 'scale': [round(v, 4) for v in scale]})


def layout_of(mask):
    for name, sides in LAYOUTS.items():
        for turns in range(4):
            if ((sides << turns) | (sides >> (4 - turns))) & 15 == mask:
                return name, turns
    raise ValueError(mask)


def ends_here(board, x, y, z, side, crossed):
    """Whether something that looks like a wall may go here: no hero can ever get across this line."""
    kind = board.beside(x, y, z, side)
    nx, ny = x + OFFSETS[side][0], y + OFFSETS[side][1]
    if (frozenset(((x, y), (nx, ny))), z) in crossed:
        return False
    # The top of ground is a ledge that a hero may walk off, and the top of a wall is not.
    return board.at(nx, ny, z) in WALLS if kind == 'wall' else kind != 'ledge' and board.nothing_beyond(x, y, side)


def fence_places(board, sides, crossed):
    """The sides of places where the level ends and nothing ever crosses."""
    lines = set()
    for x, y, z in board.cells():
        tile = board.at(x, y, z)
        if tile in EMITTERS or tile in MIRRORS:
            for side in range(4):
                if tile in MIRRORS or EMITTERS[tile] == side:
                    lines.add((side % 2, y if side % 2 else x))
    places = {}
    for x, y, z in board.cells():
        if not board.fenceable(x, y, z):
            continue
        for side in range(4):
            if SIDES[side] not in sides or board.beside(x, y, z, side) not in ('drop', 'water'):
                continue
            if (side % 2, y if side % 2 else x) in lines or not ends_here(board, x, y, z, side, crossed):
                continue
            places.setdefault((x, y, z), set()).add(side)
    # One alone fences nothing in.
    def neighbours(cell, side):
        x, y, z = cell
        along = [(x, y - 1, z), (x, y + 1, z)] if side % 2 else [(x - 1, y, z), (x + 1, y, z)]
        return any(side in places.get(other, ()) for other in along)
    return {cell: kept for cell, taken in places.items() if (kept := {s for s in taken if neighbours(cell, s)})}


def fence_records(places, style, rng):
    """Sections between posts, which runs share, as the Maker's brush places them."""
    posts, records = [], []
    for (x, y, z), sides in places.items():
        line = lambda side, u: ((x + u, y + FENCE_INSET), (x + 1 - FENCE_INSET, y + u),
                                (x + 1 - u, y + 1 - FENCE_INSET), (x + FENCE_INSET, y + 1 - u))[side]
        for side in sorted(sides):
            ends = [line(side, FENCE_INSET), line(side, 1 - FENCE_INSET)]
            along = tuple(b - a for a, b in zip(line(side, 0), line(side, 1)))
            for end in range(2):
                if (side + (1 if end else 3)) % 4 in sides:
                    continue
                way = 1 if end else -1
                reach = [(d, post) for post in posts if post[2] == z
                         for d in [way * ((post[0] - ends[end][0]) * along[0] + (post[1] - ends[end][1]) * along[1])]
                         if .001 < d <= 2 * FENCE_INSET + .03 and
                         abs((post[1] - ends[end][1]) * along[0] - (post[0] - ends[end][0]) * along[1]) < .002]
                if reach:
                    ends[end] = min(reach)[1][:2]
            (ax, ay), (bx, by) = ends
            turn = math.degrees(math.atan2(by - ay, bx - ax))
            records.append(decoration('%sSection%02d' % (style, rng.randrange(4) + 1),
                                      (ax + bx) / 2, (ay + by) / 2, z, turn, (math.hypot(bx - ax, by - ay), 1, 1)))
            for px, py in ends:
                if any(abs(p[0] - px) < 2e-4 and abs(p[1] - py) < 2e-4 and p[2] == z for p in posts):
                    continue
                posts.append((px, py, z))
                records.append(decoration('%sPost%02d' % (style, rng.randrange(4) + 1), px, py, z, turn))
    return records


def decorate(board, theme, fences, crossed, rng):
    records = []
    if theme['fence'] in FENCES:
        records += fence_records(fences, theme['fence'], rng)
    else:
        for (x, y, z), sides in fences.items():
            layout, turns = layout_of(sum(1 << side for side in sides))
            records.append(decoration('%s%s%02d' % (theme['fence'], layout, rng.randrange(4) + 1),
                                      x + .5, y + .5, z, turns * 90))
    groups = Noise(rng, board.width, board.height, 1.9)
    kinds = Noise(rng, board.width, board.height, 2.6)

    def pick(styles, x, y):
        # Neighbours tend to be of one kind.
        return styles[min(int((kinds(x, y) * .75 + rng.random() * .25) * len(styles)), len(styles) - 1)]

    def busy(x, y, z):
        return any(board.at(x + dx, y + dy, z) not in WALLS | {' '} for dx in (-1, 0, 1) for dy in (-1, 0, 1))

    for x, y, z in board.cells():
        if theme.get('top') and board.at(x, y, z) in WALLS and board.at(x, y, z + 1) == ' ':
            if groups(x, y) > .62:
                records.append(decoration('%sEdge%02d' % (rng.choice(theme['top']), rng.randrange(4) + 1),
                                          x + .5, y + .5, z + 1, rng.randrange(4) * 90))
            continue
        if not board.bare_floor(x, y, z):
            continue
        beside = [board.beside(x, y, z, side) for side in range(4)]
        fenced = fences.get((x, y, z), ())
        sides = {}
        for side, kind in enumerate(beside):
            if side not in fenced and kind != 'floor':
                sides.setdefault(kind, []).append(side)
        if sides:
            kind = min(sides, key=['wall', 'water', 'drop', 'ledge'].index)
            styles = theme['wall'] if kind == 'wall' else theme.get('water', theme['edge']) if kind == 'water' else \
                theme['edge']
            if groups(x, y) + rng.uniform(-.12, .12) < 1 - theme.get('density', .58):
                continue
            chosen = sides[kind][:]
            rng.shuffle(chosen)
            if len(chosen) == 4 or (len(chosen) > 1 and rng.random() < .3):
                chosen = chosen[:1]
            layout, turns = layout_of(sum(1 << side for side in chosen))
            style = pick(styles, x, y)
            if style in BANKS and not all(ends_here(board, x, y, z, side, crossed) for side in chosen):
                # A bank looks like a low wall. What grows here instead can be walked through.
                style = next((other for other in styles + theme['open'] if other not in BANKS))
            records.append(decoration('%s%s%02d' % (style, layout, rng.randrange(4) + 1),
                                      x + .5, y + .5, z, turns * 90))
        elif not busy(x, y, z) and groups(x, y) > .7 and rng.random() < theme.get('open_density', .3):
            # Small and turned any way, so that it is no line along a tile.
            size = rng.uniform(.55, .8)
            records.append(decoration('%sEdge%02d' % (pick(theme['open'], x, y), rng.randrange(4) + 1),
                                      x + rng.uniform(.35, .65), y + rng.uniform(.35, .65), z,
                                      rng.uniform(0, 360), (size, size, size)))
    return records


def dress(header, layers, theme, seed=1, fences='NEW', weather=None, crossings=None, name=None):
    header = [line for line in header if not line.startswith(DRESS)]
    rng = random.Random(seed)
    family = WALL_FAMILIES[theme['walls']]
    changed = set()
    for z, rows in enumerate(layers):
        for y, row in enumerate(rows):
            for x, tile in enumerate(row):
                if tile in WALLS:
                    changed.add((x, y, z))
            rows[y] = ''.join(chr(family + rng.choice((0, 0, 1, 2, 3))) if tile in WALLS else tile for tile in row)
    header = [line for line in header if not line.startswith('@tilerotation ') or
              tuple(json.loads(line[14:])['cell']) not in changed]
    board = Board(header, layers)
    ground = {'name': 'Ground', 'mask': 'GroundSplatMap', 'maskPng': ground_mask(board, theme, seed),
              'color': [.25, .75, .35], 'body': theme['body'], 'rock': theme['rock']}
    for key, texture in zip(('base', 'detail', 'texture2', 'texture3'), theme['ground']):
        ground[key] = texture
    light = json.loads(json.dumps(theme['light']))
    if name:
        light['customMood']['name'] = name
    header += [record('groundsplat', ground), record('lighting', light)]
    if board.water is not None and 'waterlook' in theme:
        header.append(record('waterlook', theme['waterlook']))
    if weather:
        kind, _, strength = weather.partition(':')
        header.append(record('weather', {'kind': kind, 'intensity': float(strength or .12), 'wind': .2,
                                         'direction': 20, 'clear': .35}))
    header.append(record('level', {'type': 'floating', 'islands': theme['islands']}))
    crossed = crossed_edges(crossings)
    places = fence_places(board, '' if fences == 'none' else fences, crossed)
    return header + decorate(board, theme, places, crossed, rng), layers


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('board', nargs='?')
    parser.add_argument('out', nargs='?')
    parser.add_argument('--themes', action='store_true')
    parser.add_argument('--theme', choices=THEMES)
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--crossings')
    parser.add_argument('--fences', default='NEW')
    parser.add_argument('--weather')
    parser.add_argument('--name')
    parser.add_argument('--set', action='append', default=[])
    words = parser.parse_args()
    if words.themes:
        for name, theme in THEMES.items():
            print('%-13s %s, %s walls, %s, %s islands' % (
                name, ' + '.join(t.removeprefix('Ground') for t in theme['ground']), theme['walls'],
                theme['fence'], theme['islands']))
        return
    if not (words.board and words.out and words.theme):
        parser.error('a board, a file to write and --theme are needed')
    theme = dict(THEMES[words.theme])
    for change in words.set:
        key, _, value = change.partition('=')
        theme[key] = json.loads(value)
    header, layers = dress(*read_board(words.board), theme, words.seed, words.fences, words.weather,
                           words.crossings, words.name)
    write_board(words.out, header, layers)
    print('%s: %s, %d decorations' % (os.path.basename(words.out), words.theme,
                                      sum(line.startswith('@decoration ') for line in header)))


if __name__ == '__main__':
    main()
