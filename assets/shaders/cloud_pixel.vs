#version 430
// Splatted cloud, pixelated: puts the low-resolution cloud image back over the frame.
// A full-screen triangle made from gl_VertexID; no vertex attributes are read.

out vec2 uv;

void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  uv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
