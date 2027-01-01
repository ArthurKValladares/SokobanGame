// Smooth value noise for light that flows over a surface.
float energyHash(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float energyNoise(vec3 p)
{
    vec3 cell = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(mix(energyHash(cell), energyHash(cell + vec3(1, 0, 0)), f.x),
            mix(energyHash(cell + vec3(0, 1, 0)),
                energyHash(cell + vec3(1, 1, 0)), f.x), f.y),
        mix(mix(energyHash(cell + vec3(0, 0, 1)),
                energyHash(cell + vec3(1, 0, 1)), f.x),
            mix(energyHash(cell + vec3(0, 1, 1)),
                energyHash(cell + vec3(1, 1, 1)), f.x), f.y), f.z);
}

float energyCloud(vec3 p)
{
    return energyNoise(p) * 0.62 +
        energyNoise(p * 2.03 + vec3(7.1, 3.7, 1.3)) * 0.26 +
        energyNoise(p * 4.09 + vec3(1.7, 9.2, 5.4)) * 0.12;
}
