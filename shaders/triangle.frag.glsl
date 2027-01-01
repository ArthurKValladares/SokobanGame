#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D shadowMap;
layout(set = 0, binding = 1) uniform sampler2D sceneColor;
layout(set = 1, binding = 0) uniform sampler2D modelTextures[];
layout(set = 0, binding = 8) uniform samplerCubeArray pointShadowMaps;

layout(location = 0) in vec4 inShadowPosition;
layout(location = 1) in float inFaceCoordU;
layout(location = 2) in float inFaceCoordV;
layout(location = 3) in vec3 inNormal;
layout(location = 6) in vec3 inWorldPosition;
layout(location = 7) flat in uint inDrawInstance;
// glTF's tangent, unchanged: xyz is the direction, w is the handedness of the
// bitangent (-1 or +1). mappedSurfaceNormal re-orthogonalises xyz against the
// interpolated geometric normal per fragment before building the frame,
// because interpolation does not preserve the right angle between them.
//
// This comment used to say "not read yet", which was true when the attribute
// was plumbed through ahead of the lighting that would use it. Normal mapping
// landed in packet 7.2 and the note outlived it - which is worse than no
// comment, because someone deciding whether the vertex layout is safe to
// change would have read it and concluded nothing depends on this.
layout(location = 8) in vec4 inTangent;
layout(location = 9) in vec2 inUv1;
// Which of the owning model's materials this fragment belongs to, relative to
// the model. draw.passData[0].x makes it absolute.
layout(location = 10) flat in uint inMaterialIndex;
layout(location = 0) out vec4 outColor;

#include "DrawInstance.glsl"
#include "NineSlice.glsl"

#define draw drawInstances.instances[inDrawInstance]

#include "Material.glsl"
#include "SceneFrame.glsl"
#include "PbrLighting.glsl"
#include "FlameStream.glsl"
#include "BeamStream.glsl"

// Entry zero is reserved as the published-nothing fallback: an untextured
// white surface. A base of zero means the model has not published, and its
// materialIndex means nothing yet, so it is ignored rather than added - which
// is what makes the fallback read white instead of some other model's range.
Material modelMaterial()
{
    int base = int(draw.passData[0].x + 0.5);
    return materials.entries[base == 0 ? 0 : base + int(inMaterialIndex)];
}

vec2 materialTextureUv(uint uvSet, uint materialFlags)
{
    vec2 uv = uvSet == 1u
        ? inUv1
        : vec2(inFaceCoordU, inFaceCoordV);
    if ((materialFlags & 1u) != 0u) {
        uv.y = fract(uv.y + draw.materialOptions.y);
    }
    return uv;
}

vec3 mappedSurfaceNormal(Material material)
{
    vec3 geometricNormal = normalize(inNormal);
    vec3 result = geometricNormal;
    int normalTexture = int(material.primaryTextureHandles.y);
    if (normalTexture != 0) {
        // Interpolation and non-uniform model scale can leave the transformed
        // tangent slightly outside the surface. Rebuild an orthonormal frame
        // here, after interpolation, rather than trusting a vertex-only frame.
        vec3 projectedTangent = inTangent.xyz -
            geometricNormal * dot(geometricNormal, inTangent.xyz);
        if (dot(projectedTangent, projectedTangent) < 0.000001) {
            vec3 axis = abs(geometricNormal.z) < 0.9
                ? vec3(0.0, 0.0, 1.0)
                : vec3(1.0, 0.0, 0.0);
            projectedTangent = cross(axis, geometricNormal);
        }
        vec3 tangent = normalize(projectedTangent);
        float handedness = inTangent.w < 0.0 ? -1.0 : 1.0;
        vec3 bitangent = cross(geometricNormal, tangent) * handedness;

        int textureIndex = max(normalTexture - 1, 0);
        vec3 tangentNormal = texture(
            modelTextures[nonuniformEXT(textureIndex)],
            materialTextureUv(
                material.textureUvSets.y,
                material.materialState.z)).xyz * 2.0 - 1.0;
        // glTF normal scale affects the tangent-plane perturbation only. The
        // sampled Z remains the map's authored distance from the surface.
        tangentNormal.xy *= material.materialScalars.y;
        result = normalize(
            tangent * tangentNormal.x +
            bitangent * tangentNormal.y +
            geometricNormal * tangentNormal.z);
    }

    result = stylizedNormal(geometricNormal, result);

    // glTF double-sided back faces reverse their final shading normal before
    // lighting. Flipping after the normal-map transform keeps neutral and
    // perturbed samples consistent with the same rule.
    if (material.materialState.w != 0u && !gl_FrontFacing) {
        result = -result;
    }
    return result;
}

#include "DrawMode.glsl"

#include "AmbientMask.glsl"

vec3 gaussianBlurredScene(vec2 uv)
{
    // A 9x9 Gaussian (sigma 2). The linear scene sampler combines texels
    // 1+2 and 3+4 on each side, so 25 reads cover the entire footprint.
    // Spacing single texel reads apart leaves copies of thin edges in ice.
    const float weights[5] = float[5](0.0939128, 0.3040054, 0.2041637, 0.3040054, 0.0939128);
    const float offsets[5] = float[5](-0.8235537, -0.3518334, 0.0, 0.3518334, 0.8235537);
    vec2 viewportSize = vec2(textureSize(sceneColor, 0));
    vec2 radius = abs(draw.materialOptions.w) / viewportSize;
    vec3 result = vec3(0.0);
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 5; ++x) {
            vec2 offset = vec2(offsets[x], offsets[y]) * radius;
            result += texture(sceneColor, uv + offset).rgb * (weights[x] * weights[y]);
        }
    }
    return result;
}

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

float gridMask()
{
    if (draw.gridColor.a <= 0.0 || draw.shadowOptions.w <= 0.0 || draw.materialOptions.y <= 0.0 || draw.materialOptions.z <= 0.0) {
        return 0.0;
    }

    // Ground rim caps are split into subpatches; the editor grid still follows
    // whole tiles when assignment colors use this material.
    vec2 faceCoord = draw.passData[3].w > 0.5
        ? inWorldPosition.xy : vec2(inFaceCoordU, inFaceCoordV);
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

#define POINT_SHADOW_TAPS 5
#include "PointShadow.glsl"

#include "EnergyNoise.glsl"

// A unit on its way through a swap: its body turns into light that burns away
// in drifting holes, each with a bright rim. `amount` is how far it has gone.
vec3 etherealSurface(vec3 color, float amount, float time)
{
    // Relative to the model, so that the pattern travels with it.
    vec3 p = inWorldPosition - draw.vertices[3].xyz;
    vec3 drift = vec3(time * 0.35, -time * 0.25, -time * 1.5);
    float cloud = energyCloud(p * 4.2 + drift);
    float burnt = mix(0.0, 0.47, amount);
    if (cloud < burnt) discard;
    float ember = (1.0 - smoothstep(0.0, 0.085, cloud - burnt)) * smoothstep(0.0, 0.25, amount);
    float flow = p.z * 9.0 - time * 7.0 + cloud * 8.0;
    float veins = pow(max(1.0 - abs(sin(flow)), 0.0), 4.0);
    vec3 towardCamera = normalize(frame.cameraPositionAndNearPlane.xyz - inWorldPosition);
    float rim = length(inNormal) > 0.0001
        ? pow(1.0 - abs(dot(normalize(inNormal), towardCamera)), 2.0) : 0.0;
    vec3 tint = draw.normalAndAmbientRed.rgb;
    vec3 pale = mix(tint, vec3(1.0), 0.45);
    float luminance = dot(color, luminanceWeights);
    vec3 spirit = tint * (0.30 + luminance * 1.3) + tint * rim * 1.5 + pale * veins * 0.7;
    return mix(color, spirit, amount * 0.85) + pale * ember * 3.2;
}

float plateEnergyPattern(vec2 uv, float time)
{
    // Both plate assets unwrap their luminous surfaces in local XY. The
    // pattern follows the model through camera motion and tile rotation.
    vec2 p = uv * 2.0 - 1.0;
    vec2 warped = p + vec2(
        sin(p.y * 6.0 + time * 0.8),
        sin(p.x * 5.0 - time * 0.65)) * 0.10;
    float flowingRibbon = smoothstep(0.60, 0.97,
        sin(warped.x * 16.0 + warped.y * 5.0 - time * 1.4));
    float crossingRibbon = smoothstep(0.76, 0.98,
        sin(warped.y * 13.0 - warped.x * 4.0 + time * 0.9));
    float radialSweep = smoothstep(0.72, 0.99,
        sin(length(warped) * 19.0 - time * 1.8));
    float flicker = sin(time * 2.2 + p.x * 4.0 + p.y * 3.0) * 0.035;
    return 0.70 + flowingRibbon * 0.32 + crossingRibbon * 0.18 +
        radialSweep * 0.14 + flicker;
}

void main()
{
    int materialMode = int(draw.textureOptions.x + 0.5);
    // Procedural fire owns its parameter lanes; handle it before modelMaterial
    // interprets passData[0].x as a material-buffer index.
    if (materialMode == DRAW_MODE_FLAME_STREAM) {
        outColor = flameStreamColor(vec2(inFaceCoordU, inFaceCoordV),
            draw.passData[0], draw.color, draw.passData[1], draw.passData[2].xyz,
            vec2(draw.passData[2].w, draw.passData[3].x), draw.passData[3].yzw,
            inWorldPosition);
        return;
    }
    // A beam of light is procedural too, and unlit: it is the light.
    if (materialMode == DRAW_MODE_BEAM_STREAM) {
        outColor = beamStreamColor(vec2(inFaceCoordU, inFaceCoordV),
            draw.passData[0], draw.color, draw.passData[1], draw.passData[2].xyz);
        return;
    }
    if (materialMode == DRAW_MODE_RESIZE_PREVIEW) {
        if (isModelDraw(draw.gridColor)) {
            Material material = modelMaterial();
            if (draw.passData[0].y > 0.5 && !gl_FrontFacing &&
                material.materialState.w == 0u) {
                discard;
            }
            if (material.materialState.y == 1u) {
                float coverage = material.baseColorFactor.a;
                int textureHandle = int(material.primaryTextureHandles.x);
                if (textureHandle != 0) {
                    vec2 uv = materialTextureUv(material.textureUvSets.x, material.materialState.z);
                    coverage *= texture(modelTextures[nonuniformEXT(textureHandle - 1)], uv).a;
                }
                if (coverage < material.materialScalars.w) {
                    discard;
                }
            }
        }
        // Use a neutral directional light so the selected tint reads the
        // same across different authored materials and lighting settings.
        vec3 lightDirection = normalize(vec3(-0.5, -0.6, 1.0));
        float shade = 0.58 + 0.42 * max(dot(normalize(inNormal), lightDirection), 0.0);
        vec3 color = mix(draw.color.rgb, draw.gridColor.rgb, gridMask()) * shade;
        outColor = vec4(color, draw.color.a);
        return;
    }
    applyEditorPreviewDither();

    // Read for every draw, not just the primitive-materials one. A draw with
    // no model behind it has a zero base and lands on the reserved fallback:
    // white factor, no texture, metallic 0, roughness 1. So this is a no-op
    // for tiles and particles, and the lighting below needs no branch to
    // find a metallic and a roughness for them.
    Material material = modelMaterial();
    vec4 materialColor = draw.color;
    bool modelDraw = isModelDraw(draw.gridColor);
    bool plateEnergy = modelDraw && draw.passData[0].w > 0.5;
    bool plateEmissive = plateEnergy &&
        max(max(material.emissiveAndMetallic.r,
            material.emissiveAndMetallic.g), material.emissiveAndMetallic.b) > 0.0;
    if (plateEnergy && !plateEmissive) {
        // Only luminous plate parts receive the gameplay/link tint. The grey
        // metal surround keeps its authored color at every activation state.
        materialColor.rgb = vec3(1.0);
    }
    if (modelDraw) {
        // A mixed glTF mesh may be submitted to both passes. The recorder
        // selects the pass's material subset without multiplying pipelines.
        int alphaSelection = int(draw.textureOptions.w + 0.5);
        bool blendMaterial = material.materialState.y == 2u;
        if ((alphaSelection == 1 && blendMaterial) ||
            (alphaSelection == 2 && !blendMaterial)) {
            discard;
        }
        // A model containing any double-sided material disables fixed-function
        // culling for the whole draw. Restore authored single-sided behavior
        // per primitive; double-sided back faces continue to the normal flip.
        if (draw.passData[0].y > 0.5 && !gl_FrontFacing &&
            material.materialState.w == 0u) {
            discard;
        }
    }

    vec4 baseColorSample = vec4(1.0);
    if (materialMode == DRAW_MODE_GLTF_MATERIAL) {
        int materialTexture = int(material.primaryTextureHandles.x);
        if (materialTexture != 0) {
            int textureIndex = max(materialTexture - 1, 0);
            // Set 1 is the second unwrap; the loader falls it back to set 0
            // on a mesh that has only one, so this never reads nothing.
            vec2 uv = materialTextureUv(
                material.textureUvSets.x, material.materialState.z);
            baseColorSample = texture(
                modelTextures[nonuniformEXT(textureIndex)], uv);
        }
    } else if (materialMode == DRAW_MODE_PROCEDURAL_TEXTURE) {
        // Procedural quads use a one-based texture handle because zero means
        // that no runtime texture was resolved.
        float selectedTexture = draw.textureOptions.y - 1.0;
        int textureIndex = max(int(selectedTexture + 0.5), 0);
        vec2 proceduralUv = nineSliceUv(
            vec2(inFaceCoordU, inFaceCoordV),
            draw.passData[0],
            draw.passData[1].xy,
            vec2(textureSize(
                modelTextures[nonuniformEXT(textureIndex)], 0)),
            draw.passData[1].z);
        if (draw.textureOptions.w < -0.5) {
            proceduralUv.y = 1.0 - proceduralUv.y;
        }
        materialColor *= texture(
            modelTextures[nonuniformEXT(textureIndex)],
            proceduralUv);
    } else if (materialMode == DRAW_MODE_MANIFEST_TEXTURE) {
        int textureIndex = max(int(draw.materialOptions.z + 0.5), 0);
        baseColorSample = texture(
            modelTextures[nonuniformEXT(textureIndex)],
            vec2(inFaceCoordU, inFaceCoordV));
    }
    if (modelDraw) {
        // glTF base-colour RGB always multiplies factor and the selected base
        // texture, including a manifest override. Authored alpha instead
        // controls coverage: OPAQUE ignores it, MASK compares it to the
        // cutoff, and BLEND contributes it to output opacity.
        materialColor.rgb *=
            material.baseColorFactor.rgb * baseColorSample.rgb;
        float authoredAlpha =
            material.baseColorFactor.a * baseColorSample.a;
        if (material.materialState.y == 1u &&
            authoredAlpha < material.materialScalars.w) {
            discard;
        }
        if (material.materialState.y == 2u) {
            materialColor.a *= authoredAlpha;
        }
    } else if (materialMode == DRAW_MODE_MANIFEST_TEXTURE ||
        materialMode == DRAW_MODE_GLTF_MATERIAL) {
        materialColor *= baseColorSample;
    }
    vec3 color = mix(materialColor.rgb, draw.gridColor.rgb, gridMask());
    // Stays zero for anything unlit - the grid overlay or the 2D board -
    // so occlusion cannot touch surfaces that have no ambient term to occlude.
    float ambientMask = 0.0;
    if (length(inNormal) > 0.0001) {
        vec3 normal = mappedSurfaceNormal(material);
        vec3 lightDirection = length(draw.sunDirectionAndAmbientGreen.xyz) > 0.0001
            ? normalize(draw.sunDirectionAndAmbientGreen.xyz)
            : vec3(0.0, 0.0, 1.0);
        float lambertDiffuse = max(dot(normal, lightDirection), 0.0);
        vec3 ambient = vec3(
            draw.normalAndAmbientRed.w,
            draw.sunDirectionAndAmbientGreen.w,
            draw.sunRadianceAndAmbientBlue.w);
        // Everything that stands between this surface and the sun: what the
        // shadow map recorded, and the sky's clouds.
        float shadow = shadowFactor(inShadowPosition, lambertDiffuse) *
            cloudLightOnSurface(inWorldPosition);
        float skyFill = smoothstep(-0.35, 1.0, normal.z);

        // The material's own gloss, where the whole level used to share one
        // exponent. Roughness has a floor because a perfect mirror is a
        // delta function no point light can hit.
        float metallic = material.emissiveAndMetallic.w;
        float roughness = material.materialScalars.x;
        int metallicRoughnessTexture =
            int(material.primaryTextureHandles.z);
        if (metallicRoughnessTexture != 0) {
            int textureIndex = max(metallicRoughnessTexture - 1, 0);
            // glTF metallic-roughness images are linear data: G carries
            // perceptual roughness and B carries metallic. The authored
            // scalar factors multiply those channels rather than being
            // replaced by them.
            vec2 metallicRoughnessSample = texture(
                modelTextures[nonuniformEXT(textureIndex)],
                materialTextureUv(
                    material.textureUvSets.z,
                    material.materialState.z)).gb;
            roughness *= metallicRoughnessSample.x;
            metallic *= metallicRoughnessSample.y;
        }
        metallic = clamp(metallic, 0.0, 1.0);
        // GGX cannot represent a perfect delta with this finite sampling
        // path, so preserve the established floor after applying the map.
        roughness = stylizedRoughness(roughness);
        // Dielectrics reflect about 4% head-on; a metal reflects its own
        // colour and has no diffuse lobe at all.
        vec3 f0 = mix(vec3(0.04), color, metallic);
        vec3 diffuseAlbedo = color * (1.0 - metallic);
        // A scene-wide dial on the specular half, kept from the old model so
        // a level that wanted a flatter look still has the knob. Its
        // companion, specularPower, is gone: roughness is the exponent now.
        float specularStrength = max(draw.textureOptions.z, 0.0);

        vec3 diffuseLight = vec3(0.0);
        vec3 specularLight = vec3(0.0);
        // The real direction from the surface to the camera. This used
        // to be a compiled-in constant matching one fixed isometric camera,
        // so every specular highlight was correct only from that angle and
        // wrong everywhere else the camera could go.
        vec3 viewDirection = normalize(
            frame.cameraPositionAndNearPlane.xyz - inWorldPosition);
        int pointLightCount = clamp(int(frame.pointLightMeta.x + 0.5), 0, 8);
        for (int lightIndex = 0; lightIndex < pointLightCount; ++lightIndex) {
            PointLightData pointLight = frame.pointLights[lightIndex];
            vec3 toLight = pointLight.positionAndRange.xyz - inWorldPosition;
            float distanceSquared = dot(toLight, toLight);
            float normalizedDistanceSquared = distanceSquared *
                pointLight.radianceAndInverseRangeSquared.w;
            if (distanceSquared <= 0.00000001 ||
                normalizedDistanceSquared >= 1.0) {
                continue;
            }
            vec3 pointDirection = toLight * inversesqrt(distanceSquared);
            float pointLambert = max(dot(normal, pointDirection), 0.0);
            if (pointLambert <= 0.0) {
                continue;
            }
            float rangeWindow = 1.0 - normalizedDistanceSquared *
                normalizedDistanceSquared;
            float attenuation = rangeWindow * rangeWindow /
                max(distanceSquared, 0.04);
            float pointShadow = pointShadowFactorPrepared(
                pointLight, -toLight, -pointDirection, normal);
            vec3 radiance =
                pointLight.radianceAndInverseRangeSquared.rgb *
                attenuation * pointShadow;
            Shaded point = shadeLight(
                normal, viewDirection, pointDirection, radiance,
                diffuseAlbedo, f0, roughness);
            diffuseLight += point.diffuse;
            specularLight += point.specular;
        }
        Shaded sun = shadeLight(
            normal,
            viewDirection,
            lightDirection,
            draw.sunRadianceAndAmbientBlue.rgb * shadow,
            diffuseAlbedo,
            f0,
            roughness);
        diffuseLight += sun.diffuse;
        specularLight += sun.specular;

        // A hemispheric approximation, kept from the old model: an up-facing
        // surface sees more of the sky. Both halves are here - the f0 half is
        // what stops a metal from going black wherever no light reaches it
        // directly, standing in for the environment probe this engine does
        // not have yet.
        //
        // specularStrength deliberately does not reach it. That knob dials
        // the gloss a level wants; this is not gloss, it is the only ambient
        // a metal gets, and letting the slider reach zero would render a
        // metallic surface black.
        vec3 ambientTerm = ambient * (1.0 + skyFill * 0.35);
        vec3 ambientContribution = ambientTerm * (diffuseAlbedo + f0);

        // glTF material occlusion is linear data in R. Strength interpolates
        // from no occlusion at zero to the sampled value at one. Applying the
        // result here affects both diffuse and metallic ambient fill, but no
        // direct, specular or emissive light. A missing map is a white sample.
        int occlusionTexture =
            int(material.occlusionTextureAndPadding.x);
        if (occlusionTexture != 0) {
            int textureIndex = max(occlusionTexture - 1, 0);
            float sampledOcclusion = texture(
                modelTextures[nonuniformEXT(textureIndex)],
                materialTextureUv(
                    material.materialState.x,
                    material.materialState.z)).r;
            float materialOcclusion = mix(
                1.0,
                sampledOcclusion,
                clamp(material.materialScalars.z, 0.0, 1.0));
            ambientContribution *= materialOcclusion;
        }

        // The emissive image is uploaded through an sRGB Vulkan format, so
        // sampling returns linear RGB here. Its alpha is not part of glTF's
        // emissive definition. A missing map is equivalent to white and lets
        // the factor stand on its own; neither path is clamped, preserving
        // authored HDR emission.
        vec3 emissive = material.emissiveAndMetallic.rgb;
        int emissiveTexture = int(material.primaryTextureHandles.w);
        if (emissiveTexture != 0) {
            int textureIndex = max(emissiveTexture - 1, 0);
            emissive *= texture(
                modelTextures[nonuniformEXT(textureIndex)],
                materialTextureUv(
                    material.textureUvSets.w,
                    material.materialState.z)).rgb;
        }
        if (plateEmissive) {
            // Emission remains HDR for the existing scene bloom pass. Tinting
            // here also lets a locked End dim its core with its draw color.
            emissive *= draw.color.rgb * plateEnergyPattern(
                vec2(inFaceCoordU, inFaceCoordV), draw.passData[1].x);
        }

        color = diffuseLight + ambientContribution +
            specularLight * specularStrength + emissive;

        // The share of this pixel's light that came from ambient, which is
        // what the SSAO composite scales by.
        //
        // Both halves of the ambient fill count: the f0 half is ambient by
        // construction, and leaving it out - which is what "specular is
        // excluded from both sides" would have meant here - made a metallic
        // surface report a smaller ambient share than it had, and a fully
        // metallic one report zero over zero and take no occlusion at all.
        // Material occlusion has already reduced the ambient contribution, so
        // both sides describe the radiance that actually leaves the surface.
        // Direct light, specular and emissive stay in the denominator only,
        // letting screen-space AO compose with the material map instead of
        // applying either form of occlusion to non-ambient light.
        ambientMask = clamp(
            dot(ambientContribution, luminanceWeights) /
                max(dot(color, luminanceWeights), 0.0001),
            0.0,
            1.0);
    }

    if (modelDraw && draw.shadowOptions.w > 0.0) {
        // Its own light and shade stay, in the color of the tint.
        float tint = min(draw.shadowOptions.w, 1.0);
        float luminance = dot(color, luminanceWeights);
        color = mix(color, draw.normalAndAmbientRed.rgb * (0.38 + luminance * 1.25), tint);
        ambientMask *= 1.0 - tint;
    }
    if (modelDraw && draw.passData[0].z > 0.0) {
        float amount = min(draw.passData[0].z, 1.0);
        color = etherealSurface(color, amount, draw.passData[1].x);
        ambientMask *= 1.0 - amount;
    }

    int editorHighlight = int(draw.textureOptions.y + 0.5);
    if (modelDraw && editorHighlight > 0) {
        vec3 highlightColor = editorHighlight == 2
            ? vec3(1.0, 0.48, 0.08)
            : vec3(0.08, 0.88, 1.0);
        float tintStrength = editorHighlight == 2 ? 0.48 : 0.38;
        float pulse = 0.5 + 0.5 * sin(draw.materialOptions.w * 3.5);

        // A narrow screen-space sweep gives the opaque tint some life without
        // changing the model's geometry, texture, depth, or silhouette.
        float sweepPhase = fract(
            (gl_FragCoord.x + gl_FragCoord.y) * 0.0025 -
            draw.materialOptions.w * 0.55);
        float glimmer = 1.0 - smoothstep(0.0, 0.075, abs(sweepPhase - 0.5));

        color = mix(color, highlightColor, tintStrength + pulse * 0.04);
        color += mix(vec3(1.0), highlightColor, 0.35) * glimmer * 0.32;
        outColor = vec4(color, writeAmbientMask ? ambientMask : 1.0);
        return;
    }

    if (draw.materialOptions.x > 0.5) {
        vec2 uv = gl_FragCoord.xy / vec2(textureSize(sceneColor, 0));
        vec3 blurred = gaussianBlurredScene(uv);
        outColor = vec4(
            mix(blurred, color, materialColor.a),
            writeAmbientMask ? ambientMask : 1.0);
        return;
    }

    outColor = vec4(
        color, writeAmbientMask ? ambientMask : materialColor.a);
}
