#version 430
// Splatted cloud, probe mode, web build: the baked quads. The same squares as cloud_quad.vs,
// but WebGL 2 has no storage buffers, so each quad {cell centre, ramp band} arrives as a
// per-instance vertex attribute. The frame of a sprite sheet is chosen by where that attribute
// starts in its buffer. (The header line is swapped for the ES 3.00 one at load time.)

in vec4 quad; // xyz cell centre, w ramp band; one per instance

uniform mat4 mvp;
uniform vec3 view_right;
uniform vec3 view_up;
uniform float snap;        // lattice cell size = the square's size before pixel_scale
uniform float pixel_scale;
uniform float rank_bias;   // depth (NDC) one rank pulls a square towards the viewer
uniform vec3 ramp[8];

out vec3 frag_color;

void main() {
  // one of 8 depth ranks from the parity of the cell's coordinates: see cloud_quad.vs
  ivec3 cell = ivec3(floor(quad.xyz / snap));
  float rank = float((cell.x & 1) + 2 * (cell.y & 1) + 4 * (cell.z & 1));

  const vec2 corners[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                  vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
  vec2 k = corners[gl_VertexID] * 0.5 * snap * pixel_scale;
  frag_color = ramp[clamp(int(quad.w), 0, 7)];
  gl_Position = mvp * vec4(quad.xyz + view_right * k.x + view_up * k.y, 1.0);
  gl_Position.z -= rank * rank_bias * gl_Position.w;
}
