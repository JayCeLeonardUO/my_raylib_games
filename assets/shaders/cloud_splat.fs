#version 430
// Splatted cloud: plain grey. Lighting uses a mix of the sphere's own normal and the cloud
// SDF's normal at the splat; leaning on the SDF normal makes the balls read as one mass.

in vec3 frag_sphere_normal;
in vec3 frag_cloud_normal;
in vec3 frag_world;

uniform vec3 sun_dir;       // towards the sun, normalized
uniform vec3 cloud_color;
uniform float normal_blend; // 0 = sphere normal (see every ball), 1 = cloud normal (one smooth mass)
uniform float base_y;
uniform float top_y;

// pixelated mode: the whole sphere is one ramp colour, the band cloud_splat.comp chose for this
// splat in world space. Nothing here depends on the camera or on which part of the sphere is hit.
uniform int use_ramp;
uniform vec3 ramp[8]; // dark to light
flat in int frag_band;
// use_ramp == 3, the first pixelated version: each fragment picks its ramp colour from its own
// light value. What a grid cell shows then depends on which part of which sphere it happens to
// hit, so the colours shimmer as the camera moves.
uniform int ramp_count;
uniform float dither; // 0 = hard bands, 1 = neighbouring ramp colours fully mixed in a 4x4 pattern

out vec4 finalColor;

void main() {
  if (use_ramp == 2) {
    finalColor = vec4(float(frag_band) / 255.0, 0.0, 0.0, 1.0); // the band itself, for the probes
    return;
  }
  if (use_ramp == 1) {
    finalColor = vec4(ramp[clamp(frag_band, 0, 7)], 1.0);
    return;
  }
  vec3 n = normalize(mix(normalize(frag_sphere_normal), frag_cloud_normal, normal_blend));
  float wrap = dot(n, sun_dir) * 0.5 + 0.5;                    // wrapped lambert: no hard terminator
  float height = clamp((frag_world.y - base_y) / max(top_y - base_y, 0.001), 0.0, 1.0);
  float light = 0.35 + 0.65 * wrap * wrap;
  light *= mix(0.6, 1.0, height);                              // darker underside
  if (use_ramp == 0) {
    finalColor = vec4(cloud_color * light, 1.0);
    return;
  }
  // use_ramp == 3. light runs from about 0.2 (shaded underside) to 1.0; spread that over the
  // ramp. Most of the cloud is near full light, so the curve gives the darker colours a fair share.
  float t = pow(clamp((light - 0.2) / 0.8, 0.0, 1.0), 1.8) * float(ramp_count);
  const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,
                                    3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
  ivec2 px = ivec2(gl_FragCoord.xy) & 3; // gl_FragCoord is in grid cells here: the target is low resolution
  t += ((bayer[px.y * 4 + px.x] + 0.5) / 16.0 - 0.5) * dither;
  finalColor = vec4(ramp[clamp(int(floor(t)), 0, ramp_count - 1)], 1.0);
}
