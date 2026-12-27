layout(push_constant) uniform World {
  mat4 vp;
  vec4 eyeTime;
  vec4 fog;
  vec4 sky;
  vec4 sun;
} frame;
layout(binding = 0) uniform sampler2DArray atlas;

float linearFog(float d, float start, float end) {
  if (d <= start) return 0.0;
  if (d >= end) return 1.0;
  return (d - start) / (end - start);
}
