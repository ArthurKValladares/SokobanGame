"""Build the gameplay fence. Its unit box fits the narrow edge pick volume.

Run with python tools/make_edge_fence.py. The decorative wood kit is separate.
"""
from make_energy_plate_models import OUTPUT_DIRECTORY, Primitive, material, write_glb


def fence():
    materials = {
        "Iron": material("Blue-black forged iron", (.034, .047, .063), .48, .42),
        "Bronze": material("Aged bronze", (.39, .145, .046), .38, .48),
        "Brass": material("Polished brass edging", (.92, .53, .18), .48, .34),
    }
    meshes = {name: Primitive() for name in materials}

    def section(x, width, depth):
        # Clockwise on the board. Scale depth into the 0.10-tile hit box.
        a, b = width / 2, depth / 2
        bevel = min(a, b) * .42
        return [(x + u, .5 + v * 10) for u, v in (
            (-a + bevel, -b), (a - bevel, -b), (a, -b + bevel), (a, b - bevel),
            (a - bevel, b), (-a + bevel, b), (-a, b - bevel), (-a, -b + bevel))]

    def part(name, x, width, depth, bottom, top, taper=1):
        mesh = meshes[name]
        lower = section(x, width, depth)
        upper = section(x, width * taper, depth * taper)
        mesh.fan((x, .5), lower, bottom, False)
        mesh.fan((x, .5), upper, top, True)
        for i, p in enumerate(lower):
            j = (i + 1) % len(lower)
            q = lower[j]
            mesh.quad((*p, bottom), (*q, bottom), (*upper[j], top), (*upper[i], top),
                      (q[1] - p[1], p[0] - q[0], 0))

    # Paired end pillars meet at the tile corners. Stepped collars and cap
    # bevels catch the light from overhead, even at puzzle-camera distance.
    for x in (.05, .95):
        part("Bronze", x, .078, .078, 0, .91)
        part("Iron", x, .10, .10, 0, .12)
        part("Brass", x, .10, .10, .12, .16, .82)
        part("Iron", x, .09, .09, .76, .81)
        part("Brass", x, .10, .10, .90, .94)
        part("Bronze", x, .10, .10, .94, 1, .45)

    for z in (.10, .80):
        part("Bronze", .5, .86, .064, z, z + .070)
        part("Brass", .5, .86, .068, z + .070, z + .092)

    # Six pickets leave a clear sightline through the centre of the edge.
    for i in range(6):
        x = .175 + i * .13
        part("Iron", x, .037, .037, .19, .805)
        part("Iron", x, .048, .048, .892, .922)
        part("Iron", x, .048, .048, .922, .985, .18)

    write_glb(OUTPUT_DIRECTORY / "edge_fence.glb", meshes, materials,
              generator="tools/make_edge_fence.py")


if __name__ == "__main__":
    fence()
