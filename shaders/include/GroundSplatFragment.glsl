#ifndef GROUND_RIM_WALL_WEIGHTS
#define GROUND_RIM_WALL_WEIGHTS draw.passData[3]
#endif

// Ground splatting: RGBA channels weight texture0 through texture3,
// normalized before blending, then applies the same lighting,
// shadowing, grid overlay, and editor-preview dithering as the standard tile
// shader so splatted ground sits seamlessly beside every other surface.
//
// Material UVs are world-grid based (one texture repeat spans
// GROUND_UV_TILES tiles), so the pattern is continuous across adjacent tiles
// and stable while the camera moves. Splat UVs are region-local so each
// composed-overworld screen can own an independent paint map.

layout(set = 0, binding = 0) uniform sampler2D shadowMap;
layout(set = 1, binding = 0) uniform sampler2D modelTextures[];
layout(set = 0, binding = 8) uniform samplerCubeArray pointShadowMaps;

layout(location = 0) in vec4 inShadowPosition;
layout(location = 1) in float inFaceCoordU;
layout(location = 2) in float inFaceCoordV;
layout(location = 3) in vec3 inNormal;
layout(location = 6) in vec3 inWorldPosition;
layout(location = 7) flat in uint inDrawInstance;
layout(location = 0) out vec4 outColor;

#include "AmbientMask.glsl"

#include "DrawInstance.glsl"

#define draw drawInstances.instances[inDrawInstance]

#include "SceneFrame.glsl"

#include "RockScratches.glsl"
#include "GroundSeams.glsl"

// The splat region's world origin is carried in draw.passData[1].yz. Using
// world positions keeps both paint and tiled materials continuous across rim
// subpatches.

// One texture repeat spans this many board tiles. Larger = coarser detail.
// This applies to the tiling grass/rock material layers only.
const float GROUND_UV_TILES = 4.0;

// The splat map does NOT tile: one map covers one screen's board exactly, so
// that painting a spot in the editor affects only that spot. Its coverage is
// derived from its own dimensions: maps are authored at exactly
// GROUND_SPLAT_TEXELS_PER_TILE texels per board tile, so
// textureSize / texelsPerTile is the board size in tiles. Changing this
// constant means regenerating every map (tools/make_ground_textures.py).
const float GROUND_SPLAT_TEXELS_PER_TILE = 32.0;

float bayer8x8(ivec2 pixel)
{
    const float thresholds[64] = float[64](
         0.0, 48.0, 12.0, 60.0,  3.0, 51.0, 15.0, 63.0,
        32.0, 16.0, 44.0, 28.0, 35.0, 19.0, 47.0, 31.0,
         8.0, 56.0,  4.0, 52.0, 11.0, 59.0,  7.0, 55.0,
        40.0, 24.0, 36.0, 20.0, 43.0, 27.0, 39.0, 23.0,
         2.0, 50.0, 14.0, 62.0,  1.0, 49.0, 13.0, 61.0,
        34.0, 18.0, 46.0, 30.0, 33.0, 17.0, 45.0, 29.0,
        10.0, 58.0,  6.0, 54.0,  9.0, 57.0,  5.0, 53.0,
        42.0, 26.0, 38.0, 22.0, 41.0, 25.0, 37.0, 21.0);
    ivec2 wrapped = pixel & ivec2(7);
    return (thresholds[wrapped.y * 8 + wrapped.x] + 0.5) / 64.0;
}

void applyEditorPreviewDither()
{
    if (draw.materialOptions.w >= 0.0) {
        return;
    }

    const float pixelScale = 2.0;
    const float coverage = 0.56;
    ivec2 ditherPixel = ivec2(floor(gl_FragCoord.xy / pixelScale));
    if (bayer8x8(ditherPixel) >= coverage) {
        discard;
    }
}

// Whether this face shows the board's grid at all.
bool gridShown()
{
    return draw.gridColor.a > 0.0 && draw.shadowOptions.w > 0.0 &&
        draw.materialOptions.y > 0.0 && draw.materialOptions.z > 0.0;
}

// The grid as plain lines, which is how a frame that asks for no seams gets
// it. Where the seams are drawn they are the grid, and this is zero.
float gridMask()
{
    if (!gridShown() || frame.groundSeamShape.x > 0.0) {
        return 0.0;
    }

    vec2 faceCoord = inWorldPosition.xy;
    vec2 wrapped = fract(faceCoord);
    vec2 distanceToLine = min(wrapped, 1.0 - wrapped);
    vec2 coordPerPixel = max(fwidth(faceCoord), vec2(0.00001));
    vec2 halfWidth = coordPerPixel * draw.shadowOptions.w * 0.5;
    vec2 feather = coordPerPixel;
    vec2 line = 1.0 - smoothstep(halfWidth, halfWidth + feather, distanceToLine);
    return max(line.x, line.y) * draw.gridColor.a;
}

#include "DirectionalShadow.glsl"
#include "CloudLight.glsl"

#define POINT_SHADOW_TAPS 1
#include "PointShadow.glsl"
#include "PbrLighting.glsl"
#ifdef GROUND_BODY
#include "GroundBody.glsl"
#endif

// One-based handle -> texture array index; returns false when unresolved.
bool resolveTexture(float handle, out int index)
{
    if (handle < 0.5) {
        return false;
    }
    index = max(int(handle - 1.0 + 0.5), 0);
    return true;
}

vec3 sampleGroundData(float handle, vec2 uv, vec3 fallback)
{
    int index = 0;
    return resolveTexture(handle, index)
        ? texture(modelTextures[nonuniformEXT(index)], uv).rgb
        : fallback;
}

// Mirrors packGroundTextureHandles in SceneDrawLanes.hpp. Two 12-bit handles
// are carried as an exact 24-bit integer so the shared draw ABI stays fixed.
vec2 unpackGroundTextureHandles(float packed)
{
    uint handles = uint(packed);
    return vec2(float(handles & 4095u), float(handles >> 12u));
}

vec3 sampleGroundLayer(float handle, vec2 uv, vec2 uvDx, vec2 uvDy, vec3 fallback)
{
    int index = 0;
    return resolveTexture(handle, index)
        ? textureGrad(modelTextures[nonuniformEXT(index)], uv, uvDx, uvDy).rgb
        : fallback;
}

float rimWallCoverage()
{
    // The quad's UV coordinates identify its two standard triangles even on
    // irregular facets. Interpolate the four supplied vertex weights using
    // those triangles, rather than approximating the rim by world distance.
    vec2 coordinate = clamp(vec2(inFaceCoordU, inFaceCoordV) /
        max(draw.materialOptions.yz, vec2(0.000001)), 0.0, 1.0);
    float u = coordinate.x;
    float v = coordinate.y;
    vec4 weights = GROUND_RIM_WALL_WEIGHTS;
    float coverage = v <= u
        ? weights.x * (1.0 - u) + weights.y * (u - v) + weights.z * v
        : weights.x * (1.0 - v) + weights.z * u + weights.w * (v - u);
    return smoothstep(0.05, 0.95, coverage);
}

void main()
{
    applyEditorPreviewDither();

    // Derivatives must be evaluated before per-stroke bounds/reveal branches.
    vec2 worldDx = dFdx(inWorldPosition.xy);
    vec2 worldDy = dFdy(inWorldPosition.xy);

    // Paint lookup is region-local; material layers use the global grid.
    vec2 splatLocalTile = inWorldPosition.xy - draw.passData[1].yz;
    vec2 worldTile = inWorldPosition.xy;
#ifdef GROUND_BODY
    GroundBody body = groundBodyOf(draw.passData[3],
        vec2(draw.materialOptions.x, draw.textureOptions.w));
    vec3 bodyNormal = bodyFaceNormal(body.face);
    // Past the lip the paint goes on down the wall as it ran on the top, and
    // takes the blend painted just inside the cell's edge.
    float bodyDepth = body.face == 0 ? 0.0 : body.top - inRestPosition.z;
    worldTile += bodyNormal.xy * bodyDepth;
    if (body.face != 0) splatLocalTile -= bodyNormal.xy * 0.06;
#endif
    vec2 uv = worldTile / GROUND_UV_TILES;
    vec2 uvDx = dFdx(uv);
    vec2 uvDy = dFdy(uv);

    vec4 materialColor = draw.color;
    vec4 weights = vec4(1.0, 0.0, 0.0, 0.0);
    int splatIndex = 0;
    if (resolveTexture(draw.textureOptions.z, splatIndex)) {
        vec2 splatBoardTiles = max(
            vec2(textureSize(modelTextures[nonuniformEXT(splatIndex)], 0)) /
                GROUND_SPLAT_TEXELS_PER_TILE, vec2(1.0));
        vec2 splatUv = clamp(splatLocalTile / splatBoardTiles, 0.0, 1.0);
        // Alpha is material-3 coverage, not the ground's opacity. Legacy
        // grayscale maps are converted to (1-R,R,0,0) before upload/BC7.
        vec4 mask = max(texture(modelTextures[nonuniformEXT(splatIndex)], splatUv), vec4(0.0));
        float total = dot(mask, vec4(1.0));
        if (total > 0.00001) weights = mask / total;
    }

    vec2 extraAlbedo = unpackGroundTextureHandles(draw.passData[2].w);
    vec2 normals02 = unpackGroundTextureHandles(draw.passData[0].x);
    vec2 normals13 = unpackGroundTextureHandles(draw.passData[0].y);
    vec2 orm02 = unpackGroundTextureHandles(draw.passData[0].z);
    vec2 orm13 = unpackGroundTextureHandles(draw.passData[0].w);
    float albedoHandles[4] = float[4](draw.textureOptions.x, draw.textureOptions.y,
        extraAlbedo.x, extraAlbedo.y);
    float normalHandles[4] = float[4](normals02.x, normals13.x, normals02.y, normals13.y);
    float ormHandles[4] = float[4](orm02.x, orm13.x, orm02.y, orm13.y);
    vec3 blendedAlbedo = vec3(0.0);
    vec3 blendedNormal = vec3(0.0);
    vec3 orm = vec3(0.0);
    for (int layer = 0; layer < 4; ++layer) {
        if (weights[layer] <= 0.0) continue;
        // Missing optional layers fall back to texture0 and its companions.
        int source = albedoHandles[layer] >= 0.5 ? layer : 0;
        blendedAlbedo += weights[layer] * sampleGroundLayer(
            albedoHandles[source], uv, uvDx, uvDy, vec3(1.0));
        blendedNormal += weights[layer] * (sampleGroundLayer(
            normalHandles[source], uv, uvDx, uvDy, vec3(.5, .5, 1.0)) * 2.0 - 1.0);
        orm += weights[layer] * sampleGroundLayer(
            ormHandles[source], uv, uvDx, uvDy, vec3(1.0, 1.0, 0.0));
    }
    materialColor.rgb *= blendedAlbedo;
    vec3 tangentNormal = length(blendedNormal) > 0.00001
        ? normalize(blendedNormal) : vec3(0.0, 0.0, 1.0);

    float wallCoverage = 0.0;
    float wallNsWeight = 0.5;
    vec3 wallNsNormal = vec3(0.0, 0.0, 1.0);
    vec3 wallEwNormal = vec3(0.0, 0.0, 1.0);
    vec2 wallHandedness = vec2(1.0);
    int wallIndex = 0;
    bool wallMaterialReady = any(greaterThan(GROUND_RIM_WALL_WEIGHTS, vec4(0.0))) &&
        resolveTexture(draw.passData[2].x, wallIndex);
    // This branch depends only on constant patch weights and published handles.
    // Sample both projections throughout the facet so implicit derivatives
    // remain defined where coverage fades to zero.
    if (wallMaterialReady) {
        vec2 local = clamp(inWorldPosition.xy -
            vec2(draw.materialOptions.x, draw.textureOptions.w), 0.0, 1.0);
        vec2 distanceToSide = min(local, 1.0 - local);
        vec2 squaredDistance = distanceToSide * distanceToSide;
        float totalSquaredDistance = squaredDistance.x + squaredDistance.y;
        wallNsWeight = totalSquaredDistance > 0.0
            ? squaredDistance.x / totalSquaredDistance : 0.5;
        // Authored wall UV0 uses the positive tile-local tangent axis and
        // source height divided by 2.5. Its lowered upper border still has
        // V=0.4; continue that texture inward over the lip without sliding it
        // with the deformed height or the board's world origin.
        vec2 nsUv = vec2(local.x, 1.0 + distanceToSide.y) / 2.5;
        vec2 ewUv = vec2(local.y, 1.0 + distanceToSide.x) / 2.5;
        vec3 wallAlbedo = mix(
            texture(modelTextures[nonuniformEXT(wallIndex)], ewUv).rgb,
            texture(modelTextures[nonuniformEXT(wallIndex)], nsUv).rgb,
            wallNsWeight) * vec3(0.91, 0.9009, 0.8827);
        wallNsNormal = sampleGroundData(draw.passData[2].y, nsUv,
            vec3(0.5, 0.5, 1.0)) * 2.0 - 1.0;
        wallEwNormal = sampleGroundData(draw.passData[2].y, ewUv,
            vec3(0.5, 0.5, 1.0)) * 2.0 - 1.0;
        vec3 wallOrm = mix(
            sampleGroundData(draw.passData[2].z, ewUv, vec3(1.0, 1.0, 0.0)),
            sampleGroundData(draw.passData[2].z, nsUv, vec3(1.0, 1.0, 0.0)),
            wallNsWeight);
        wallOrm.r = mix(1.0, wallOrm.r, 0.6);
        wallHandedness = vec2(local.y > 0.5 ? -1.0 : 1.0,
            local.x > 0.5 ? 1.0 : -1.0);
        wallCoverage = rimWallCoverage();
        // The rock retains its sandstone factor. Painted-ground tint belongs
        // to the ground material and fades out toward the exposed border.
        materialColor.rgb = mix(materialColor.rgb, wallAlbedo, wallCoverage);
        orm = mix(orm, wallOrm, wallCoverage);
    }
#ifdef GROUND_BODY
    // How far past the lip this point is, negative on an exposed top.
    // A covered top stays at the join height and shows rock in crevices.
    float pastLip = bodyDepth;
    if (body.face == 0 && body.capped) {
        vec2 inCell = clamp(inRestPosition.xy - body.cell, 0.0, 1.0);
        vec4 away = vec4(inCell.y, 1.0 - inCell.x, 1.0 - inCell.y, inCell.x);
        float nearest = 1.0;
        if (bodyOpen(body, BODY_N)) nearest = min(nearest, away.x);
        if (bodyOpen(body, BODY_E)) nearest = min(nearest, away.y);
        if (bodyOpen(body, BODY_S)) nearest = min(nearest, away.z);
        if (bodyOpen(body, BODY_W)) nearest = min(nearest, away.w);
        if (bodyOpen(body, BODY_NW)) nearest = min(nearest, length(away.xw));
        if (bodyOpen(body, BODY_NE)) nearest = min(nearest, length(away.xy));
        if (bodyOpen(body, BODY_SE)) nearest = min(nearest, length(away.zy));
        if (bodyOpen(body, BODY_SW)) nearest = min(nearest, length(away.zw));
        pastLip = -min(nearest / max(bodyFreedom(body, inRestPosition.xy), 0.001), 1.0);
    }
    float bodyHang = bodyPaintHang(body, body.heightHandle, inRestPosition.xy, pastLip, 0.0);
    float bodyPaint = body.capped && !body.fringe
        ? bodyPaintCoverage(pastLip, bodyHang, max(0.010, fwidth(pastLip)))
        : 0.0;
    vec2 rockUv = bodyRockUv(inRestPosition.xy, body.top - pastLip);
    vec3 rockColor = unpackGroundRockColor(draw.passData[3].y) * 1.45;
    // The same stone can continue from a cliff down into ground or vice
    // versa. Match the lower face at the join without changing either tint.
    float cliffShade = body.cliff ? 1.0 : 0.0;
    if (body.blendBelow) {
        cliffShade = mix(cliffShade, 1.0 - cliffShade, smoothstep(0.45, 1.0, bodyDepth));
    }
    rockColor *= mix(vec3(1.0), vec3(0.62, 0.64, 0.69), cliffShade);
    float stones = body.heightHandle < 0.5 ? 0.0
        : texture(modelTextures[nonuniformEXT(max(int(body.heightHandle - 0.5), 0))], rockUv).b;
    // Stones bedded in soil are the same rock, paler and greyer.
    vec3 stoneColor = min(mix(vec3(dot(rockColor, vec3(0.2126, 0.7152, 0.0722))),
        rockColor, 0.60) * 1.35 + 0.02, vec3(0.9));
    vec3 rockAlbedo = min(sampleGroundData(draw.passData[2].x, rockUv, vec3(GROUND_BODY_MEAN)) /
        GROUND_BODY_MEAN * mix(rockColor, stoneColor, stones), vec3(1.0));
    vec3 rockNormal = sampleGroundData(draw.passData[2].y, rockUv, vec3(0.5, 0.5, 1.0)) * 2.0 - 1.0;
    vec3 rockOrm = sampleGroundData(draw.passData[2].z, rockUv, vec3(1.0, 0.9, 0.0));
    if (body.capped && !body.fringe && body.face != 0) {
        // The overhanging paint shades the rock right under it.
        float under = 1.0 - smoothstep(0.0, body.set == 4 ? 0.11 : 0.06, pastLip - bodyHang);
        rockAlbedo *= 1.0 - 0.45 * under;
    }
    if (body.fringe) rockAlbedo *= mix(1.0, 0.72, clamp((bodyDepth - 1.0) / GROUND_BODY_FRINGE, 0.0, 1.0));
    // All that shows of a covered top is the crevice at the foot of the wall
    // on it, which the shadow map's plainer casters cannot shade.
    if (body.face == 0 && !body.capped) rockAlbedo *= 0.5;
    wallCoverage = 1.0 - bodyPaint;
    materialColor.rgb = mix(materialColor.rgb, rockAlbedo, wallCoverage);
    orm = mix(orm, rockOrm, wallCoverage);
#endif
    // The grid as the joints between stones. A cliff's lip is no joint, so
    // the seams give way to the wall material there as the paint does.
    if (gridShown() && frame.groundSeamShape.x > 0.0) {
        vec3 towardSun = draw.sunDirectionAndAmbientGreen.xyz;
        GroundSeam seam = groundSeamAt(inWorldPosition.xy,
            max(length(worldDx), length(worldDy)),
            length(towardSun) > 0.0001 ? normalize(towardSun).xy : vec2(0.0));
        float onGround = 1.0 - wallCoverage;
#ifdef GROUND_BODY
        onGround *= body.face == 0
            ? (body.capped ? smoothstep(0.05, 0.20, -pastLip) : 1.0) : 0.0;
#endif
        materialColor.rgb *=
            mix(vec3(1.0), frame.groundSeamTint.rgb, seam.shade * onGround) *
            (1.0 + frame.groundSeamTint.a * seam.rim * onGround);
    }
    if (draw.passData[1].w > 0.5) {
        vec2 scratches = rockScratchCoverage(inWorldPosition,
            worldDx, worldDy) * (1.0 - wallCoverage);
#ifdef GROUND_BODY
        if (body.face != 0) scratches = vec2(0.0);
#endif
        vec3 scuffedAlbedo = min(materialColor.rgb * 1.60 +
            vec3(0.10, 0.085, 0.06), vec3(1.0));
        materialColor.rgb *= 1.0 - scratches.y * 0.65;
        materialColor.rgb = mix(materialColor.rgb, scuffedAlbedo, scratches.x);
    }
    vec3 color = mix(materialColor.rgb, draw.gridColor.rgb, gridMask());
    float ambientMask = 0.0;
    if (length(inNormal) > 0.0001) {
        vec3 geometricNormal = normalize(inNormal);
        // Ground UVs increase in world X and Y. Rebuild the frame for the
        // supplied geometric normal instead of using the quad's default tangent.
#ifdef GROUND_BODY
        // The paint rolls over the lip; the rock below it stands upright.
        vec3 along = body.face == 2 || body.face == 4 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        if (body.face != 0) {
            geometricNormal = normalize(geometricNormal + vec3(0.0, 0.0, 1.4) *
                bodyPaint * (1.0 - smoothstep(0.0, 0.5, pastLip)));
        }
        vec3 tangent = normalize(along - geometricNormal * dot(geometricNormal, along));
#else
        vec3 tangent = normalize(vec3(1.0, 0.0, 0.0) -
            geometricNormal * geometricNormal.x);
#endif
        vec3 bitangent = cross(geometricNormal, tangent);
        vec3 normal = normalize(tangent * tangentNormal.x +
            bitangent * tangentNormal.y + geometricNormal * tangentNormal.z);
        if (wallMaterialReady) {
            // Wall U follows +X on north/south and +Y on east/west. Rebuild
            // each normal-map frame on the cap, preserving the wall's V
            // handedness before blending the mapped normals in world space.
            vec3 ewTangent = normalize(vec3(0.0, 1.0, 0.0) -
                geometricNormal * geometricNormal.y);
            vec3 nsMappedNormal = normalize(tangent * wallNsNormal.x +
                bitangent * (wallNsNormal.y * wallHandedness.x) +
                geometricNormal * wallNsNormal.z);
            vec3 ewMappedNormal = normalize(ewTangent * wallEwNormal.x +
                cross(geometricNormal, ewTangent) *
                    (wallEwNormal.y * wallHandedness.y) +
                geometricNormal * wallEwNormal.z);
            vec3 wallNormal = normalize(mix(ewMappedNormal, nsMappedNormal, wallNsWeight));
            normal = normalize(mix(normal, wallNormal, wallCoverage));
        }
#ifdef GROUND_BODY
        // The map's U runs along the wall and its V up it.
        vec3 upWall = body.face == 0 ? vec3(0.0) : vec3(0.0, 0.0, 1.0);
        vec3 rockWorldNormal = normalize(along * rockNormal.x * (body.face == 0 ? 0.5 : 1.0) +
            upWall * rockNormal.y + normalize(inNormal) * rockNormal.z);
        normal = normalize(mix(normal, rockWorldNormal, wallCoverage));
#endif
        normal = stylizedNormal(geometricNormal, normal);
        vec3 lightDirection = length(draw.sunDirectionAndAmbientGreen.xyz) > 0.0001
            ? normalize(draw.sunDirectionAndAmbientGreen.xyz)
            : vec3(0.0, 0.0, 1.0);
        vec3 ambient = vec3(
            draw.normalAndAmbientRed.w,
            draw.sunDirectionAndAmbientGreen.w,
            draw.sunRadianceAndAmbientBlue.w);
        float shadow = shadowFactor(inShadowPosition,
            max(dot(geometricNormal, lightDirection), 0.0)) *
            cloudLightOnSurface(inWorldPosition);
        float skyFill = smoothstep(-0.35, 1.0, normal.z);
        float metallic = clamp(orm.b, 0.0, 1.0);
        float roughness = stylizedRoughness(orm.g);
        vec3 f0 = mix(vec3(0.04), color, metallic);
        vec3 diffuseAlbedo = color * (1.0 - metallic);
        vec3 viewDirection = normalize(frame.cameraPositionAndNearPlane.xyz - inWorldPosition);
        Shaded sun = shadeLight(normal, viewDirection, lightDirection,
            draw.sunRadianceAndAmbientBlue.rgb * shadow, diffuseAlbedo, f0, roughness);
        vec3 diffuseLight = sun.diffuse;
        vec3 specularLight = sun.specular;
        int pointLightCount = clamp(int(frame.pointLightMeta.x + 0.5), 0, 8);
        for (int lightIndex = 0; lightIndex < pointLightCount; ++lightIndex) {
            PointLightData pointLight = frame.pointLights[lightIndex];
            vec3 toLight = pointLight.positionAndRange.xyz - inWorldPosition;
            float distanceSquared = dot(toLight, toLight);
            float normalizedDistanceSquared = distanceSquared *
                pointLight.radianceAndInverseRangeSquared.w;
            if (distanceSquared <= 0.00000001 || normalizedDistanceSquared >= 1.0) continue;
            vec3 pointDirection = toLight * inversesqrt(distanceSquared);
            if (dot(normal, pointDirection) <= 0.0) continue;
            float rangeWindow = 1.0 - normalizedDistanceSquared * normalizedDistanceSquared;
            float attenuation = rangeWindow * rangeWindow / max(distanceSquared, 0.04);
            vec3 radiance = pointLight.radianceAndInverseRangeSquared.rgb * attenuation *
                pointShadowFactorPrepared(pointLight, -toLight, -pointDirection, geometricNormal);
            Shaded point = shadeLight(normal, viewDirection, pointDirection,
                radiance, diffuseAlbedo, f0, roughness);
            diffuseLight += point.diffuse;
            specularLight += point.specular;
        }
        // Cavity AO and the scene's SSAO affect ambient only, as on model materials.
        vec3 ambientContribution = ambient * (1.0 + skyFill * 0.35) *
            (diffuseAlbedo + f0) * clamp(orm.r, 0.0, 1.0);
        color = diffuseLight + ambientContribution +
            specularLight * max(draw.passData[1].x, 0.0);
        ambientMask = clamp(dot(ambientContribution, luminanceWeights) /
            max(dot(color, luminanceWeights), 0.0001), 0.0, 1.0);
    }

    outColor = vec4(
        color, writeAmbientMask ? ambientMask : materialColor.a);
}


