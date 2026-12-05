#version 430
// Splatted cloud, probe mode: the baked quads. One viewer-facing square per entry of the quad
// list cloud_bake.comp built, read by gl_InstanceID; 6 vertices from gl_VertexID, no attributes.
// Nothing is sampled here: where each square is and which ramp band it has were decided at bake.

struct Quad {
  vec4 pos_band; // xyz cell centre, w ramp band
};
layout(std430, binding = 3) readonly buffer Quads { Quad quads[]; };

uniform mat4 mvp;
uniform vec3 view_right;
uniform vec3 view_up;
uniform float snap;        // lattice cell size = the square's size before pixel_scale
uniform float pixel_scale;
uniform float rank_bias;   // depth (NDC) one rank pulls a square towards the viewer
uniform vec3 ramp[8];
uniform int first_quad; // where the frame to show starts in the list; the draw count ends it

out vec3 frag_color;

void main() {
  vec4 q = quads[first_quad + gl_InstanceID].pos_band;
  // Overlapping squares all face the viewer, so neighbours at nearly the same distance are
  // nearly coplanar. One of 8 depth ranks from the parity of the cell's coordinates: any two
  // cells close enough to overlap differ in a parity, so the same one always wins.
  ivec3 cell = ivec3(floor(q.xyz / snap));
  float rank = float((cell.x & 1) + 2 * (cell.y & 1) + 4 * (cell.z & 1));

  const vec2 corners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
  vec2 k = corners[gl_VertexID] * 0.5 * snap * pixel_scale;
  frag_color = ramp[clamp(int(q.w), 0, 7)];
  gl_Position = mvp * vec4(q.xyz + view_right * k.x + view_up * k.y, 1.0);
  gl_Position.z -= rank * rank_bias * gl_Position.w;
}
