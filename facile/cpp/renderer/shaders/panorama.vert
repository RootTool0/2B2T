#version 450
layout(push_constant) uniform Projection { mat4 view_proj; } camera;
layout(location = 0) out vec3 direction;

// Corner order from gfx/panorama.wgsl.
const int corners[36] = int[](
    4,7,6, 4,6,5,  5,6,2, 5,2,1,  1,2,3, 1,3,0,
    0,3,7, 0,7,4,  7,3,2, 7,2,6,  0,4,5, 0,5,1);

void main() {
  int i = corners[gl_VertexIndex];
  direction = vec3(((i ^ (i >> 1)) & 1) != 0 ? 1.0 : -1.0,
                   (i & 2) != 0 ? 1.0 : -1.0,
                   (i & 4) != 0 ? 1.0 : -1.0);
  gl_Position = camera.view_proj * vec4(direction, 1.0);
  // The menu target is sampled bottom-up, matching the original panorama.
  if (camera.view_proj[3].w < 0.0) {
    vec3 p = mat3(camera.view_proj) * direction;
    vec4 projection = camera.view_proj[3];
    gl_Position = vec4(projection.xy * p.xy, projection.z * p.z + projection.w, -p.z);
    return;
  }
  // WebGPU clip Y points up; the Vulkan viewport has positive height.
  gl_Position.y = -gl_Position.y;
}
