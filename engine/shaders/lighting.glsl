// lighting.glsl: the lighting model shared by every lit surface (models, terrain, voxels).
// Included with  #include "lighting.glsl"  after #version. It provides the sun with
// cascaded shadows, cloud shadows, sky/ground ambient + environment reflections, clustered
// point lights (Cook-Torrance GGX PBR) and atmospheric fog. Surface shaders compute albedo,
// roughness, metalness and a normal, then call these functions.

uniform float uTime;
uniform int uCloudShadowsEnabled;

uniform int uShadowsEnabled;
uniform mat4 uLightViewProj;
uniform mat4 uLightViewProjMid;
uniform mat4 uLightViewProjFar;
uniform sampler2DShadow uShadowMap;
uniform sampler2DShadow uShadowMapMid;
uniform sampler2DShadow uShadowMapFar;
uniform float uShadowTexelSize;

uniform vec3 uCameraPos;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uSkyZenith;
uniform vec3 uSkyHorizon;
uniform vec3 uGroundAmbient;
uniform float uAmbientIntensity;
uniform float uFogStart;
uniform float uFogEnd;

#define MAX_POINT_LIGHTS 16
uniform int uPointLightCount;
uniform vec4 uPointLightPosRadius[MAX_POINT_LIGHTS];
uniform vec4 uPointLightColorInt[MAX_POINT_LIGHTS];
// Clustered light culling: the screen is split into tiles AND depth slices; each cluster
// stores a 16-bit mask of the lights that can reach it (stored exactly in a float).
// The mask texture stacks the depth slices vertically: row = tileY + slice * tilesY.
uniform sampler2D uLightTileMask;
uniform int uLightTilesEnabled;
uniform int uLightTileSize;
uniform int uLightTilesY;
uniform int uLightSlices;
uniform vec3 uCameraForward;
uniform float uClusterNear;
uniform float uClusterLogScale;   // slices / log(far / near)

float hash21(vec2 p) {
    p = fract(p * vec2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}

float groundNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float sampleCascadePcf(sampler2DShadow smap, mat4 lvp, vec3 worldPos, vec3 N, vec3 L, float biasScale, float texelStep, out float edgeFade) {
    float ndotl = max(dot(N, L), 0.0);
    float normalOffset = (0.045 + 0.12 * (1.0 - ndotl)) * biasScale;
    vec4 lightClip = lvp * vec4(worldPos + N * normalOffset, 1.0);
    vec3 proj = lightClip.xyz / lightClip.w;
    proj = proj * 0.5 + 0.5;

    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        edgeFade = 0.0;
        return 1.0;
    }

    vec2 edgeDist = min(proj.xy, 1.0 - proj.xy);
    edgeFade = smoothstep(0.0, 0.10, min(edgeDist.x, edgeDist.y));

    float visibility = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 offset = vec2(float(x), float(y)) * texelStep * 1.35;
            visibility += texture(smap, vec3(proj.xy + offset, proj.z - 0.0005 * biasScale));
        }
    }
    return visibility / 9.0;
}

float computeShadowVisibility(vec3 worldPos, vec3 N, vec3 L) {
    if (uShadowsEnabled == 0) {
        return 1.0;
    }

    // 3-Split Cascaded Shadow Maps (3-CSM v1.5.0): 24m Near (2048px) -> 92m Mid (1024px) -> 255m Mountain Far (1024px)!
    float nearFade = 0.0;
    float nearVis = sampleCascadePcf(uShadowMap, uLightViewProj, worldPos, N, L, 0.72, uShadowTexelSize, nearFade);
    if (nearFade > 0.99) {
        return nearVis;
    }
    float midFade = 0.0;
    float midVis = sampleCascadePcf(uShadowMapMid, uLightViewProjMid, worldPos, N, L, 1.65, uShadowTexelSize * 2.0, midFade);
    if (midFade > 0.99) {
        return mix(midVis, nearVis, nearFade);
    }
    float farFade = 0.0;
    float farVis = sampleCascadePcf(uShadowMapFar, uLightViewProjFar, worldPos, N, L, 3.30, uShadowTexelSize * 2.0, farFade);
    float farResult = mix(1.0, farVis, farFade);
    float midResult = mix(farResult, midVis, midFade);
    return mix(midResult, nearVis, nearFade);
}

// Drifting FBM cloud shadows (multiplies the sun's shadow visibility).
float cloudShadowFactor(vec3 worldPos) {
    if (uCloudShadowsEnabled != 1) {
        return 1.0;
    }
    float c1 = groundNoise(worldPos.xz * 0.0085 + vec2(uTime * 0.022, uTime * 0.011));
    float c2 = groundNoise(worldPos.xz * 0.019 - vec2(uTime * 0.014, -uTime * 0.008));
    float cloudCover = smoothstep(0.48, 0.78, c1 * 0.65 + c2 * 0.35);
    return mix(1.0, 0.78, cloudCover);
}

// Cook-Torrance GGX Microfacet PBR BRDF (matches modern UE4 / RAGE physically based lighting!)
const float PI = 3.14159265359;

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / max(PI * denom * denom, 0.0001);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 0.0001);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness)
         * geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evaluatePbrLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metal, float rough, vec3 F0) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0001) return vec3(0.0);
    vec3 H = normalize(V + L);
    float D = distributionGGX(N, H, rough);
    float G = geometrySmith(N, V, L, rough);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);
    vec3 spec = (D * G * F) / max(4.0 * max(dot(N, V), 0.0) * NdotL, 0.001);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    return (kD * albedo / PI + spec) * radiance * NdotL;
}

// Hemisphere sky/ground ambient (prevents black shadow faces): diffuse light that isn't the sun.
vec3 hemisphereAmbient(vec3 N, vec3 albedo, float metal) {
    float hemiT = N.y * 0.5 + 0.5;
    vec3 skyFill = mix(uSkyHorizon, uSkyZenith, 0.32);
    vec3 groundBounce = mix(uGroundAmbient, uSkyHorizon * 0.55, 0.35);
    return mix(groundBounce, skyFill, hemiT) * albedo * (1.0 - 0.55 * metal) * (uAmbientIntensity * 1.68);
}

// Sky reflection seen in glossy surfaces (simple image-based specular).
vec3 environmentSpecular(vec3 N, vec3 V, float rough, vec3 F0) {
    vec3 R = reflect(-V, N);
    vec3 envSky = mix(uSkyHorizon, uSkyZenith, clamp(R.y * 1.2 + 0.15, 0.0, 1.0));
    vec3 Fenv = fresnelSchlick(max(dot(N, V), 0.0), F0);
    float envGloss = (1.0 - rough) * (1.0 - rough);
    return envSky * Fenv * (0.04 + 0.92 * envGloss);
}

// Real-time dynamic point lights evaluated with GGX PBR.
// Clustered culling: this pixel's cluster lists which lights can possibly reach it, so
// lights that are far away on screen are skipped without any per-light work.
vec3 pointLightContribution(vec3 worldPos, vec3 N, vec3 V, vec3 albedo, float metal, float rough, vec3 F0) {
    vec3 color = vec3(0.0);
    uint tileLights = 0xFFFFu;
    if (uLightTilesEnabled == 1) {
        float viewZ = max(dot(worldPos - uCameraPos, uCameraForward), uClusterNear);
        int slice = clamp(int(floor(log(viewZ / uClusterNear) * uClusterLogScale)), 0, uLightSlices - 1);
        ivec2 tile = ivec2(gl_FragCoord.xy) / uLightTileSize;
        tileLights = uint(texelFetch(uLightTileMask, ivec2(tile.x, tile.y + slice * uLightTilesY), 0).r + 0.5);
    }
    for (int i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (i >= uPointLightCount || tileLights == 0u) break;
        if ((tileLights & (1u << uint(i))) == 0u) continue;
        vec3 lp = uPointLightPosRadius[i].xyz;
        float lr = max(uPointLightPosRadius[i].w, 0.5);
        vec3 lc = uPointLightColorInt[i].rgb * uPointLightColorInt[i].w;
        vec3 toL = lp - worldPos;
        float d = length(toL);
        if (d < lr) {
            vec3 plDir = toL / max(d, 0.001);
            float att = 1.0 - (d / lr);
            att = att * att;
            color += evaluatePbrLight(N, V, plDir, lc * att * 2.2, albedo, metal, rough, F0);
        }
    }
    return color;
}

// Atmospheric aerial perspective + Mie solar scattering glow in distance fog.
vec3 applyAtmosphericFog(vec3 color, vec3 worldPos, vec3 V, vec3 L) {
    float dist = length(uCameraPos - worldPos);
    float fogFactor = clamp((dist - uFogStart) / max(uFogEnd - uFogStart, 1.0), 0.0, 1.0);
    float sunInscatter = pow(max(dot(-V, L), 0.0), 6.0);
    vec3 fogColor = mix(uSkyHorizon, uSunColor * 1.12, sunInscatter * 0.36);
    return mix(color, fogColor, fogFactor * fogFactor * 0.82);
}
