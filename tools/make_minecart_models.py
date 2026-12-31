"""Build the painted track kit and handcar with python tools/make_minecart_models.py.

glTF axes are X, up, -south. The game scales a rail's full height to .08
but draws the cart in world units. The base corner joins north to west.
"""
from math import cos, pi, sin, tau

from machinery import Model

GAUGE = (.32, .68)
RAIL_TOP = .8
TRACK_HEIGHT = .08


def sweep(model, rings, colors, cap, end_uv=None):
    """Join matching polygon rings. The first ring faces out at the start."""
    model.face(cap, rings[0])
    for step, (a, b) in enumerate(zip(rings, rings[1:])):
        for i, paint in enumerate(colors):
            j = (i + 1) % len(a)
            uv = None
            if paint == 'rail':
                # Carry one painted strip through the whole bend.
                u0, u1 = step/(len(rings)-1), (step+1)/(len(rings)-1)
                uv = [(u0, .32), (u1, .32), (u1, .68), (u0, .68)]
            model.face(paint, [a[i], b[i], b[j], a[j]], uv=uv)
    model.face(cap, rings[-1][::-1], uv=end_uv)


def button(model, x, z, bottom, top, radius, paint='brass'):
    sides = 8 if radius < .05 else 12
    ring = [(cos(tau*i/sides), sin(tau*i/sides)) for i in range(sides)]
    stud = paint == 'brass'
    crown = .80 if sides == 8 else .89
    # Keep the painted highlight in the upper left on every brass cap.
    uv = [(.5 + .5*u, .5 - .5*v) for u, v in reversed(ring)] if stud else None
    sweep(model, [[(x + u*r, y, z + v*r) for u, v in ring] for r, y in
                  [(radius, bottom), (crown*radius, top)]],
          ['brass_dark' if stud else paint]*sides, 'stud' if stud else paint, end_uv=uv)


def track_point(r, distance, corner):
    if corner:
        angle = distance * pi/2
        return r*cos(angle), -r*sin(angle)
    return r, -distance


def rail(model, r, corner):
    # One continuous running surface through the bend. Identical cross
    # sections at the boundaries, including both highlights along the crown.
    profile = [(-.041, .34), (.041, .34), (.041, .67),
               (.030, RAIL_TOP), (-.030, RAIL_TOP), (-.041, .67)]
    steps = 10 if corner else 1
    rings = []
    for i in range(steps + 1):
        ring = []
        for offset, y in profile:
            x, z = track_point(r + offset, i/steps, corner)
            ring.append((x, y, z))
        rings.append(ring)
    sweep(model, rings, ['iron_dark', 'iron_dark', 'iron_dark', 'rail',
                         'iron_light', 'iron_dark'], 'iron')

    # A brass strap fastens the rail to the middle tie.
    x, z = track_point(r, .5, corner)
    model.box('brass_dark', (x, .769, z), (.104, .232, .105), .015,
              angle=pi/4 if corner else 0, top='brass')
    button(model, x, z, .885, 1, .030)


def sleeper(model, i, corner):
    # Taper the inner ends around the bend to keep the gaps open.
    distance = (i + .5)/3
    angle = distance*pi/2 if corner else 0
    x, z = track_point(.5, distance, corner)
    w = .033 if corner else .079
    outer = .088 if corner else .079
    profile = [(-.357, -w+.012), (-.344, -w), (.344, -outer), (.357, -outer+.014),
               (.357, outer-.014), (.344, outer), (-.344, w), (-.357, w-.012)]
    a, b = [[(x + u*cos(angle) + v*sin(angle), height, z - u*sin(angle) + v*cos(angle))
             for u, v in profile] for height in (0, .35)]
    model.face('wood_dark', a)
    for j in range(len(profile)):
        model.face('wood_dark', [a[j-1], b[j-1], b[j], a[j]])
    # Both ends span the full painted bevel, even on a tapered tie. The
    # rail shadows at U=.25 and .75 stay on the gauge when mirrored.
    along = -1 if i == 1 else 1
    across = -1 if i == 2 else 1
    uv = [(.5 + along*u/.72, .5 + across*v/(2*(w if u < 0 else outer)))
          for u, v in reversed(profile)]
    model.face('sleeper', b[::-1], uv=uv)


def track(name, corner=False, stop=False):
    model = Model()
    for i in range(3):
        sleeper(model, i, corner)
    for r in GAUGE:
        rail(model, r, corner)
    if stop:
        # Only the red enamel is luminous. The brass bezel remains legible
        # against the timber beneath when the handcar has left the stop.
        button(model, .5, -.5, .35, .69, .134, 'iron_dark')
        button(model, .5, -.5, .67, .82, .115)
        button(model, .5, -.5, .80, .97, .086, 'stop')
    model.write('MinecartRail' + name)


def wheel(model, x, z):
    radius = .082
    y = RAIL_TOP*TRACK_HEIGHT + radius
    # The wide tread straddles the rail. The proud outer hub
    # reaches nearly to the deck edge, still visible from the game camera.
    sides = 12
    profile = [(-.067, .83), (-.055, 1), (.055, 1), (.067, .83)]
    rings = [[(x+d, y + r*radius*cos(tau*i/sides), z - r*radius*sin(tau*i/sides))
              for i in range(sides)] for d, r in profile]
    sweep(model, rings, ['iron']*sides, 'iron_dark')
    outward = 1 if x > .5 else -1
    hub = x + .125*outward
    model.box('iron', (hub, y, z), (.128, .096, .112), .016)
    model.box('brass_dark', (hub + .065*outward, y, z), (.022, .060, .063), .009)


def corner_plate(model, sx, sz):
    # A quarter-round escutcheon follows the deck corner around its rivet.
    outline = [(0, .131), (0, .045), (.013, .013), (.045, 0), (.131, 0),
               (.129, .047), (.116, .084), (.084, .116), (.047, .129)]
    if sx != sz:
        outline.reverse()
    x, z = .5 - .366*sx, -.5 - .366*sz
    rings = [[(x + sx*u, h, z + sz*v) for u, v in outline] for h in (.292, .314)]
    sweep(model, rings, ['brass_dark']*len(outline), 'brass')
    button(model, x+.056*sx, z+.056*sz, .312, .335, .032)


def handcar():
    model = Model()
    for z in (-.27, -.73):
        model.box('iron_dark', (.5, .164, z), (.603, .094, .092), .012)
        for x in GAUGE:
            wheel(model, x, z)
    model.box('iron_dark', (.5, .241, -.5), (.786, .105, .790), .047)
    # The three boards run along the track, with dark seams and a narrow
    # iron lip around the deck. Only the central lens takes the link color.
    for x, paint in ((.25, 'green'), (.5, 'green_light'), (.75, 'green')):
        model.box('green', (x, .282, -.5), (.741, .047, .246), .015,
                  angle=pi/2, top=paint, flip=x > .5)
    for sx in (-1, 1):
        for sz in (-1, 1):
            corner_plate(model, sx, sz)
    button(model, .5, -.5, .305, .319, .078)
    button(model, .5, -.5, .317, .335, .050, 'link')
    model.write('MinecartHandcar')


if __name__ == '__main__':
    track('Straight')
    track('Corner', corner=True)
    track('Stop', stop=True)
    handcar()
