#version 450
#include "world.glsl"
layout(location=0) in vec3 ray;
layout(location=0) out vec4 color;

// terrain.wgsl disc_distance, projected onto the upper octagon.
vec3 skyDisc(vec3 d) {
  if (d.y <= 0.0) return frame.fog.rgb;
  vec2 a = abs(d.xz * (16.0 / d.y));
  float s = max(a.x, a.y) + 0.41421356237 * min(a.x, a.y);
  if (s > 512.0) return frame.fog.rgb;
  vec2 dist = mix(vec2(16.0), vec2(length(vec2(512.0, 16.0)), 512.0), s / 512.0);
  float f = max(linearFog(dist.x, 0.0, 512.0), linearFog(dist.y, 512.0, 512.0));
  return mix(frame.sky.rgb, frame.fog.rgb, f);
}

vec3 celestial(vec3 d, vec3 axis, float layer, float extent) {
  float depth = dot(axis, d);
  if (depth <= 0.0) return vec3(0.0);
  vec2 uv = vec2(d.z, dot(d.xy, vec2(-axis.y, axis.x))) / (depth * extent) + 0.5;
  if (any(greaterThan(abs(uv - 0.5), vec2(0.5)))) return vec3(0.0);
  vec4 sprite = textureLod(atlas, vec3(uv, layer), 0.0);
  return sprite.rgb * sprite.a;
}

void main() {
  if (frame.fog.w < 0.0) {
    color = vec4(frame.fog.rgb, 1.0);
    return;
  }
  vec3 d = normalize(ray);
  vec3 result = skyDisc(d);
  vec3 sun = vec3(frame.sun.xy, 0.0);
  result += celestial(d, sun, 5.0, 0.6) + celestial(d, -sun, 6.0 + frame.sun.z, 0.4);
  if (d.y > 0.0) {
    float t = (192.33 - frame.eyeTime.y) / d.y;
    vec2 pos = frame.eyeTime.xz + t * d.xz + vec2(frame.eyeTime.w * 0.03, 3.96);
    vec4 cloud = textureLod(atlas, vec3(fract(pos / (256.0 * 12.0)), 4.0), 0.0);
    float opacity = 0.8 * (1.0 - linearFog(t, 256.0, 768.0));
    if (t > 0.0 && cloud.a > 0.0) result = mix(result, cloud.rgb * frame.sun.w, opacity);
  }
  color = vec4(result, 1.0);
}
