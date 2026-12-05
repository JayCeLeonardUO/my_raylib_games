#version 430
// Splatted cloud, pixelated and locked to the world.
//
// The low-resolution cloud image was rendered from a fixed capture camera, not from the camera
// you are looking through. This pass turns every pixel of that image back into a place in the
// world (its depth through the capture camera's inverse view-projection) and draws one square
// there, facing the viewer. Moving the view camera therefore never re-samples the grid: the same
// pixels stay at the same world positions, they are only seen from somewhere else.
//
// One instance per grid pixel, 6 vertices each, built from gl_VertexID; no attributes are read.

uniform sampler2D tex_color;
uniform sampler2D tex_depth;
uniform ivec2 grid;        // size of the low-resolution image
uniform mat4 capture_inv;  // inverse view-projection of the capture camera
uniform mat4 mvp;          // the viewer
uniform vec3 view_right;
uniform vec3 view_up;
uniform float pixel_scale; // 1 = squares exactly tile when seen from the capture camera
uniform float snap;        // > 0: move each square to the centre of its cell in a world lattice this wide
uniform float rank_bias;   // depth (NDC) one rank pulls a snapped square towards the viewer
uniform int color_is_band; // 1: tex_color.r holds a ramp band (probe images), look it up in ramp
uniform vec3 ramp[8];

out vec3 frag_color;

vec3 unproject(vec2 ndc, float depth) {
  vec4 w = capture_inv * vec4(ndc, depth * 2.0 - 1.0, 1.0);
  return w.xyz / w.w;
}

void main() {
  ivec2 cell = ivec2(gl_InstanceID % grid.x, gl_InstanceID / grid.x);
  vec4 c = texelFetch(tex_color, cell, 0);
  if (c.a < 0.5) {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // this grid pixel missed the cloud: clip it away
    frag_color = vec3(0.0);
    return;
  }
  float depth = texelFetch(tex_depth, cell, 0).r;
  vec2 ndc = (vec2(cell) + 0.5) / vec2(grid) * 2.0 - 1.0;
  vec3 pos = unproject(ndc, depth);
  // world size of one grid pixel at that depth: the distance to the next pixel's centre
  float size = distance(pos, unproject(ndc + vec2(2.0 / float(grid.x), 0.0), depth));
  // Several probes see the same piece of surface, each with its own texel grid. Snapping puts
  // all of their squares for one lattice cell in exactly the same place, so the cloud is built
  // from one regular set of squares instead of several overlapping, offset ones.
  float rank = 0.0;
  if (snap > 0.0) {
    ivec3 cell = ivec3(floor(pos / snap));
    pos = (vec3(cell) + 0.5) * snap;
    size = snap; // exactly, so squares from different probes in one cell are identical
    // Overlapping squares all face the viewer, so neighbours at nearly the same distance are
    // nearly coplanar and their depths tie: which one shows flips with the slightest camera
    // move. Give every cell one of 8 depth ranks from the parity of its coordinates. Any two
    // cells close enough to overlap differ in at least one parity, so they never share a rank
    // and the same one always wins.
    rank = float((cell.x & 1) + 2 * (cell.y & 1) + 4 * (cell.z & 1));
  }

  const vec2 corners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
  vec2 k = corners[gl_VertexID] * 0.5 * size * pixel_scale;
  frag_color = color_is_band != 0 ? ramp[clamp(int(c.r * 255.0 + 0.5), 0, 7)] : c.rgb;
  gl_Position = mvp * vec4(pos + view_right * k.x + view_up * k.y, 1.0);
  gl_Position.z -= rank * rank_bias * gl_Position.w;
}
