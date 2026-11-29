#version 330 core
// Voxel chunk vertex shader: unpacks the 8-byte vertex and places it in the world.
layout (location = 0) in uvec2 aPacked;

#include "voxel_common.glsl"

uniform mat4 uViewProj;
uniform vec3 uChunkOrigin; // World position (metres) of the chunk's (0,0,0) corner

out vec3 vWorldPos;
out float vAo;
flat out int vFace;
flat out int vLayer;
flat out float vBevel;
flat out float vRoughness;
flat out float vEmissive;

void main() {
    uint w0 = aPacked.x;
    uint w1 = aPacked.y;
    vWorldPos = uChunkOrigin + voxelLocalPosition(w0) * VOXEL_BLOCK_SIZE;
    vAo = voxelAo(w0);
    vFace = voxelFace(w0);
    vLayer = voxelLayer(w1);
    vBevel = voxelBevel(w1);
    vRoughness = voxelRoughness(w1);
    vEmissive = voxelEmissive(w1);
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
