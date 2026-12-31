"""Build the lift deck with python tools/make_elevator_model.py.

glTF axes are X, up, -south. The game fits the model to a 1 x .08 x 1
tile, with the heads of the rivets at the rider's feet.
"""
from itertools import product

from machinery import Model
from make_minecart_models import button


def join(model, paint, bottom, top):
    for i in range(len(top)):
        model.face(paint, [bottom[i-1], top[i-1], top[i], bottom[i]])


def tray(model):
    # Rounded iron rim with a rolled edge. A pair of timber runners can be
    # seen underneath from a low angle as the lift ascends.
    for x in (-.31, .31):
        model.box('wood_dark', (x, .012, 0), (.14, .024, .986), .006)

    def rim(r, y):
        ring = []
        for x, z in ((0, -1), (1, 0), (0, 1), (-1, 0)):
            for offset in (-.45, .45):
                ring.append((x*r - z*offset, y, z*r + x*offset))
            d = .45 + .7071*(r-.45)
            ring.append((d*(x-z), y, d*(z+x)))
        return ring

    bottom = rim(.49, .019)
    lower = rim(.50, .027)
    upper = rim(.50, .057)
    lip = rim(.491, .065)
    model.face('iron_dark', bottom)
    join(model, 'iron_dark', bottom, lower)
    join(model, 'iron_dark', lower, upper)
    join(model, 'iron', upper, lip)
    model.face('iron', lip[::-1])


def corner(model, sx, sz):
    # Each brass shoe is mitred down the diagonal. The two halves meet
    # exactly, including the recessed bed for the luminous L.
    def arm(flipped, y, start, end, width, radius):
        a, b = start, start + width
        bevel = min(.008, radius)
        points = [(a+.293*radius, a+.293*radius), (a+radius, a),
                  (end-bevel, a), (end, a+bevel), (end, b-bevel),
                  (end-bevel, b), (b, b)]
        if flipped:
            points = [(v, u) for u, v in points]
        if flipped == (sx == sz):
            points.reverse()
        return [(sx*(.5-u), y, sz*(.5-v)) for u, v in points]

    for flipped in (False, True):
        lower = arm(flipped, .064, .015, .192, .081, .034)
        edge = arm(flipped, .073, .015, .192, .081, .034)
        face = arm(flipped, .077, .020, .187, .071, .029)
        for i in range(1, len(face)):
            model.face('brass_dark', [lower[i-1], edge[i-1], edge[i], lower[i]])
            model.face('brass', [edge[i-1], face[i-1], face[i], edge[i]])
        model.face('brass', face[::-1])

        recess = arm(flipped, .0775, .036, .149, .039, .013)
        light = arm(flipped, .078, .043, .142, .025, .006)
        model.face('iron_dark', recess[::-1])
        model.face('link', light[::-1], [(.5+x, .5-z) for x, _, z in light[::-1]])

    for u, v in ((.0555, .166), (.166, .0555)):
        button(model, sx*(.5-u), sz*(.5-v), .077, .08, .015)


def elevator():
    model = Model()
    tray(model)
    # Four broad horizontal boards. Dark edges meet in the narrow seams.
    model.box('wood_dark', (0, .063, 0), (.944, .006, .944))
    for i in range(4):
        z = (i - 1.5)*.235
        model.box('wood_dark', (0, .063, z), (.938, .018, .226), .008,
                  top='wood', flip=i in (1, 2))
    for sx, sz in product((-1, 1), repeat=2):
        corner(model, sx, sz)
    model.write('ElevatorPlatform')


if __name__ == '__main__':
    elevator()
