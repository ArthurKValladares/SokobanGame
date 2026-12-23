"""Coarsen wall panels while retaining the complete original grid at joins."""


def panels(across, heights, joined):
    """Yield outward lattice faces and their side (None for the cap).

    A dense border and a coarse interior meet in the same row of cells.
    Triangulate just the transition cells. Use an interior spoke when two
    dense edges meet, so no face ever connects three points of a join.
    """
    n, m = across[-1], heights[-1]

    def panel(side, rows, key, dense):
        for x, x1 in zip(across, across[1:]):
            for y, y1 in zip(rows, rows[1:]):
                a, b, c, d = key(x, y), key(x1, y), key(x1, y1), key(x, y1)
                edges = [
                    [key(t, y) for t in range(x+1, x1)] if y == 0 and dense[0] else [],
                    [key(x1, t) for t in range(y+1, y1)] if x1 == n and dense[1] else [],
                    [key(t, y1) for t in range(x1-1, x, -1)] if y1 == rows[-1] and dense[2] else [],
                    [key(x, t) for t in range(y1-1, y, -1)] if x == 0 and dense[3] else [],
                ]
                if not any(edges):
                    yield side, (a, b, c, d)
                    continue
                ring = [a, *edges[0], b, *edges[1], c, *edges[2], d, *edges[3]]
                if sum(map(bool, edges)) == 1:
                    # Fan from a corner opposite the subdivided edge.
                    pivot = (a, b, c, d)[(next(i for i, e in enumerate(edges) if e) + 2) % 4]
                    i = ring.index(pivot)
                    ring = ring[i:] + ring[:i]
                    for b, c in zip(ring[1:], ring[2:]):
                        yield side, (pivot, b, c)
                else:
                    center = key((x+x1)//2, (y+y1)//2)
                    for a, b in zip(ring, ring[1:] + ring[:1]):
                        yield side, (center, a, b)

    # Local horizontal runs follow the painter's increasing X or Y axis.
    for side in range(4):
        if side in joined:
            continue
        lo, hi = (3, 1) if side % 2 == 0 else (0, 2)
        fixed = n if side in (1, 2) else 0

        def key(t, z):
            return (fixed, t, z) if side % 2 else (t, fixed, z)

        for i, face in panel(side, heights, key, (False, hi in joined, False, lo in joined)):
            yield i, face[::-1] if side in (2, 3) else face
    yield from panel(None, across, lambda i, j: (i, j, m), [i in joined for i in range(4)])
