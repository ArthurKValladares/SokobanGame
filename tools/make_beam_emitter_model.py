"""Build the tapered beam projectors and their hand-painted material charts.

Author in game coordinates (x east, y south, z up). Keep LENS_HEIGHT and
MOUTH in sync with beamElevation and beamEmitterMouthOffset in BeamConfig.hpp.
The front is the narrow end. The broad back and sides carry a small window
into the glass, so its colour also shows when the lens points away.
"""
import math

import numpy as np
from PIL import Image

from biome_details import INSET, field, publish
from biome_mesh import unit
from biome_wall_materials import mix, smooth
from machinery import MAPS, PAINT, Model
from make_terrain_layers import save_image

LENS_HEIGHT, MOUTH = .44, .39
LENS_RADIUS = .144
SEGMENTS = 32
# Lens hues from the rim to the pool of light at the bottom of the glass.
COLORS = {
    "Green":  ((25, 75, 29), (80, 197, 61), (213, 255, 128)),
    "Orange": ((119, 37, 9), (247, 118, 20), (255, 202, 83)),
    "Pink":   ((111, 16, 94), (232, 54, 220), (255, 184, 245)),
    "Blue":   ((12, 60, 115), (24, 180, 243), (151, 250, 255)),
    "Yellow": ((142, 87, 8), (246, 213, 12), (255, 254, 115)),
    "Red":    ((100, 13, 26), (235, 28, 26), (255, 112, 72)),
}
GRID = (3, 2)
# The grain of the two wood charts runs across U. On the trim charts
# V follows the profile up the outside, over the lip and into the recess.
LID, TIMBER, BRASS, AMBER = 0, 1, 2, 4


def marks(sheet, index, size):
    paint = field(sheet, index, size)
    return paint - paint.mean(axis=(0, 1))


def finishes(sheet, size):
    v, u = (np.indices((size, size)) + .5) / size
    for lid in (True, False):
        strokes = marks(sheet, 3, size)
        if lid:
            strokes = .76*strokes + .24*marks(sheet, 0, size)
        wood = (146, 85, 54) + .43*strokes
        # Soft contact shadow under the lip, including the clipped corners.
        edge = np.minimum(np.minimum(u, 1-u), np.minimum(v, 1-v))
        if lid:
            edge = np.minimum(edge, .89-abs(u-.5)-abs(v-.5))
        shade = .31*smooth(.18, -.01, edge + .0007*strokes[..., 0])
        yield mix(wood, (62, 34, 27), shade), "wood", .83, 0

    brushed = marks(sheet, 8, size)
    dab = brushed[..., 0] / 44
    for crystal in (False, True):
        for corner in (False, True):
            # A dark return on both sides of the raised band, with two slim
            # strokes of reflected light and brighter cut corner facets.
            y = v + .012*dab
            cast = .5 + .5*np.cos(2*math.pi*(u-.21))
            light = (.40*smooth(.02, .30, y) + .38*smooth(.26, .68, y)
                     + .09*cast + .10*corner - .67*smooth(.75, .94, y))
            glint = (smooth(.25, .30, y)*smooth(.37, .30, y)
                     + smooth(.65, .72, y)*smooth(.80, .73, y))
            if crystal:
                # Large planar fractures meet at an off-centre point.
                # The same shapes continue around the turn into the well.
                x = u-.5
                h = (v-.515)/.41
                cut = np.where(abs(h) < abs(x), np.where(x > 0, -.18, .16),
                               np.where(h > 0, .04, -.23))
                light += cut + .12*corner
                paint = mix((128, 26, 4), (255, 80, 0), smooth(.07, .57, light))
                paint = mix(paint, (255, 198, 28), smooth(.57, 1.04, light))
                line = smooth(.021, 0, abs(abs(h)-abs(x)))
                paint = mix(paint, (255, 233, 110), .59*glint + .19*line)
            else:
                paint = mix((92, 49, 20), (229, 167, 75), light)
                paint = mix(paint, (255, 229, 147), .79*glint)
            yield paint + .52*brushed, "ice", .36 if crystal else .53, .04 if crystal else .21


def lens_map(sheet, cell):
    pad = int(cell*INSET)
    size = cell - 2*pad
    y, x = ((np.indices((size, size)) + .5) / size)*2 - 1
    atlas = np.empty((GRID[1]*cell, GRID[0]*cell, 3), np.uint8)
    stroke = marks(sheet, 12, size)[..., 0]
    r = np.hypot(x, y)
    edge = .81 - .43*r**2 + .23*y + .0009*stroke - .31*smooth(.83, 1, r)
    glow = smooth(.64, .05, np.hypot(.8*x-.09, y-.60) + .0006*stroke)
    shine = np.hypot((x+.39)-.47*(y+.48), 1.55*(y+.48))
    glint = smooth(.19, .13, shine)
    lower = smooth(.043, .008, abs(r-.835))*smooth(.58, .84, y)
    for i, (dark, middle, bright) in enumerate(COLORS.values()):
        paint = mix(dark, middle, edge) + .29*stroke[..., None]
        paint = mix(paint, bright, .95*glow)
        paint = mix(paint, (255, 254, 218), .88*glint + .44*lower)
        row, col = divmod(i, GRID[0])
        atlas[row*cell:(row+1)*cell, col*cell:(col+1)*cell] = np.pad(
            np.clip(paint, 0, 255).round().astype(np.uint8),
            ((pad, pad), (pad, pad), (0, 0)), mode="edge")
    save_image(MAPS / "lenses.png", atlas)


def chart(index, uv):
    row, col = divmod(index, GRID[0])
    return (np.asarray(uv)*(1-2*INSET) + INSET + [col, row]) / GRID


def gltf(points):
    return np.asarray(points)[:, (0, 2, 1)] * (1, 1, -1)


# Ring vertices run counterclockwise in the board's x,y coordinates.
OUTLINE = np.array([(-.275, -.394), (.275, -.394), (.397, -.280),
                    (.305, .200), (.225, .289), (-.225, .289),
                    (-.305, .200), (-.397, -.280)]) + .5


def section(inset, z, front=0):
    outline = OUTLINE.copy()
    outline[3:7, 1] += front
    direction = unit(np.roll(outline, -1, axis=0) - outline)
    inward = np.column_stack((-direction[:, 1], direction[:, 0]))
    prev = np.roll(inward, 1, axis=0)
    xy = outline + inset * (prev + inward) / (1 + (prev * inward).sum(axis=1, keepdims=True))
    return np.column_stack((xy, np.full(len(xy), z)))


def panel(model, ring, paint):
    uv = (ring[:, :2] - ring[:, :2].min(0)) / np.ptp(ring[:, :2], axis=0)
    model.face("emitter", gltf(ring), chart(paint, uv))


def join(model, a, b, paint, low=0, high=1, vertical=False, faceted=False):
    for i in range(8):
        j = (i+1) % 8
        points = gltf([a[i], a[j], b[j], b[i]])
        if isinstance(paint, str):
            model.face(paint, points)
            continue
        # Short diagonal faces take the brighter corner charts.
        corner = i % 2 and paint in (BRASS, AMBER)
        uv = [(0, low), (1, low), (1, high), (0, high)]
        if vertical:
            uv = [(0, 0), (0, 1), (1, 1), (1, 0)]
        coords = chart(paint + corner, uv)
        if faceted:
            # Cut four facets across each shoulder. Their common peak
            # follows the painted flashes so the light turns with the gem.
            peak = points.mean(0) + (0, .009, 0)
            for k in range(4):
                model.face("emitter", [points[k-1], points[k], peak],
                           [coords[k-1], coords[k], coords.mean(0)])
        else:
            model.face("emitter", points, coords)


def housing(model, metal, hue):
    # A stepped, waxed foot. Its narrow front shelf supports the bezel.
    foot = section(.028, 0, .066)
    panel(model, foot[::-1], TIMBER)
    for inset, z, paint in ((.005, .032, "wood_dark"), (.005, .124, TIMBER),
                             (.022, .146, "wood_light")):
        ring = section(inset, z, .066)
        join(model, foot, ring, paint)
        foot = ring
    body = section(.041, .146)
    join(model, foot, body, "wood_dark")
    join(model, body, section(.041, .694), TIMBER, vertical=True)
    for x in (.274, .726):
        model.box("wood", (x, .418, -.75), (.078, .554, .101), .014)

    # Recess the glass sight into the three faces away from the lens.
    for i in (0, 2, 6):
        left, right = body[i], body[i+1]
        across = unit(right-left)
        out = np.array([across[1], -across[0], 0])
        center = .5*(left+right) + (0, 0, .327)
        for width, height, depth in ((.145, .049, .004), (.131, .034, .006)):
            points = [center + out*depth + across*x + (0, 0, z)
                      for x, z in ((-width, -height), (width, -height),
                                   (width, height), (-width, height))]
            if depth == .004:
                model.face("wood_dark", gltf(points))
            else:
                model.face("glass", gltf(points),
                           chart(hue, [(.21, .74), (.79, .74), (.79, .45), (.21, .45)]))

    # Continuous overhanging trim. The inside returns down into a plain,
    # horizontal-grain chestnut panel.
    ring = section(.021, .675)
    panel(model, ring[::-1], TIMBER)
    v = 0
    for inset, z, end in ((0, .696, .10), (0, .768, .22), (.019, .800, .31),
                          (.082, .806, .72), (.100, .791, .82), (.100, .766, 1)):
        nxt = section(inset, z)
        join(model, ring, nxt, metal, v, end, faceted=metal == AMBER and end == .72)
        ring, v = nxt, end
    join(model, ring, section(.112, .754), "wood_dark")
    panel(model, section(.112, .754), LID)


def optics(model, metal, hue):
    angles = np.arange(SEGMENTS)*math.tau/SEGMENTS
    circle = np.column_stack((np.cos(angles), np.zeros(SEGMENTS), np.sin(angles)))
    center = np.array([.5, .5, LENS_HEIGHT])

    def ring(radius, depth):
        return center + circle*radius + (0, depth, 0)

    # Sweep the profile from the socket up the outer wall and over the lip.
    a = ring(.213, .240)
    v = 0
    for radius, depth, end in ((.213, .285, .13), (.202, .316, .27),
                                (.182, .334, .57), (.163, .334, .73),
                                (.152, .323, .88), (LENS_RADIUS, .318, 1)):
        b = ring(radius, depth)
        for i in range(SEGMENTS):
            j = (i+1) % SEGMENTS
            u, t = (i % 8)/8, (i % 8 + 1)/8
            uv = chart(metal, [(u, v), (u, end), (t, end), (t, v)])
            model.face("emitter", gltf([a[i], b[i], b[j], a[j]]), uv)
        a, v = b, end

    # A spherical glass cap with its pole exactly at the beam origin.
    rise = MOUTH-.318
    radius = (rise**2 + LENS_RADIUS**2)/(2*rise)
    origin = center + (0, MOUTH-radius, 0)
    for k in range(1, 6):
        r = LENS_RADIUS*(1-k/5)
        b = ring(r, MOUTH-radius + math.sqrt(radius**2 - r**2))
        for i in range(SEGMENTS):
            j = (i+1) % SEGMENTS
            p = np.array([a[i], b[i], b[j], a[j]] if r else [a[i], b[i], a[j]])
            uv = .5 + (p[:, (0, 2)] - center[[0, 2]])*(1, -1)/(.001 + 2*LENS_RADIUS)
            model.face("glass", gltf(p), chart(hue, uv), gltf(unit(p-origin)))
        a = b


def glass(powered):
    pbr = {"metallicFactor": .04, "roughnessFactor": .26, "baseColorTexture": {"index": 0}}
    surface = {"name": "LensCore", "pbrMetallicRoughness": pbr}
    if powered:
        surface.update(emissiveTexture={"index": 0}, emissiveFactor=[1, 1, 1])
    else:
        pbr["baseColorFactor"] = [.68, .68, .68, 1]
    return surface


def main():
    MAPS.mkdir(parents=True, exist_ok=True)
    sheet = Image.open(PAINT).convert("RGB")
    publish("emitter", finishes(sheet, 192), GRID, 256, MAPS)
    lens_map(sheet, 128)
    for prefix, metal in (("", BRASS), ("Crystal", AMBER)):
        for hue, color in enumerate(COLORS):
            model = Model()
            housing(model, metal, hue)
            optics(model, metal, hue)
            for suffix in ("", "Off"):
                model.write(f"{prefix}BeamEmitter{color}{suffix}", {"glass": glass(not suffix)},
                            ("../machinery/lenses.png",))


if __name__ == "__main__":
    main()
