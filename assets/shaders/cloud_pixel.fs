#version 430
// Splatted cloud, pixelated: nearest-sample the low-resolution cloud image, so every block of
// screen pixels shows one grid sample. The low-resolution depth is written too, so the blocky
// cloud still sorts against everything else in the scene.

in vec2 uv;

uniform sampler2D tex_color;
uniform sampler2D tex_depth;

out vec4 finalColor;

void main() {
  vec4 c = texture(tex_color, uv);
  if (c.a < 0.5)
    discard; // this grid cell missed the cloud
  finalColor = vec4(c.rgb, 1.0);
  gl_FragDepth = texture(tex_depth, uv).r;
}
