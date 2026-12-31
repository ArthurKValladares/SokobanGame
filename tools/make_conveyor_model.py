"""Build the conveyor. One repeat of the tread passes per gameplay step.

Only material 1 scrolls. Slats, seams and arrow therefore share one moving
relief map. A modeled seam on the top would stay behind as the wood moves.
"""
import numpy as np
from PIL import Image

from biome_details import field
from biome_mesh import unit
from biome_wall_materials import mix, smooth
from machinery import LAYERS, MAPS, PAINT, Model
from make_terrain_layers import save_image


def tread(size):
    v, u = (np.indices((size, size)) + .5) / size
    plank = (5*v).astype(int)
    local = 5*v - plank
    sheet = Image.open(PAINT).convert("RGB")
    marks = field(sheet, 3, size)
    grain = marks - marks.mean(axis=(0, 1))
    dab = grain[..., 0] / 38
    # A narrow bevel all the way around each slat, with softly eased corners.
    x = .38 - np.abs(u-.5)*.76
    y = .10 - np.abs(local - .5)*.2
    edge = np.minimum(x, y)
    edge = np.where(edge < .035, .035 - np.hypot(np.maximum(.035-x, 0),
                                                np.maximum(.035-y, 0)), edge)
    ridge = smooth(.001, .025, edge)
    board = (np.array([154, 89, 53]) + .44*grain +
             np.array([2, -5, 3, -3, 0])[plank, None])
    # Let the grain break up the warm brush stroke along each leading edge.
    stroke = local + .027*dab
    shade = (.25*(1-ridge) + .21*smooth(.10, .0, x) +
             .27*smooth(.54, .96, stroke))
    board = mix(board, (58, 32, 25), shade)
    glint = smooth(.034, .100, stroke)*smooth(.19, .108, stroke)
    board = mix(board, (240, 165, 88), glint*smooth(.01, .09, x)*(.23+.09*dab))
    rgb = mix((66, 42, 31), board, smooth(.001, .009, edge))
    # Rounded ivory direction marker. The arrow tip points towards -V.
    side = .65*(v-.366) - np.abs(u-.5)*.76
    base = .626-v
    distance = np.minimum.reduce((side, base, .52*(side+base) - .009, v-.379))
    marker = smooth(-.004, .004, distance)
    # Offset the soft cast shadow towards the foot of the raised arrow.
    shadow = np.minimum(side-.006, base+.011)
    rgb = mix(rgb, (42, 23, 22), .57*smooth(-.034, .009, shadow))
    ivory = field(sheet, 10, size)
    ivory = (245, 227, 190) + .47*(ivory - ivory.mean(axis=(0, 1)))
    ivory = mix(ivory, (177, 117, 65), .52*smooth(.018, .001, base))
    ivory += (10*smooth(.013, .001, side))[..., None]
    rgb = mix(rgb, ivory, marker)
    # Use the actual step heights, so wood grain, highlights and the arrow
    # don't get mistaken for grooves by a luminance-derived normal map.
    relief = (.010*ridge + .0002*dab)*smooth(0, .005, edge)
    relief += (.018-relief)*smooth(-.005, .011, distance)
    du = (np.roll(relief, -1, 1) - np.roll(relief, 1, 1)) * size/.76
    dv = (np.roll(relief, -1, 0) - np.roll(relief, 1, 0)) * size
    normal = unit(np.stack((-du, -dv, np.full_like(du, 2)), -1))
    orm = np.stack((.72+.28*np.maximum(marker, ridge), .76+.04*dab-.16*marker,
                    np.zeros_like(u)), -1)
    for layer, pixels in zip(LAYERS, (rgb, 127.5*(1+normal), 255*orm)):
        save_image(MAPS / f"tread_{layer}.png", np.clip(np.rint(pixels), 0, 255).astype(np.uint8))


def fastener(m, x):
    # Short rounded cap over a darker brass seat, fixed to the guide.
    angles = np.arange(12)*np.pi/6
    for i, (r, h, finish) in enumerate(((.060, .094, "brass_dark"),
                                        (.060, .107, "brass_dark"),
                                        (.049, .112, "brass_dark"),
                                        (.043, .120, "brass"))):
        ring = [(x+r*np.cos(a), h, 1.36*r*np.sin(a)) for a in angles]
        if i:
            for j in range(len(ring)):
                m.face(finish, [last[j-1], ring[j-1], ring[j], last[j]])
        last = ring
    m.face("stud", ring[::-1], [(.5+.5*np.cos(a), .5+.5*np.sin(a)) for a in angles[::-1]])


def conveyor():
    m = Model()
    m.box("iron_dark", (0, .034, 0), (.98, .068, 1))
    for x in (-.437, .437):
        m.box("iron", (x, .058, 0), (.126, .096, 1), .021, top="guide", flip=x < 0)
        fastener(m, x)
    # glTF -Z becomes board +Y, the unrotated model faces down.
    # Map +V towards +Z so sampling at v+time moves toward -Z.
    profile = [(-.5, .069), (-.496, .080), (-.482, .093),
               (.482, .093), (.496, .080), (.5, .069)]
    for (z0, h0), (z1, h1) in zip(profile, profile[1:]):
        m.face("tread", [(-.38, h0, z0), (-.38, h1, z1), (.38, h1, z1), (.38, h0, z0)],
               [(0, z0+.5), (0, z1+.5), (1, z1+.5), (1, z0+.5)])
    m.write("Conveyor")


if __name__ == "__main__":
    MAPS.mkdir(parents=True, exist_ok=True)
    tread(512)
    conveyor()
