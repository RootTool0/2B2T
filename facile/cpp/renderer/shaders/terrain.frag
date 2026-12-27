#version 450
#include "world.glsl"
layout(location=0) in vec3 relative;
layout(location=1) in vec2 uv;
layout(location=2) flat in float axis;
layout(location=3) flat in int material;
layout(location=0) out vec4 color;

vec4 waterTexel() {
  int slot = int(axis == 0.0 ? frame.sun.x : frame.sun.y);
  ivec2 origin = ivec2(slot % 8, slot / 8) * 32;
  ivec2 pixel = clamp(ivec2(uv * 32.0), ivec2(0), ivec2(31));
  return texelFetch(atlas, ivec3(origin + pixel, int(frame.sun.z)), 0);
}

void main() {
  float cylindrical = max(length(relative.xz), abs(relative.y));
  bool submerged = frame.fog.w < 0.0;
  float f = max(linearFog(length(relative), submerged ? frame.fog.w : 0.0, submerged ? frame.sky.x : 1024.0),
                linearFog(cylindrical, submerged ? frame.sky.y : frame.fog.w, frame.sky.w));
  // Player faces encode the atlas layer as -1-layer and supply their own lighting.
  if (material < 0) {
    vec4 pixel = texture(atlas, vec3(uv, -1 - material));
    if (pixel.a < 0.5) discard;
    color = vec4(mix(pixel.rgb * axis * frame.sun.w, frame.fog.rgb, f), 1.0);
    return;
  }
  // TerrainMaterial: ground, water, lava, dirt, stone, natural stone variants,
  // wood and leaves.
  float layer = axis == 0.0 ? 0.0 : uv.y < 1.0 ? 1.0 : uv.y < 4.0 ? 2.0 : 3.0;
  if (material == 3) layer = 2.0;
  if (material == 4) layer = 3.0;
  // Oak log sits at kOakLogLayer = 23; four leaves/planks/table layers precede the tail end.
  float oak = float(textureSize(atlas, 0).z - 9);
  if (material == 10) layer = axis == 0.0 ? oak + 1.0 : oak;
  if (material == 11) layer = oak + 2.0;
  if (material == 12) layer = axis == 1.0 ? oak + 1.0 : oak;
  if (material == 13) layer = axis == 2.0 ? oak + 1.0 : oak;
  if (material == 21) layer = oak + 3.0;
  if (material == 22) layer = axis == 0.0 ? oak + 4.0 : oak + 5.0;
  if (material == 23) layer = oak + 6.0;
  if (material == 24) layer = oak + 7.0;
  if (material == 25) layer = oak + 8.0;
  // Tree decorations run from Vine to NestFront, immediately before oak.
  if (material >= 14 && material <= 20) layer = oak - 7.0 + float(material - 14);
  bool rotateBark = (material == 12 && axis != 1.0) || (material == 13 && axis == 1.0);
  vec4 pixel = material == 1 ? waterTexel() : texture(atlas, vec3(fract(rotateBark ? uv.yx : uv), layer));
  if ((material == 11 || (material >= 14 && material <= 16)) && pixel.a < 0.5) discard;
  vec3 texel = pixel.rgb;
  if (material == 2) texel = vec3(1.0, 0.10, 0.003);
  if (material == 5) texel *= vec3(1.00, 0.91, 0.69);
  if (material == 6) texel *= vec3(0.72, 0.70, 0.66);
  if (material == 7) texel *= vec3(0.88, 0.58, 0.50);
  if (material == 8) texel *= vec3(0.78, 0.80, 0.78);
  if (material == 9) texel *= vec3(0.94, 0.92, 0.87);
  // Stronger face occlusion gives the voxel world readable cast-shadow cues.
  float shade = axis == 0.0 || axis == 3.0 ? 1.0 : axis == 1.0 ? 0.48 : 0.68;
  vec3 lit = texel * (shade * shade) * frame.sun.w;
  // During the terrain pass sun.xyz holds the selected block's center.
  vec3 delta = abs(relative - (frame.sun.xyz - frame.eyeTime.xyz));
  vec2 face = axis == 0.0 ? delta.xz : axis == 1.0 ? delta.yz : delta.xy;
  if (material != 1 && all(lessThanEqual(delta, vec3(0.5001))) && max(face.x, face.y) > 0.489)
    lit *= 0.15;
  color = vec4(mix(lit, frame.fog.rgb, f), material == 1 ? pixel.a : 1.0);
}
