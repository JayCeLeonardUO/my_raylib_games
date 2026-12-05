#version 430
// Splatted cloud, pixelated with the grid pinned to the cloud: the low-resolution cloud image is
// drawn as one square standing at the cloud's centre and facing the camera. The image was
// rendered from the view camera's position looking at that centre, so this square is exactly
// that render's image plane. 6 vertices built from gl_VertexID; no attributes are read.

uniform mat4 mvp;
uniform vec3 center;
uniform vec3 axis_right; // already scaled to half the sprite's width
uniform vec3 axis_up;

out vec2 uv;

void main() {
  const vec2 corners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
  vec2 k = corners[gl_VertexID];
  uv = k * 0.5 + 0.5;
  gl_Position = mvp * vec4(center + axis_right * k.x + axis_up * k.y, 1.0);
}
