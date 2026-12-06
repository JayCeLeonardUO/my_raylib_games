#version 430
// Splatted cloud on the web, step 2: one unit sphere per splat. WebGL 2 has no shader storage
// buffers, so the splats (saved by the desktop build, see SplatCloud::System::save_splats) come
// in as two per-instance vertex attributes instead of being indexed by gl_InstanceID.
// (The "#version 430" line is swapped for the ES 3.00 header when the web build loads this.)

in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 splat_pos_radius;  // per instance: xyz world position, w sphere radius
in vec4 splat_normal_band; // per instance: xyz SDF normal, w ramp band

uniform mat4 mvp;

out vec3 frag_sphere_normal;
out vec3 frag_cloud_normal;
out vec3 frag_world;
flat out int frag_band;

void main() {
  vec3 world = splat_pos_radius.xyz + vertexPosition * splat_pos_radius.w;
  frag_sphere_normal = vertexNormal;
  frag_cloud_normal = splat_normal_band.xyz;
  frag_band = int(splat_normal_band.w);
  frag_world = world;
  gl_Position = mvp * vec4(world, 1.0);
}
