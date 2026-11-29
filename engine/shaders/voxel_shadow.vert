#version 330 core
// Voxel chunks in the sun's shadow maps (depth only; paired with shadow.frag).
layout (location = 0) in uvec2 aPacked;

#include "voxel_common.glsl"

uniform mat4 uLightViewProj;
uniform vec3 uChunkOrigin;

void main() {
    vec3 worldPos = uChunkOrigin + voxelLocalPosition(aPacked.x) * VOXEL_BLOCK_SIZE;
    gl_Position = uLightViewProj * vec4(worldPos, 1.0);
}
