#version 460
#extension GL_GOOGLE_include_directive : require

// Every particle of the weather, from its number and the time. Nothing is
// kept between frames.
#include "Weather.glsl"
#include "WeatherParticle.glsl"

layout(location = 0) out vec2 outCorner;
layout(location = 1) out float outAlpha;
layout(location = 2) out float outDistance;
layout(location = 3) out float outSeed;
layout(location = 4) out float outLight;
layout(location = 5) flat out float outGround;

const float tau_ = 6.2831853;

int kind;
bool shadowPass;
vec2 viewScale;

vec3 swayed(vec3 start, vec3 velocity, float time, float i, float b)
{
    vec3 p = start + velocity * time;
    float f = 0.8 + 0.9 * b;
    float sway = pc.motion.z;
    p.xy += sway * vec2(sin(time * f * 1.7 + i), cos(time * f * 1.3 + i * 2.0));
    p.z += sway * 0.28 * sin(time * f * 3.4 + i);
    return p;
}

void place(vec3 p, vec3 across, vec3 up, vec2 corner, float size)
{
    vec4 clip = frame.clipFromWorld * vec4(p + (across * corner.x + up * corner.y) * size, 1.0);
    outDistance = clip.w;
    gl_Position = vec4(clip.xy / clip.w, 0.0, 1.0);
}

// A line between two places, no thinner than about a pixel: what is thinner
// fades instead.
void placeLine(vec4 from, vec4 to, vec2 corner, float width, float thinnest, float faintest)
{
    vec2 a = from.xy / from.w * viewScale;
    vec2 b = to.xy / to.w * viewScale;
    vec2 along = normalize(b - a + 1e-6);
    vec2 aside = vec2(-along.y, along.x);
    outAlpha *= clamp(width / thinnest, faintest, 1.0);
    float t = corner.y * 0.5 + 0.5;
    outDistance = mix(from.w, to.w, t);
    gl_Position = vec4((mix(a, b, t) + aside * corner.x * max(width, thinnest)) / viewScale, 0.0, 1.0);
}

// Places in the box stay where they are in the world when the box moves.
vec2 boxPlace(vec2 share)
{
    return frame.weather.box.xy +
        frame.weather.box.zw * fract(share - frame.weather.box.xy / frame.weather.box.zw);
}

void main()
{
    kind = int(pc.kindAndShadow.x + 0.5);
    shadowPass = pc.kindAndShadow.y > 0.5;
    vec2 pixels = frame.weather.targetSizes.zw;
    viewScale = vec2(pixels.x / pixels.y, 1.0);
    float time = weatherTime;
    float ground = groundHeight;
    vec4 land = frame.weather.land;
    vec4 focus = frame.weather.focus;
    vec2 low = frame.weather.box.xy;
    vec2 extent = frame.weather.box.zw;

    float i = float(gl_InstanceIndex) + pc.kindAndShadow.z * 1000.0;
    float a = hash1(i);
    float b = hash1(i + 0.37);
    float c = hash1(i + 0.71);
    float e = hash1(i + 0.13);
    outSeed = e;
    outAlpha = pc.shape.z * min(1.0, 0.6 + weatherAmount * 0.5);
    outLight = 1.0;
    outGround = -99.0;
    outDistance = 0.0;
    gl_Position = vec4(3.0, 3.0, 3.0, 1.0);

    const int order[6] = int[6](0, 1, 2, 2, 1, 3);
    int vertex = order[gl_VertexIndex % 6];
    int part = gl_VertexIndex / 6;
    vec2 corner = vec2(vertex & 1, vertex >> 1) * 2.0 - 1.0;
    outCorner = corner;

    mat4 view = frame.clipFromWorld;
    vec3 right = normalize(vec3(view[0].x, view[1].x, view[2].x));
    vec3 up = vec3(view[0].y, view[1].y, view[2].y);
    float focalLength = length(up);
    up = normalize(up - right * dot(right, up));

    float pace = 0.75 + 0.5 * c;
    float fall = pc.motion.x;
    float drift = pc.motion.y;
    float sway = pc.motion.z;
    float rest = pc.motion.w;
    float top = pc.range.x;
    float bottom = pc.range.y;
    float size = pc.shape.x * (0.65 + 0.7 * b);
    vec3 across = right;
    vec3 upward = up;
    vec3 normal = vec3(0.0, 0.0, 1.0);
    vec3 p;
    float landed = 0.0;

    if (kind == firefly) {
        vec4 light = frame.weather.lights[min(gl_InstanceIndex, 23)];
        p = light.xyz;
        outAlpha *= min(1.0, light.w);
        size = pc.shape.x;
    } else if (kind == dustDevil) {
        float g = pow(a, 0.75);
        vec2 middle = vec2(mix(focus.x + 1.2, focus.z - 1.2, 0.5 + 0.42 * sin(time * 0.11)),
            focus.y + 0.95 + 0.3 * sin(time * 0.23));
        float radius = (0.10 + 0.62 * g * g) * (0.7 + 0.5 * b);
        float turn = time * (6.0 - 3.4 * g) * (0.8 + 0.4 * c) + i;
        p = vec3(middle + radius * vec2(cos(turn), sin(turn)) +
            0.24 * g * vec2(sin(time * 0.9 + g * 3.0), cos(time * 0.7 + g * 2.0)), ground + 0.03 + g * 2.3);
        outAlpha *= smoothstep(1.0, 0.5, g);
        if (e > 0.86) {
            // The skirt it stirs up.
            float skirt = 0.35 + 0.5 * b;
            p = vec3(middle + skirt * vec2(cos(turn * 0.7), sin(turn * 0.7)), ground + 0.04 + 0.1 * c);
        }
    } else if (kind == grain || kind == ember || kind == dandelionSeed || kind == glint || kind == dust) {
        // Carried by the air, round and round the box.
        float height = top - bottom;
        p.xy = boxPlace(vec2(a, b) + windDrift * drift * pace / extent);
        p.z = ground + bottom + height * fract(hash1(i + 0.91) - fall * pace * time / height);
        float z = (p.z - ground - bottom) / height;
        vec2 edge = min(p.xy - low, low + extent - p.xy);
        outAlpha *= smoothstep(0.0, 0.12, z) * smoothstep(1.0, 0.8, z) * smoothstep(0.0, 1.4, min(edge.x, edge.y));
        float phase = time * (0.6 + e) + i;
        p.xy += sway * vec2(sin(phase), cos(phase * 0.83 + 2.0));
        p.z += sway * 0.3 * sin(phase * 1.7);
        float on = 1.0 - smoothstep(-0.5, 0.5, landDistance(p.xy));
        if (kind != ember && kind != glint) {
            if (kind == dust) {
                float gust = gustAt(p.xy, time);
                outAlpha *= gust * gust * mix(0.3, 1.0, on);
            }
            // Up and over what is in the way.
            p.z += on * (smoothTopAt(p.xy) - ground) * exp(-max(p.z - ground, 0.0) * 0.35);
            if (kind == grain) {
                outAlpha *= mix(1.0, 0.12, on * smoothstep(0.0, 0.4, topAt(p.xy - windDirection * 0.9) - p.z));
            }
        }
    } else if (kind == debris) {
        // Lies on the ground until a gust takes it, hops and rolls along, and
        // lies down again.
        float period = 4.4 + 2.8 * c;
        float cycle = time / period + a;
        float id = floor(cycle);
        float since = (cycle - id) * period;
        vec2 least = max(land.xy - 0.3, low);
        vec2 room = min(land.zw + 0.3, low + extent) - least;
        vec2 start = least + room * fract(vec2(hash1(i + id * 1.31), hash1(i + id * 2.17 + 0.5)) - least / room);
        float gust = gustAt(start, time - since + 0.9);
        float floor_ = topAt(start);
        if (isWater(start) || abs(floor_ - ground) > 0.3 || gust < 0.4) {
            return;
        }
        float way = clamp((since - 0.9) / (period - 1.7), 0.0, 1.0);
        float hops = 2.0 + floor(hash1(i + id * 3.7) * 2.99);
        float u = way * hops;
        float far = drift * (0.2 + windStrength) * (period - 1.7) * (0.4 + 0.6 * gust);
        float gone = way - 0.5 * sin(tau_ * u) / (tau_ * hops);
        float hop = pow(abs(sin(0.5 * tau_ * u)), 0.8) * (0.15 + 0.65 * hash1(i + id * 5.1 + floor(u))) *
            gust * (0.5 + windStrength);
        vec2 side = vec2(-windDirection.y, windDirection.x);
        p.xy = start + windDirection * far * gone + side * 0.22 * (sin(u * 2.3 + i) - sin(i));
        p.z = smoothTopAt(p.xy) + 0.02 + hop + 0.3 * smoothstep(-0.1, 0.8, landDistance(p.xy)) * way;
        outAlpha *= smoothstep(0.0, 0.4, since) * smoothstep(period, period - 0.8, since);
        landed = way <= 0.0 || way >= 1.0 ? 1.0 : 0.0;
        // It trembles before it goes.
        float roll = tau_ * floor(far * 0.7 + 1.0) * gone + (way <= 0.0
            ? 0.16 * gust * sin(time * 21.0 + i) * smoothstep(0.2, 0.9, since) : 0.0);
        float yaw = a * tau_ + u * 0.9 * (b - 0.5);
        vec3 x = normalize(vec3(cos(yaw), sin(yaw), 0.5 * hop * sin(u * 4.0 + i)));
        vec3 y = normalize(cross(cross(x, vec3(-sin(yaw), cos(yaw), 0.0)), x));
        normal = cross(x, y) * cos(roll) + y * sin(roll);
        across = x * (e < 0.5 ? 1.0 : e < 0.72 ? 0.9 : 0.62);
        upward = cross(normal, x) * (e < 0.5 ? 0.085 : e < 0.72 ? 0.17 : 0.40);
    } else {
        // Falls until it lands on something, or on past the island.
        float speed = fall * pace;
        float whole = (top - bottom) / speed;
        float period = whole + rest;
        float cycle = time / period + a;
        float id = floor(cycle);
        float since = (cycle - id) * period;
        vec3 velocity = vec3(windDirection * windStrength * drift * pace, -speed);
        vec2 aim = boxPlace(vec2(hash1(i + id * 1.31), hash1(i + id * 2.17 + 0.5)));
        vec3 start = vec3(aim - velocity.xy * (top / speed), ground + top);
        float landing = top / speed;
        float height = 0.0;
        for (int j = 0; j < 4; ++j) {
            height = topAt(swayed(start, velocity, landing, i, b).xy);
            if (height < 0.3) {
                break;
            }
            landing = (ground + top - height) / speed;
        }
        bool lands = height > 0.3;
        if (!lands) {
            landing = whole;
        }
        if (kind == splash) {
            float age = (since - landing) / 0.24;
            if (!lands || age < 0.0 || age > 1.0 || c > 0.55) {
                return;
            }
            p = swayed(start, velocity, landing, i, b);
            p.z = height + 0.025;
            outAlpha *= (1.0 - age) * (1.0 - weatherClear * 0.4 * overBoard(p));
            place(p, vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), corner, pc.shape.x * (0.35 + 0.65 * age));
            return;
        }
        if (since > landing) {
            landed = (since - landing) / (lands ? max(rest, 0.01) : 1.0);
            if (landed >= 1.0 || kind == raindrop || !lands) {
                return;
            }
        }
        p = swayed(start, velocity, min(since, landing), i, b);
        if (landed > 0.0) {
            p.z = height + 0.03;
            if (isWater(p.xy)) {
                p.xy += windDirection * windStrength * 0.35 * (since - landing);
            }
            outAlpha *= kind == flake ? 1.0 - smoothstep(0.0, 0.5, landed) : smoothstep(1.0, 0.75, landed);
        }
        outAlpha *= smoothstep(0.0, 0.6, since) * smoothstep(ground + bottom, ground + bottom + 4.0, p.z);
        if (kind == raindrop) {
            vec3 tail = p - normalize(velocity) * pc.shape.y * (0.6 + 0.8 * b);
            vec4 head = frame.clipFromWorld * vec4(p, 1.0);
            vec4 end = frame.clipFromWorld * vec4(tail, 1.0);
            if (shadowPass || head.w < 1.0 || end.w < 1.0) {
                return;
            }
            outAlpha *= (1.0 - weatherClear * 0.8 * overBoard(p)) * smoothstep(3.0, 8.0, head.w);
            outLight = mix(0.72, 1.08, sunReaches(p));
            placeLine(head, end, corner, pc.shape.x * 2.6 / head.w, 1.1 / pixels.y, 0.35);
            return;
        }
    }

    if (kind == leaf || kind == petal || kind == ashFlake) {
        // Tumbles as it falls, and lies nearly flat once it has landed.
        float roll = landed > 0.0 ? 0.25 * (e - 0.5) : time * (1.1 + 1.6 * e) + i;
        float yaw = a * tau_;
        vec3 x = vec3(cos(yaw), sin(yaw), 0.0);
        vec3 y = vec3(-sin(yaw), cos(yaw), 0.0);
        if (landed <= 0.0) {
            float turn = time * (0.7 + 0.9 * b) + i * 2.0;
            x = normalize(x * cos(turn) + y * sin(turn));
            y = cross(vec3(0.0, 0.0, 1.0), x);
        }
        normal = normalize(vec3(0.0, 0.0, cos(roll)) + y * sin(roll));
        across = x;
        upward = cross(normal, x);
    }

    if (shadowPass) {
        // Where the sun puts its shadow: down the ray to what is there.
        if (kind == firefly || kind == ember || kind == glint) {
            return;
        }
        vec2 slope = towardSun.xy / towardSun.z;
        float height = topAt(p.xy - slope * (p.z - ground));
        vec2 spot = p.xy - slope * (p.z - height);
        height = topAt(spot);
        if (height < 0.3 || p.z < height - 0.05 || sunReaches(vec3(spot, height + 0.12)) < 0.5) {
            return;
        }
        float above = p.z - height;
        outGround = height;
        outAlpha = min(outAlpha, 1.0) * pc.kindAndShadow.w * exp(-above * 0.42);
        size *= 1.0 + above * 0.16;
        if (kind == flake || kind == dandelionSeed || kind == dustDevil) {
            across = vec3(1.0, 0.0, 0.0);
            upward = vec3(0.0, 1.0, 0.0);
        } else {
            across.z = 0.0;
            upward.z = 0.0;
        }
        p = vec3(spot, height + 0.015);
    }

    vec4 clip = frame.clipFromWorld * vec4(p, 1.0);
    if (clip.w < 1.0) {
        return;
    }
    if (shadowPass) {
        outAlpha *= 1.0 - weatherClear * 0.6;
    } else {
        outAlpha *= smoothstep(4.0, 9.0, clip.w) *
            (1.0 - weatherClear * (landed > 0.0 ? 0.3 : 0.75) * overBoard(p));
        if (kind != firefly) {
            // Out of focus close to the eye.
            float near = max(0.0,
                length(eyePosition - vec3((focus.xy + focus.zw) * 0.5, ground)) / clip.w - 1.12);
            size *= 1.0 + min(near, 0.8) * 1.1;
            outAlpha /= 1.0 + near * (kind == dandelionSeed ? 6.0 : 2.4);
        }
    }
    float seen = size * focalLength * pixels.y * 0.5 / clip.w;
    if (seen < 1.1) {
        outAlpha *= max(seen / 1.1, 0.25);
        size *= 1.1 / seen;
    }
    bool thin = kind == leaf || kind == petal || kind == ashFlake || kind == debris;
    outLight = kind == ember || kind == firefly || kind == glint ? 1.0
        : mix(0.60, 1.06, sunReaches(p + vec3(0.0, 0.0, 0.04))) *
            (thin ? 0.70 + 0.42 * abs(dot(normal, towardSun)) : 1.0);

    if (kind == grain && !shadowPass) {
        vec3 streak = normalize(vec3(windDirection * windStrength * drift, -fall) + 1e-4) *
            pc.shape.y * (0.6 + 0.8 * b);
        vec4 end = frame.clipFromWorld * vec4(p - streak, 1.0);
        if (end.w >= 1.0) {
            placeLine(clip, end, corner, pc.shape.x * 2.6 / clip.w, 1.1 / pixels.y, 1.0);
        }
        return;
    }
    if (kind == dandelionSeed && !shadowPass) {
        // A cone of fine hairs on a stalk, with the seed hanging under it.
        float phase = time * (0.5 + 0.4 * b) + i;
        vec3 axis = normalize(vec3(windDirection * (0.15 + 0.5 * windStrength), 1.0) +
            0.42 * vec3(sin(phase), cos(phase * 0.83 + 1.0), 0.0));
        vec3 x = normalize(cross(axis, vec3(0.31, 0.93, 0.17)));
        vec3 y = cross(axis, x);
        if (part == 20) {
            outSeed = 0.3;
            outAlpha *= 0.13;
            place(p + axis * size * 0.42, x, y, corner, size * 0.86);
            return;
        }
        vec3 from = p;
        vec3 to;
        float width = 0.1375 * size;
        if (part < 18) {
            float hair = float(part);
            float around = tau_ * (hair + 0.5 * hash1(i + hair)) / 18.0 + time * 0.35 * (b - 0.5) + i;
            float lift = 0.30 + 0.42 * hash1(i * 1.7 + hair);
            to = p + ((cos(around) * x + sin(around) * y) * cos(lift) + axis * sin(lift)) *
                size * (0.86 + 0.28 * hash1(i + hair * 2.3));
            outSeed = 0.0;
            outAlpha *= 0.60;
        } else if (part == 18) {
            to = p - axis * size * 1.45;
            outSeed = 0.5;
            outAlpha *= 0.75;
            width *= 1.1;
        } else {
            from = p - axis * size * 1.4;
            to = p - axis * size * 1.95;
            outSeed = 1.0;
            width *= 3.2;
        }
        placeLine(frame.clipFromWorld * vec4(from, 1.0), frame.clipFromWorld * vec4(to, 1.0), corner,
            width * focalLength / clip.w, 1.15 / pixels.y, 0.45);
        return;
    }
    if (kind == ember) {
        outAlpha *= 0.65 + 0.35 * sin(time * (5.0 + 4.0 * c) + i);
    } else if (kind == glint) {
        outAlpha *= pow(max(0.0, sin(time * (0.5 + 0.6 * c) + a * tau_)), 6.0);
    }
    place(p, across, upward, corner, size);
}
