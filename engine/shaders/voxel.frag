#version 330 core
// Voxel chunk fragment shader (ADR 0001, KB 034).
//
// Greedy meshing merges many blocks into one big quad, so the quad itself knows nothing
// about individual blocks. Everything that makes each 0.5 m block look crafted is worked
// out here from the WORLD POSITION instead:
//   * texture coordinates (one texture repeat per block, never stretched),
//   * the rounded "bevel" on every block edge (the normal tilts outward near an edge, so
//     edges catch the light, plus a faint groove),
//   * a tiny per-block brightness variation so walls don't look like flat wallpaper.
// Lighting is the same PBR model every other surface uses (lighting.glsl).

in vec3 vWorldPos;
in float vAo;
flat in int vFace;
flat in int vLayer;
flat in float vBevel;
flat in float vRoughness;
flat in float vEmissive;

uniform sampler2DArray uBlockTextures;
uniform sampler2DArray uBlockNormals;  // <name>_n.png normal maps (flat where missing)
uniform float uNormalStrength;         // 0 = ignore normal maps, 1 = as authored
uniform float uBevelStrength;   // Global multiplier (graphics setting), 0 = flat
uniform float uWetness;
uniform vec4 uHighlight;        // xyz = block to outline (block coords), w = 1 if any (voxel.setHighlight)

#include "voxel_common.glsl"
#include "lighting.glsl"

out vec4 FragColor;

// Bevel profile across one block (t = 0..1): -1 at the low edge, +1 at the high edge,
// 0 in the middle. `w` is the bevel width as a fraction of the block.
float bevelProfile(float t, float w) {
    float lo = 1.0 - clamp(t / w, 0.0, 1.0);
    float hi = 1.0 - clamp((1.0 - t) / w, 0.0, 1.0);
    return hi * hi - lo * lo;
}

void main() {
    vec3 Nf = VOXEL_NORMALS[vFace];
    vec3 bp = vWorldPos / VOXEL_BLOCK_SIZE;              // Position in block units
    int axis = vFace / 2;                                // 0 = X face, 1 = Y face, 2 = Z face
    float s = (vFace % 2 == 0) ? 1.0 : -1.0;

    // In-plane axes (world) and texture coordinates. Side textures keep "up" pointing up and
    // are never mirrored when seen from outside the block.
    // T and B point along +u and +v of the texture: the normal map's x and y axes.
    vec3 axA;
    vec3 axB;
    vec2 uv;
    vec3 T;
    vec3 B;
    if (axis == 0) {
        axA = vec3(0.0, 0.0, 1.0);
        axB = vec3(0.0, 1.0, 0.0);
        uv = vec2(-s * bp.z, -bp.y);
        T = vec3(0.0, 0.0, -s);
        B = vec3(0.0, -1.0, 0.0);
    } else if (axis == 1) {
        axA = vec3(1.0, 0.0, 0.0);
        axB = vec3(0.0, 0.0, 1.0);
        uv = vec2(bp.x, s * bp.z);
        T = vec3(1.0, 0.0, 0.0);
        B = vec3(0.0, 0.0, s);
    } else {
        axA = vec3(1.0, 0.0, 0.0);
        axB = vec3(0.0, 1.0, 0.0);
        uv = vec2(s * bp.x, -bp.y);
        T = vec3(s, 0.0, 0.0);
        B = vec3(0.0, -1.0, 0.0);
    }
    float pa = dot(bp, axA);
    float pb = dot(bp, axB);
    vec2 local = fract(vec2(pa, pb));

    // Fade the bevel out where a block edge is thinner than a pixel (no shimmering far away).
    float pixelSize = max(fwidth(pa), fwidth(pb));
    const float kBevelWidth = 0.11;
    float detailFade = 1.0 - smoothstep(kBevelWidth * 0.35, kBevelWidth * 1.4, pixelSize);
    float strength = vBevel * uBevelStrength * detailFade;
    float ta = bevelProfile(local.x, kBevelWidth);
    float tb = bevelProfile(local.y, kBevelWidth);
    vec3 N = normalize(Nf + (axA * ta + axB * tb) * (0.95 * strength));
    float edgeMask = max(abs(ta), abs(tb));

    // Surface detail from the normal map (cracks, mortar, bark...), on top of the bevel.
    vec3 nm = texture(uBlockNormals, vec3(uv, float(vLayer))).xyz * 2.0 - 1.0;
    nm.xy *= uNormalStrength;
    N = normalize(T * nm.x + B * nm.y + N * max(nm.z, 0.05));

    vec4 texel = texture(uBlockTextures, vec3(uv, float(vLayer)));
    vec3 albedo = pow(texel.rgb, vec3(2.2));

    // Per-block brightness variation (+-5%) from a hash of the block's integer position.
    vec3 cell = floor(bp - Nf * 0.5);
    float h = hash21(cell.xz + vec2(cell.y * 17.31, cell.y * 3.73));
    albedo *= 0.95 + 0.10 * h;
    albedo *= 1.0 - 0.16 * edgeMask * edgeMask * strength; // Soft groove where blocks meet

    float rough = clamp(vRoughness + (h - 0.5) * 0.06, 0.06, 1.0);
    float metal = 0.0;
    if (uWetness > 0.01 && Nf.y > 0.5) {
        albedo *= 1.0 - 0.30 * uWetness;
        rough = mix(rough, 0.18, uWetness * 0.55);
    }
    vec3 F0 = vec3(0.04);

    vec3 L = normalize(uSunDir);
    vec3 V = normalize(uCameraPos - vWorldPos);

    // Ambient occlusion from the mesher (0 = deep crease, 1 = open), softened with a curve.
    float ao = mix(0.30, 1.0, vAo * (2.0 - vAo));

    // Shadows use the flat face normal: bevelled normals would make the shadow bias wobble.
    float shadowVis = computeShadowVisibility(vWorldPos, Nf, L) * cloudShadowFactor(vWorldPos);
    vec3 directSun = evaluatePbrLight(N, V, L, uSunColor * 3.35, albedo, metal, rough, F0) * shadowVis;

    vec3 ambient = hemisphereAmbient(N, albedo, metal) + environmentSpecular(N, V, rough, F0);
    vec3 emissive = albedo * vEmissive * 3.0;

    vec3 color = ambient * ao + directSun * mix(0.65, 1.0, ao) + emissive;
    color += pointLightContribution(vWorldPos, N, V, albedo, metal, rough, F0) * mix(0.5, 1.0, ao);
    color = applyAtmosphericFog(color, vWorldPos, V, L);

    // Outline of the highlighted block (the one under the crosshair). The face belongs to the
    // block just behind it, so step half a block-epsilon against the normal to find it. The
    // line keeps a constant width in pixels at any distance.
    if (uHighlight.w > 0.5 && all(equal(floor(bp - Nf * 0.01), uHighlight.xyz))) {
        float edge = min(min(local.x, 1.0 - local.x), min(local.y, 1.0 - local.y));
        float width = max(pixelSize * 2.0, 0.014);
        float line = 1.0 - smoothstep(width * 0.5, width * 1.4, edge);
        color = mix(color * 1.08, vec3(0.02, 0.02, 0.025), line * 0.85);
    }

    float reflectivity = clamp((1.0 - rough) * 0.10, 0.0, 1.0);
    FragColor = vec4(clamp(color, vec3(0.0), vec3(48.0)), reflectivity);
}
