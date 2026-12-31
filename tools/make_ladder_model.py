#!/usr/bin/env python3
"""Build the repeating, north-edge ladder. One unit of rise per section."""

from make_lock_plate_model import rounded
from make_turret_model import lathe
from painted_props import PaintedModel


def stile(model, x):
    # Carry both the octagonal section and its grain through the joint. The
    # change in grain direction halfway up is covered by the iron collar.
    def profile(height):
        return rounded((x-.066, .040, x+.066, .178), .019, height, steps=1)

    bottom, middle, top = profile(0), profile(.5), profile(1)
    model.face("wood_dark", bottom[::-1])
    model.face("wood_light", top)
    for lower, upper, u0, u1 in ((bottom, middle, 0, 1), (middle, top, 1, 0)):
        for i in range(len(lower)):
            a, b = lower[i-1], lower[i]
            v = .5 * (1 - abs(a[0]-b[0]) - abs(a[2]-b[2]))
            model.face("wood_light", [a, b, upper[i], upper[i-1]],
                       [(u0, v), (u0, 1-v), (u1, 1-v), (u1, v)])
    model.box("iron", (x, .5, -.109), (.144, .078, .151), .012,
              top="iron_light")


def main():
    model = PaintedModel()
    for x in (.215, .785):
        stile(model, x)

    # Equal 1/3-tile spacing holds across the seam. The ferrules wrap the
    # ends of the rungs and the heads of the pins face south, into the tile.
    birch = model.tint("Birch", "birch", (.69, .83, 1))
    for height in (1/6, 1/2, 5/6):
        model.box(birch, (.5, height, -.135), (.54, .084, .112), .014)
        for x in (.257, .743):
            model.box("iron", (x, height, -.137), (.065, .105, .133), .011,
                      top="iron_light")
            lathe(model, (x, height, 0), "front", [
                (-.220, .012, "iron"), (-.217, .016, "iron_light"),
                (-.208, .022, "iron"), (-.20, .022, "iron_dark")
            ], 8, cap="iron")
    model.write("Ladder")


if __name__ == "__main__":
    main()
