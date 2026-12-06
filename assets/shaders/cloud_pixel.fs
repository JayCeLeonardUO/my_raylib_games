#version 430
// Splatted cloud, pixelated: nearest-sample the low-resolution cloud image, so every block of
// screen pixels shows one grid sample. The low-resolution depth is written too, so the blocky
// cloud still sorts against everything else in the scene.

in vec2 uv;

uniform sampler2D tex_color;
uniform sampler2D tex_depth;
// near, far of the low-resolution pass (wrapped tightly round the cloud, so overlapping spheres
// do not z-fight) and of the scene the image is put back into
uniform vec2 pass_range;
uniform vec2 scene_range;

out vec4 finalColor;

void main() {
  vec4 c = texture(tex_color, uv);
  if (c.a < 0.5)
    discard; // this grid cell missed the cloud
  finalColor = vec4(c.rgb, 1.0);
  // the stored depth is in the pass's range: back to a distance, then into the scene's range
  float n = pass_range.x, f = pass_range.y, N = scene_range.x, F = scene_range.y;
  float z = 2.0 * n * f / (f + n - (texture(tex_depth, uv).r * 2.0 - 1.0) * (f - n));
  gl_FragDepth = ((F + N - 2.0 * N * F / z) / (F - N)) * 0.5 + 0.5;
}
