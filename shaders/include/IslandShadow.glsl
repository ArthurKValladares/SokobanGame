#ifndef SOKOBAN_ISLAND_SHADOW_GLSL
#define SOKOBAN_ISLAND_SHADOW_GLSL

// The island's shadow on the sea of cloud under it: where the board stands
// between the sun and the clouds, softened, as a grid of nodes the frame
// brings. islandShadowLanes in IslandShadow.hpp fills the grid and says what
// it is laid over and why the shadow's plane is not the cloud bank's;
// islandShadowCover and islandShadowAlongRay there are the CPU references
// for the functions of the same names, and island_shadow holds the two
// numbers below to that file's.
//
// Requires SceneFrame.glsl.
const int islandShadowGridWidth = 48;
const int islandShadowGridHeight = 32;

// A node, zero past the grid: there is no island there.
float islandShadowNode(ivec2 node)
{
    if (any(lessThan(node, ivec2(0))) ||
        node.x >= islandShadowGridWidth || node.y >= islandShadowGridHeight) {
        return 0.0;
    }
    // A node is a byte, four to a word and four words to a lane.
    int index = node.y * islandShadowGridWidth + node.x;
    uint word = frame.islandShadowGrid[index >> 4][(index >> 2) & 3];
    return float((word >> uint(8 * (index & 3))) & 0xffu) * (1.0 / 255.0);
}

// How much of the sun the island keeps from a place on height zero, the
// place of a point being where the sun ray through it comes down: zero in
// the open, one well under the island.
float islandShadowCover(vec2 place)
{
    // In nodes, a node's centre on a whole number.
    vec2 grid = (place - frame.islandShadowArea.xy) * frame.islandShadowArea.z
        - 0.5;
    if (any(lessThan(grid, vec2(-1.5))) ||
        grid.x > float(islandShadowGridWidth) + 0.5 ||
        grid.y > float(islandShadowGridHeight) + 0.5) {
        return 0.0;
    }
    // The nearest node and the one to each side of it, weighed by the
    // quadratic B-spline: smooth across every node, with no crease where
    // the nearest node changes.
    vec2 nearest = floor(grid + 0.5);
    vec2 from = grid - nearest;
    vec2 weights[3] = vec2[](
        0.5 * (0.5 - from) * (0.5 - from),
        0.75 - from * from,
        0.5 * (0.5 + from) * (0.5 + from));
    ivec2 corner = ivec2(nearest) - 1;
    float cover = 0.0;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            cover += weights[x].x * weights[y].y *
                islandShadowNode(corner + ivec2(x, y));
        }
    }
    return cover;
}

// The same for what a ray from `eye` shows of the sky: the place of the
// point where the ray meets the plane the shadow is drawn on. Zero when
// the frame has no island shadow.
float islandShadowAlongRay(vec3 eye, vec3 ray)
{
    float plane = frame.islandShadowPlane.z;
    if (frame.islandShadowArea.w <= 0.0 || ray.z >= -0.001 || eye.z <= plane) {
        return 0.0;
    }
    vec3 on = eye + ray * ((plane - eye.z) / ray.z);
    return islandShadowCover(on.xy + plane * frame.islandShadowPlane.xy);
}

#endif
