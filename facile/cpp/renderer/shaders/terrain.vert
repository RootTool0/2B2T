#version 450
#include "world.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec4 surface;
layout(location=0) out vec3 relative;
layout(location=1) out vec2 uv;
layout(location=2) flat out float axis;
layout(location=3) flat out int material;

void main() {
  relative = position - frame.eyeTime.xyz;
  uv = surface.xy;
  axis = surface.z;
  material = int(surface.w);
  gl_Position = frame.vp * vec4(relative, 1.0);
  gl_Position.y = -gl_Position.y;
}
