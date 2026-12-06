// Volumetric fog for entity_demo: everything it takes to draw it, in one file. Settings, the GLSL,
// the shader and reduced-size target it owns, the draw pass and its settings panel.
//
// It is not an entity: there is one, it lives in State as ctx.v_fog, and update() (update.c) draws
// it as a screen pass over the finished frame. Each function takes the fog and the game context;
// the VFogCtx concept below lists the fields the fog reads from the context (the camera, and the
// point lights with their shadow cubes) and is checked at compile time where the function is called.
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp.
// It is C++ despite the extension and is not compiled on its own.
//
//   vfog_init(fog)                  once, after the window exists: loads the shader
//   vfog_wanted(fog, ctx)           should the pass run this frame
//   vfog_draw(fog, ctx)             the pass
//   vfog_imgui(fog, ctx)            the "Volumetric Fog" section of the Scene panel

// Volumetric fog: ray-marched fBm noise, lit by up to 6 point lights through their shadow cubes, so
// casters leave dark shafts in the fog. One full-screen pass after the point-light shading. Each
// pixel's ray is marched from the camera to the scene depth (or maxDist); every step adds
// in-scattered light (ambient + each unshadowed light) and removes transmittance. Output is
// premultiplied: rgb = light scattered toward the camera, a = 1 - transmittance.
static const char* const VOLUMETRIC_FOG_FS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;      // nearest linear view depth / zFar (RenderAPI::dof_depth)\n"
    "uniform samplerCube shadowCube0; // one shadow cube per light; GLSL 330 cannot index a sampler\n"
    "uniform samplerCube shadowCube1; // array with a loop variable, hence six names + cubeDist()\n"
    "uniform samplerCube shadowCube2;\n"
    "uniform samplerCube shadowCube3;\n"
    "uniform samplerCube shadowCube4;\n"
    "uniform samplerCube shadowCube5;\n"
    "uniform vec3 camPos;\n"
    "uniform vec3 camForward;\n"
    "uniform vec3 camRight;\n"
    "uniform vec3 camUp;\n"
    "uniform vec2 tanHalfFov;\n"
    "uniform float zFar;\n"
    "uniform float time;\n"
    "uniform int steps;\n"
    "uniform float density;\n"
    "uniform float maxDist;\n"
    "uniform float noiseScale;\n"
    "uniform float noiseAmount;       // 0 = even fog, 1 = full fBm clumps\n"
    "uniform float wind;\n"
    "uniform float fogTop;            // world y where the fog ends\n"
    "uniform float fogFade;           // world units over which it thins out below fogTop\n"
    "uniform vec3 ambient;            // light the fog has everywhere\n"
    "uniform float scatter;           // gain on point-light in-scattering\n"
    "uniform int lightCount;\n"
    "uniform vec3 lightPos[6];\n"
    "uniform vec3 lightColor;         // already times intensity\n"
    "uniform float radius;\n"
    "uniform float farPlane;\n"
    "uniform float bias;\n"
    "out vec4 finalColor;\n"
    "\n"
    "float hash(vec3 p) {\n"
    "  p = fract(p * 0.3183099 + 0.1);\n"
    "  p *= 17.0;\n"
    "  return fract(p.x * p.y * p.z * (p.x + p.y + p.z));\n"
    "}\n"
    "float noise(vec3 x) {\n"
    "  vec3 i = floor(x);\n"
    "  vec3 f = fract(x);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x),\n"
    "                 mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
    "             mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x),\n"
    "                 mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
    "}\n"
    "float fbm(vec3 p) {\n"
    "  float a = 0.5;\n"
    "  float s = 0.0;\n"
    "  for (int i = 0; i < 4; i++) {\n"
    "    s += a * noise(p);\n"
    "    p = p * 2.02 + vec3(13.1, 7.7, 3.3);\n"
    "    a *= 0.5;\n"
    "  }\n"
    "  return s;\n"
    "}\n"
    "float cubeDist(int i, vec3 v) {\n"
    "  if (i == 0) return texture(shadowCube0, v).r;\n"
    "  if (i == 1) return texture(shadowCube1, v).r;\n"
    "  if (i == 2) return texture(shadowCube2, v).r;\n"
    "  if (i == 3) return texture(shadowCube3, v).r;\n"
    "  if (i == 4) return texture(shadowCube4, v).r;\n"
    "  return texture(shadowCube5, v).r;\n"
    "}\n"
    "void main() {\n"
    "  float raw = texture(texture0, fragTexCoord).r;\n"
    "  vec2 ndc = fragTexCoord * 2.0 - 1.0;\n"
    "  // ray with 1 unit of view depth per unit of s, so s compares directly with the stored depth\n"
    "  vec3 ray = camForward + camRight * (ndc.x * tanHalfFov.x) + camUp * (ndc.y * tanHalfFov.y);\n"
    "  float rayLen = length(ray);\n"
    "  float sMax = min(raw >= 0.9999 ? maxDist : raw * zFar, maxDist); // stop at the scene\n"
    "  float ds = sMax / float(steps);\n"
    "  // per-pixel start offset: trades the banding of a fixed step for fine grain\n"
    "  float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "  vec3 drift = vec3(time * wind, 0.0, time * wind * 0.6);\n"
    "  float T = 1.0;          // how much of the scene behind still gets through\n"
    "  vec3 acc = vec3(0.0);   // light scattered toward the camera so far\n"
    "  for (int i = 0; i < 128; i++) {\n"
    "    if (i >= steps) break;\n"
    "    vec3 p = camPos + ray * ((float(i) + jitter) * ds);\n"
    "    float h = clamp((fogTop - p.y) / fogFade, 0.0, 1.0);\n"
    "    if (h <= 0.0) continue;\n"
    "    float n = fbm(p * noiseScale + drift);\n"
    "    float d = density * h * mix(1.0, smoothstep(0.25, 0.75, n) * 1.6, noiseAmount);\n"
    "    if (d <= 0.0005) continue;\n"
    "    vec3 light = ambient;\n"
    "    for (int k = 0; k < 6; k++) {\n"
    "      if (k >= lightCount) break;\n"
    "      vec3 v = p - lightPos[k];\n"
    "      float dl = length(v);\n"
    "      if (dl >= radius) continue;\n"
    "      if (dl > cubeDist(k, v) * farPlane + bias) continue;   // a caster is between light and fog: shaft\n"
    "      float a = 1.0 - dl / radius;\n"
    "      light += lightColor * (a * a) * scatter;\n"
    "    }\n"
    "    float stepT = exp(-d * ds * rayLen);\n"
    "    acc += T * (1.0 - stepT) * light;\n"
    "    T *= stepT;\n"
    "    if (T < 0.01) break;\n"
    "  }\n"
    "  finalColor = vec4(acc, 1.0 - T);\n"
    "}\n";

/// Settings, per-frame status and GPU objects of the volumetric fog.
struct VFog {
  bool enabled = true;
  bool drawn = false;         // the fog pass ran this frame
  int steps = 65;             // march steps per pixel
  int downscale = 2;          // fog is marched at 1/N of the screen size, then scaled up
  float density = 0.15f;      // extinction per world unit at full noise
  float max_dist = 30.0f;     // march no farther than this (view depth, units)
  float noise_scale = 0.45f;  // fBm frequency
  float noise_amount = 0.60f; // 0 = even fog, 1 = full clumps
  float wind = 0.25f;         // drift speed of the noise
  float top = 2.5f;           // world y where the fog ends
  float fade = 2.0f;          // units over which it thins out below the top
  Color ambient = {110, 120, 140, 255};
  float ambient_intensity = 0.15f;
  float scatter = 3.0f; // gain on point-light in-scattering

  // ---- owned GPU objects, filled by vfog_init() / vfog_draw() ----
  Shader shader = {0};
  RenderTexture2D target = {0}; // fog at reduced size (premultiplied rgb, a = 1 - transmittance)
  struct {
    int cube[MAX_POINT_LIGHTS];
    int camPos, camForward, camRight, camUp, tanHalfFov, zFar, time, steps, density, maxDist,
        noiseScale, noiseAmount, wind, fogTop, fogFade, ambient, scatter, lightCount, lightPos,
        lightColor, radius, farPlane, bias;
  } loc = {};
};

/// What the fog reads from the game context (ctx). A struct that lacks one of these fields, or has
/// it with the wrong type, fails to compile at the vfog_*() call, and the error names the line here.
template <typename T>
concept VFogCtx = requires(const T& c) {
  { c.camera } -> std::convertible_to<Camera3D>;
  { c.point_lights.shadow_ok } -> std::convertible_to<bool>;   // the shadow cubes exist
  { c.point_lights.count } -> std::convertible_to<int>;        // lights whose cube was filled this frame
  { c.point_lights.positions[0] } -> std::convertible_to<Vector3>;   // MAX_POINT_LIGHTS of them
  { c.point_lights.cubes[0] } -> std::convertible_to<unsigned int>;  // cube map ids; 0 = not created yet
  { c.point_lights.color } -> std::convertible_to<Color>;
  { c.point_lights.intensity } -> std::convertible_to<float>;
  { c.point_lights.shading } -> std::convertible_to<bool>;     // off: the lights add nothing to the fog
  { c.point_lights.radius } -> std::convertible_to<float>;
  { c.point_lights.shadow_far } -> std::convertible_to<float>; // far plane the cubes were rendered with
  { c.point_lights.debug_bias } -> std::convertible_to<float>; // slack in the shadow-cube compare
};

/** @brief Load the fog shader and look up its uniforms. Returns false if it did not compile. */
inline bool vfog_init(VFog& fog) {
  fog.shader = ShaderPortable::load_memory(nullptr, VOLUMETRIC_FOG_FS);
  auto L = [&](const char* n) { return GetShaderLocation(fog.shader, n); };
  auto& loc = fog.loc;
  for (int i = 0; i < MAX_POINT_LIGHTS; i++)
    loc.cube[i] = L(TextFormat("shadowCube%d", i));
  loc.camPos = L("camPos"), loc.camForward = L("camForward"), loc.camRight = L("camRight");
  loc.camUp = L("camUp"), loc.tanHalfFov = L("tanHalfFov"), loc.zFar = L("zFar");
  loc.time = L("time"), loc.steps = L("steps"), loc.density = L("density");
  loc.maxDist = L("maxDist"), loc.noiseScale = L("noiseScale"), loc.noiseAmount = L("noiseAmount");
  loc.wind = L("wind"), loc.fogTop = L("fogTop"), loc.fogFade = L("fogFade");
  loc.ambient = L("ambient"), loc.scatter = L("scatter"), loc.lightCount = L("lightCount");
  loc.lightPos = L("lightPos"), loc.lightColor = L("lightColor"), loc.radius = L("radius");
  loc.farPlane = L("farPlane"), loc.bias = L("bias");
  return fog.shader.id != rlGetShaderIdDefault();
}

/** @brief Whether the pass should run: switched on, some density, and the shadow cubes exist. */
inline bool vfog_wanted(const VFog& fog, const VFogCtx auto& ctx) {
  return fog.enabled && ctx.point_lights.shadow_ok && fog.density > 0.0f;
}

/**
 * @brief Draw the fog over the current frame: march each pixel's ray through fBm noise up to the
 *        scene depth; every step is lit by the point lights through their shadow cubes, so the
 *        shadow casters cut dark shafts through the fog. Sets fog.drawn.
 */
inline void vfog_draw(VFog& fog, const VFogCtx auto& ctx) {
  const auto& lights = ctx.point_lights;
  const Texture2D& depth = RenderAPI::dof_depth.texture; // the camera's scene depth

  // camera basis, for turning a pixel into a world-space ray
  Vector3 fwd = Vector3Normalize(Vector3Subtract(ctx.camera.target, ctx.camera.position));
  Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, ctx.camera.up));
  Vector3 up = Vector3CrossProduct(right, fwd);
  float tan_y = tanf(ctx.camera.fovy * DEG2RAD * 0.5f);
  Vector2 tan_half = {tan_y * (float)GetScreenWidth() / (float)GetScreenHeight(), tan_y};
  float z_far = (float)RL_CULL_DISTANCE_FAR;

  float light_gain = (lights.shading ? lights.intensity : 0.0f) / 255.0f;
  Vector3 light_rgb = {lights.color.r * light_gain, lights.color.g * light_gain,
                       lights.color.b * light_gain};
  int light_count = lights.count;
  float t = (float)GetTime();
  Vector3 amb = {fog.ambient.r / 255.0f * fog.ambient_intensity,
                 fog.ambient.g / 255.0f * fog.ambient_intensity,
                 fog.ambient.b / 255.0f * fog.ambient_intensity};
  const Shader& sh = fog.shader;
  int div = fog.downscale < 1 ? 1 : (fog.downscale > 4 ? 4 : fog.downscale);
  bool small = div > 1;
  int fw = GetScreenWidth() / div, fh = GetScreenHeight() / div;
  if (small) {
    if (fog.target.id == 0 || fog.target.texture.width != fw || fog.target.texture.height != fh) {
      if (fog.target.id)
        UnloadRenderTexture(fog.target);
      fog.target =
          RenderAPI::load_render_texture_ex(fw, fh, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, false);
      SetTextureFilter(fog.target.texture, TEXTURE_FILTER_BILINEAR); // smooth scale-up
    }
    BeginTextureMode(fog.target);
    ClearBackground(BLANK);
  }
  BeginShaderMode(sh);
  SetShaderValue(sh, fog.loc.camPos, &ctx.camera.position, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.camForward, &fwd, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.camRight, &right, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.camUp, &up, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.tanHalfFov, &tan_half, SHADER_UNIFORM_VEC2);
  SetShaderValue(sh, fog.loc.zFar, &z_far, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.time, &t, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.steps, &fog.steps, SHADER_UNIFORM_INT);
  SetShaderValue(sh, fog.loc.density, &fog.density, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.maxDist, &fog.max_dist, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.noiseScale, &fog.noise_scale, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.noiseAmount, &fog.noise_amount, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.wind, &fog.wind, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.fogTop, &fog.top, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.fogFade, &fog.fade, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.ambient, &amb, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.scatter, &fog.scatter, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.lightCount, &light_count, SHADER_UNIFORM_INT);
  SetShaderValueV(sh, fog.loc.lightPos, lights.positions, SHADER_UNIFORM_VEC3,
                  MAX_POINT_LIGHTS);
  SetShaderValue(sh, fog.loc.lightColor, &light_rgb, SHADER_UNIFORM_VEC3);
  SetShaderValue(sh, fog.loc.radius, &lights.radius, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.farPlane, &lights.shadow_far, SHADER_UNIFORM_FLOAT);
  SetShaderValue(sh, fog.loc.bias, &lights.debug_bias, SHADER_UNIFORM_FLOAT);
  // six cube samplers on units 5..10. A light slot with no cube yet gets cube 0 so every
  // sampler has a complete texture; the shader never reads past lightCount.
  for (int i = 0; i < MAX_POINT_LIGHTS; i++) {
    int unit = 5 + i;
    SetShaderValue(sh, fog.loc.cube[i], &unit, SHADER_UNIFORM_INT);
    rlActiveTextureSlot(unit);
    rlEnableTextureCubemap(lights.cubes[i] ? lights.cubes[i] : lights.cubes[0]);
  }
  rlActiveTextureSlot(0);
  // the march is the expensive part (steps x noise x lights per pixel), so it runs at 1/N of
  // the screen size into fog.target and is scaled up afterwards; N = 1 draws straight to the
  // frame
  if (small)
    rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD); // store the result as-is
  else
    rlSetBlendFactors(RL_ONE, RL_ONE_MINUS_SRC_ALPHA,
                      RL_FUNC_ADD); // premultiplied: fog + frame * transmittance
  BeginBlendMode(BLEND_CUSTOM);
  DrawTexturePro(depth, {0, 0, (float)depth.width, (float)-depth.height},
                 {0, 0, (float)fw, (float)fh}, {0, 0}, 0.0f, WHITE);
  EndBlendMode(); // flushes the quad while the cubes are still bound
  EndShaderMode();
  for (int i = 0; i < MAX_POINT_LIGHTS; i++) {
    rlActiveTextureSlot(5 + i);
    rlDisableTextureCubemap();
  }
  rlActiveTextureSlot(0);
  if (small) {
    EndTextureMode();
    rlSetBlendFactors(RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    DrawTexturePro(fog.target.texture, {0, 0, (float)fw, (float)-fh},
                   {0, 0, (float)GetScreenWidth(), (float)GetScreenHeight()}, {0, 0}, 0.0f,
                   WHITE);
    EndBlendMode();
  }
  fog.drawn = true;
}

/** @brief The "Volumetric Fog" section of the Scene panel. Call inside an ImGui window. */
inline void vfog_imgui(VFog& fog, const VFogCtx auto& ctx) {
  bool available = ctx.point_lights.shadow_ok;
  int light_count = ctx.point_lights.count;
  if (ImGui::CollapsingHeader("Volumetric Fog", ImGuiTreeNodeFlags_DefaultOpen)) {
    if (!available) {
      ImGui::TextDisabled("unavailable");
    } else {
      ImGui::Checkbox("enabled", &fog.enabled);
      ImGui::SameLine();
      ImGui::TextDisabled(fog.drawn ? "(drawn, %d light(s))" : "(not drawn)",
                          light_count);
      ImGui::SetNextItemWidth(200);
      ImGui::SliderInt("march steps", &fog.steps, 8, 128);
      ImGui::SetNextItemWidth(200);
      ImGui::SliderInt("resolution divisor (GPU load)", &fog.downscale, 1, 4);
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("density", &fog.density, 0.0f, 0.6f, "%.3f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("light scattering", &fog.scatter, 0.0f, 8.0f, "%.2f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("noise amount", &fog.noise_amount, 0.0f, 1.0f, "%.2f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("noise scale", &fog.noise_scale, 0.05f, 2.0f, "%.2f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("wind", &fog.wind, 0.0f, 2.0f, "%.2f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("fog top (y)", &fog.top, 0.0f, 12.0f, "%.1f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("fade below top (units)", &fog.fade, 0.1f, 8.0f, "%.1f");
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("max distance (units)", &fog.max_dist, 5.0f, 100.0f, "%.0f");
      float ac[3] = {fog.ambient.r / 255.0f, fog.ambient.g / 255.0f, fog.ambient.b / 255.0f};
      ImGui::SetNextItemWidth(200);
      if (ImGui::ColorEdit3("ambient color", ac))
        fog.ambient = {(unsigned char)(ac[0] * 255.0f), (unsigned char)(ac[1] * 255.0f),
                        (unsigned char)(ac[2] * 255.0f), 255};
      ImGui::SetNextItemWidth(200);
      ImGui::SliderFloat("ambient intensity", &fog.ambient_intensity, 0.0f, 2.0f, "%.2f");
    }
  }
}
