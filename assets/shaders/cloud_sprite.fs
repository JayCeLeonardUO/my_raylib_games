#version 430
// One grid pixel of the cloud sprite per texel, nearest sampled. The depth written is not the
// flat square's: the texel's own depth is turned back into a world position (through the
// sprite render's inverse view-projection) and given the view camera's depth, so the cloud
// still sorts against the scene as a volume.

in vec2 uv;

uniform sampler2D tex_color;
uniform sampler2D tex_depth;
uniform mat4 sprite_inv; // inverse view-projection the sprite was rendered with
uniform mat4 view_vp;    // the view camera

out vec4 finalColor;

void main() {
  vec4 c = texture(tex_color, uv);
  if (c.a < 0.5)
    discard; // this grid pixel missed the cloud
  finalColor = vec4(c.rgb, 1.0);

  vec4 world = sprite_inv * vec4(uv * 2.0 - 1.0, texture(tex_depth, uv).r * 2.0 - 1.0, 1.0);
  vec4 clip = view_vp * vec4(world.xyz / world.w, 1.0);
  gl_FragDepth = clamp(clip.z / clip.w * 0.5 + 0.5, 0.0, 1.0);
}
