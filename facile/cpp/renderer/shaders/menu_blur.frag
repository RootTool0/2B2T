#version 450
layout(binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 color;
layout(push_constant) uniform Menu {
  layout(offset = 64) int radius;
  int vertical, finalPass, srgb;
  int guiHeight, top, bottom, inventory;
  int flipY, guiWidth, listWidth, listGap;
} menu;

// One pair of texels per linear lookup, then the odd texel at the far end.
vec3 box(vec2 uv, vec2 stepUV) {
  if (menu.radius == 0) {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if (menu.flipY != 0) pixel.y = textureSize(source, 0).y - 1 - pixel.y;
    return texelFetch(source, pixel, 0).rgb;
  }
  vec3 sum = vec3(0.0);
  for (int i = -menu.radius; i < menu.radius; i += 2)
    sum += textureLod(source, uv + (float(i) + 0.5) * stepUV, 0.0).rgb;
  sum += 0.5 * textureLod(source, uv + float(menu.radius) * stepUV, 0.0).rgb;
  return sum / (float(menu.radius) + 0.5);
}

vec3 linearize(vec3 v) {
  return mix(pow((v + 0.055) / 1.055, vec3(2.4)), v / 12.92, lessThanEqual(v, vec3(0.04045)));
}

void main() {
  vec2 size = vec2(textureSize(source, 0));
  vec2 uv = gl_FragCoord.xy / size;
  vec2 axis = menu.vertical != 0 ? vec2(0, menu.flipY != 0 ? 1 : -1) : vec2(1, 0);
  vec3 rgb = box(uv, axis / size);
  if (menu.finalPass != 0) {
    // GUI backgrounds are blended in the original 8-bit target, before sRGB presentation.
    vec3 bytes = round(rgb * 255.0);
    if (menu.inventory != 0) {
      bytes = round(mix(bytes, vec3(16), (192.0 + 16.0 * uv.y) / 255.0));
    } else {
      bytes = round(bytes * (191.0 / 255.0));
      int y = int(uv.y * float(menu.guiHeight));
      // Pack selection has two lists separated by an uncovered center gutter.
      int x = int(uv.x * float(menu.guiWidth)) - menu.guiWidth / 2;
      int column = (x < 0 ? -1 - x : x) - menu.listGap / 2;
      bool inside = menu.listWidth == 0 || (column >= 0 && column < menu.listWidth);
      if (inside && menu.bottom > menu.top) {
        if (y >= menu.top && y < menu.bottom) bytes = round(bytes * (143.0 / 255.0));
        else if (y == menu.top - 1 || y == menu.bottom) bytes = round(bytes * (64.0 / 255.0));
        else if (y == menu.top - 2 || y == menu.bottom + 1) bytes = round(bytes * 0.8) + 51.0;
      }
    }
    rgb = bytes / 255.0;
    if (menu.srgb != 0) rgb = linearize(rgb);
  }
  color = vec4(rgb, 1.0);
}
