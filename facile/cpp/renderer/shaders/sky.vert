#version 450
#include "world.glsl"
layout(location=0) out vec3 ray;
void main() {
  vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
  gl_Position = vec4(p, 0.0, 1.0);
  ray = (inverse(frame.vp) * vec4(p.x, -p.y, 1.0, 1.0)).xyz;
}
