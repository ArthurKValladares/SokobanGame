#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#else
#define EXPORT extern "C"
#endif

// A single 512-square, two-sided orthographic depth buffer. All primitives
// of one model share it. Python validates index ranges and array layouts.
using std::max;
using std::min;
struct RGB {
    float r, g, b;
    RGB operator*(const RGB &c) const { return {r * c.r, g * c.g, b * c.b}; }
    RGB operator*(float t) const { return {r * t, g * t, b * t}; }
    RGB operator+(const RGB &c) const { return {r + c.r, g + c.g, b + c.b}; }
};
struct Vertex {
    float x, y, z;
    RGB rgb;
    float u, v, light;
};
static_assert(sizeof(Vertex) == 9 * sizeof(float));
struct Sample {
    float z;
    RGB c;
    int tri;
};
static std::vector<Sample> samples;
static constexpr int dim = 512;
static constexpr float emptyZ = -1e7f;
static int startTri;
EXPORT void reset() {
    samples.assign(dim * dim, Sample{emptyZ, {0, 0, 0}, -1});
    startTri = 0;
}

inline int address(float t, int w, int clamp) {
    float f = clamp ? std::clamp(t, 0.f, 1.f) : (t - std::floor(t));
    return min(w - 1, max(0, int(f * w)));
}
EXPORT void draw(const Vertex *vertex, int count, const int32_t *index, const uint8_t *texture,
                 int width, int height, int clamp) {
    for (int j = 0; j < count; ++j) {
        const auto &a = vertex[index[3 * j]];
        const auto &b = vertex[index[3 * j + 1]];
        const auto &c = vertex[index[3 * j + 2]];
        int lowx = max(0, int(min({a.x, b.x, c.x})));
        int lowy = max(0, int(min({a.y, b.y, c.y})));
        int highx = min(dim - 1, int(max({a.x, b.x, c.x})));
        int highy = min(dim - 1, int(max({a.y, b.y, c.y})));
        float bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y;
        float det = bx * cy - by * cx;
        if (std::abs(det) < 1e-7f)
            continue;
        float inv = 1 / det;
        for (int y = lowy; y <= highy; ++y) {
            float ry = y + .5f - a.y;
            for (int x = lowx; x <= highx; ++x) {
                float rx = x + .5f - a.x;
                float v = (rx * cy - ry * cx) * inv, w = (bx * ry - by * rx) * inv, u = 1 - v - w;
                if (u < -.00001f || v < -.00001f || w < -.00001f)
                    continue;
                float z = a.z * u + b.z * v + c.z * w;
                auto &sample = samples[y * dim + x];
                if (z <= sample.z)
                    continue;
                float l = a.light * u + b.light * v + c.light * w;
                RGB color = (a.rgb * u + b.rgb * v + c.rgb * w) * l;
                if (texture) {
                    int s = address(a.u * u + b.u * v + c.u * w, width, clamp);
                    int t = address(a.v * u + b.v * v + c.v * w, height, clamp);
                    auto p = texture + 3 * (t * width + s);
                    color = color * RGB{float(p[0]) / 255, float(p[1]) / 255, float(p[2]) / 255};
                }
                sample = {z, color, startTri + j};
            }
        }
    }
    startTri += count;
}
inline uint8_t channel(float f) { return uint8_t(std::clamp(255 * f + 0.5f, 0.f, 255.f)); }
// Resolve 2x2 samples to straight-alpha RGBA pixels and count the samples
// won by each triangle. The caller allocates one count per submitted triangle.
EXPORT void finish(uint8_t *rgba, int32_t *counts) {
    const int offsets[] = {1, -1, dim, -dim, dim + 1, dim - 1, -dim + 1, -dim - 1};
    for (int y = 0; y < dim; y += 2)
        for (int x = 0; x < dim; x += 2) {
            RGB col{};
            int n = 0;
            for (int i = 0; i < 4; ++i) {
                int pos = (y + i / 2) * dim + x + i % 2;
                const auto &sm = samples[pos];
                if (sm.tri < 0)
                    continue;
                counts[sm.tri]++;
                // Subtle occlusion from nearby, closer surfaces makes folds legible.
                float occ = 0;
                for (int off : offsets)
                    for (int radius : {4, 11}) {
                        int neighbor = pos + off * radius;
                        if (neighbor < 0 || neighbor >= dim * dim)
                            continue;
                        float dz = samples[neighbor].z - sm.z;
                        if (dz > radius * .65f && dz < radius * 19.f)
                            occ += std::clamp((dz / radius - .65f) * .75f, 0.f, 1.f);
                    }
                col = col + sm.c * (1 - occ * .031f);
                n++;
            }
            if (n > 0) {
                col = col * (1.f / n);
                rgba[0] = channel(col.r);
                rgba[1] = channel(col.g);
                rgba[2] = channel(col.b);
                rgba[3] = (n * 255 + 2) / 4;
            }
            rgba += 4;
        }
}
