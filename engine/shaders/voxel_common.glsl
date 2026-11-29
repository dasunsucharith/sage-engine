// voxel_common.glsl: decoding of the packed voxel vertex (see engine/include/sage/voxel/chunk_mesher.h).
//   word0: x (6 bits) | y (6) | z (6) | face (3) | ao (2)
//   word1: texture layer (12 bits) | bevel (4) | roughness (8) | emissive (4)

const float VOXEL_BLOCK_SIZE = 0.5; // Metres per block

const vec3 VOXEL_NORMALS[6] = vec3[6](
    vec3(1.0, 0.0, 0.0), vec3(-1.0, 0.0, 0.0),
    vec3(0.0, 1.0, 0.0), vec3(0.0, -1.0, 0.0),
    vec3(0.0, 0.0, 1.0), vec3(0.0, 0.0, -1.0));

vec3 voxelLocalPosition(uint w0) {
    return vec3(float(w0 & 63u), float((w0 >> 6) & 63u), float((w0 >> 12) & 63u));
}
int voxelFace(uint w0) { return int((w0 >> 18) & 7u); }
float voxelAo(uint w0) { return float((w0 >> 21) & 3u) / 3.0; }
int voxelLayer(uint w1) { return int(w1 & 4095u); }
float voxelBevel(uint w1) { return float((w1 >> 12) & 15u) / 15.0; }
float voxelRoughness(uint w1) { return float((w1 >> 16) & 255u) / 255.0; }
float voxelEmissive(uint w1) { return float((w1 >> 24) & 15u) / 15.0; }
