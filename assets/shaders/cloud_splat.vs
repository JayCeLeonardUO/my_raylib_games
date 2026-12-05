#version 430
// Splatted cloud, step 2: one unit sphere per splat, placed straight from the buffer
// cloud_splat.comp filled. No per-instance vertex attributes: gl_InstanceID indexes the SSBO.

in vec3 vertexPosition;
in vec3 vertexNormal;

struct Splat {
  vec4 pos_radius;
  vec4 normal_band; // xyz SDF normal, w ramp band chosen by cloud_splat.comp
};
layout(std430, binding = 1) readonly buffer Splats { Splat splats[]; };

uniform mat4 mvp;

out vec3 frag_sphere_normal;
out vec3 frag_cloud_normal;
out vec3 frag_world;
flat out int frag_band;

void main() {
  Splat s = splats[gl_InstanceID];
  vec3 world = s.pos_radius.xyz + vertexPosition * s.pos_radius.w;
  frag_sphere_normal = vertexNormal;
  frag_cloud_normal = s.normal_band.xyz;
  frag_band = int(s.normal_band.w);
  frag_world = world;
  gl_Position = mvp * vec4(world, 1.0);
}
