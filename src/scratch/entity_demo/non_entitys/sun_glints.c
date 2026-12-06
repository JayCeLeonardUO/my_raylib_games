// Sun glints for entity_demo: a bright sprite on every particle whose face mirrors the sun toward
// the camera. Everything they are, in one file: the data struct, the compute (GPU and CPU), the
// draw and the panel.
//
// They are not an entity: there is one set, it lives in State as ctx.sun_glints. They own no
// geometry and no light of their own; they react to three other things on the game context, which
// the SunGlintsCtx concept below names and the compiler checks:
//   ctx.sun        what is mirrored          (non_entitys/sun.c)
//   ctx.particles  what mirrors it           (src/mylibs/triangle_particles.hpp)
//   ctx.camera     who sees it
//
// How it works: each frame the particle transforms, the sun position and the camera go to a GL 4.3
// compute shader (assets/shaders/glint.comp). It returns, per particle, the screen position +
// distance, with strength 1.0 when the triangle's face mirrors the sun toward the camera. One
// uniform additive sprite is then drawn at every returned screen position.
//
// The same math runs on the CPU when compute is unavailable (the web build is WebGL 2, which has
// no compute, or raylib was built without GRAPHICS_API_OPENGL_43). sun_glints_check() checks the
// two paths agree.
//
//   sun_glints_init(ctx.sun_glints)     once, after the window exists
//   sun_glints_update(ctx)              each frame: fills the results (no-op while disabled)
//   sun_glints_draw(ctx)                in 2D, after RenderAPI::rasterize() (no-op while disabled)
//   sun_glints_imgui(ctx)               the "Sun Glints" section of the Scene panel
//   sun_glints_unload(ctx.sun_glints)
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp, after
// sun.c. It is C++ despite the extension and is not compiled on its own.

#if !defined(__EMSCRIPTEN__)
// rlgl has no memory-barrier wrapper; glad exports the function pointer from the raylib lib.
extern "C" {
extern void (*glad_glMemoryBarrier)(unsigned int barriers);
}
#endif

/// One result per particle. Mirrors the std430 struct written by glint.comp (16 bytes).
struct sun_glint {
  Vector2 screen;
  float dist;
  float strength;
};

/// Settings, results and GPU objects of the sun glints. Data only.
struct sun_glints_data {
  // ---- settings ----
  bool enabled = true;
  float threshold_deg = 8.0f; // max angle between face normal and sun/camera half vector
  float sprite_px = 28.0f;
  float intensity = 1.0f;
  Color color = {255, 250, 220, 255};
  bool use_gpu = true;

  // ---- per-frame results ----
  std::vector<sun_glint> results; // one per particle, in particle order
  int visible = 0;                // how many of them glint
  float time = 0.0f;              // drives the twinkle
  bool last_was_gpu = false;

  // ---- owned GPU objects ----
  unsigned prog = 0, ssbo_in = 0, ssbo_out = 0;
  int cap = 0; // particles the two buffers have room for
  bool gpu_ready = false;
  Texture2D sprite = {0};
};

/// Everything the glints need from the game context. A context missing one of these, or holding
/// it as another type, fails to compile at the call.
template <typename T>
concept SunGlintsCtx =
    std::same_as<decltype(T::sun_glints), sun_glints_data> &&
    HasSun<T> &&                                                       // what is mirrored
    std::same_as<decltype(T::particles), TriangleParticles::System> && // what mirrors it
    std::same_as<decltype(T::camera), Camera3D>;                       // who sees it

inline constexpr unsigned SUN_GLINTS_STORAGE_BARRIER_BIT = 0x2000; // GL_SHADER_STORAGE_BARRIER_BIT
inline constexpr unsigned SUN_GLINTS_BUFFER_UPDATE_BARRIER_BIT = 0x0200; // GL_BUFFER_UPDATE_BARRIER_BIT

// ---- helpers (private to this file) ----

/// Whether this build and context can run the compute path at all.
inline bool sun_glints_gpu_available() {
#if defined(__EMSCRIPTEN__)
  return false;
#else
  return rlGetVersion() == RL_OPENGL_43;
#endif
}

/// Whether the compute path is the one in use.
inline bool sun_glints_gpu_active(const sun_glints_data& d) { return d.use_gpu && d.gpu_ready; }

/// Same projection GetWorldToScreenEx uses, so GPU and CPU agree to the pixel.
inline Matrix sun_glints_view_proj(const Camera3D& cam, int w, int h) {
  Matrix proj = MatrixPerspective(cam.fovy * DEG2RAD, (double)w / (double)h, RL_CULL_DISTANCE_NEAR,
                                  RL_CULL_DISTANCE_FAR);
  Matrix view = MatrixLookAt(cam.position, cam.target, cam.up);
  return MatrixMultiply(view, proj);
}

/// White sprite: soft radial glow plus a thin 4-point star, alpha only. Power-of-two size.
inline Texture2D sun_glints_make_sprite(int size) {
  Color* px = (Color*)RL_MALLOC((size_t)size * size * sizeof(Color));
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) {
      float dx = ((x + 0.5f) / size) * 2.0f - 1.0f;
      float dy = ((y + 0.5f) / size) * 2.0f - 1.0f;
      float r = std::sqrt(dx * dx + dy * dy);
      float glow = std::pow(fmaxf(0.0f, 1.0f - r), 3.0f);
      float sx = std::pow(fmaxf(0.0f, 1.0f - std::fabs(dy) * 10.0f), 2.0f) * fmaxf(0.0f, 1.0f - std::fabs(dx));
      float sy = std::pow(fmaxf(0.0f, 1.0f - std::fabs(dx) * 10.0f), 2.0f) * fmaxf(0.0f, 1.0f - std::fabs(dy));
      float a = fminf(1.0f, glow * 1.2f + (sx + sy) * 0.7f);
      px[y * size + x] = {255, 255, 255, (unsigned char)(a * 255.0f)};
    }
  }
  Image img = {px, size, size, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
  return t;
}

/// The CPU path: one result per particle transform, into `out`.
inline void sun_glints_compute_cpu(const SunGlintsCtx auto& ctx, std::vector<sun_glint>& out) {
  const std::vector<Matrix>& xf = ctx.particles.transforms;
  const Camera3D& cam = ctx.camera;
  const Vector3 sun_pos = ctx.sun.pos;
  int w = GetScreenWidth(), h = GetScreenHeight();
  out.resize(xf.size());
  float ct = std::cos(ctx.sun_glints.threshold_deg * DEG2RAD);
  for (size_t i = 0; i < xf.size(); i++) {
    const Matrix& m = xf[i];
    Vector3 pos = {m.m12, m.m13, m.m14};
    Vector3 n = Vector3Normalize({m.m8, m.m9, m.m10}); // local +Z column
    Vector3 hv = Vector3Normalize(Vector3Add(Vector3Normalize(Vector3Subtract(sun_pos, pos)),
                                             Vector3Normalize(Vector3Subtract(cam.position, pos))));
    float a = std::fabs(Vector3DotProduct(n, hv));
    sun_glint g = {{-1.0f, -1.0f}, Vector3Distance(cam.position, pos), 0.0f};
    // in front of the camera?
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    if (Vector3DotProduct(Vector3Subtract(pos, cam.position), fwd) > 0.0f && a >= ct) {
      g.screen = GetWorldToScreenEx(pos, cam, w, h);
      g.strength = 1.0f;
    }
    out[i] = g;
  }
}

/// The GPU path: the same, through glint.comp. Grows the two buffers when the particle count does.
inline void sun_glints_compute_gpu(SunGlintsCtx auto& ctx, std::vector<sun_glint>& out) {
  const std::vector<Matrix>& xf = ctx.particles.transforms;
  out.resize(xf.size());
#if !defined(__EMSCRIPTEN__)
  sun_glints_data& d = ctx.sun_glints;
  const Camera3D& cam = ctx.camera;
  int w = GetScreenWidth(), h = GetScreenHeight();
  int n = (int)xf.size();
  if (n == 0)
    return;
  if (n > d.cap) {
    if (d.ssbo_in)
      rlUnloadShaderBuffer(d.ssbo_in);
    if (d.ssbo_out)
      rlUnloadShaderBuffer(d.ssbo_out);
    d.cap = n + n / 2 + 64;
    d.ssbo_in = rlLoadShaderBuffer((unsigned)(d.cap * sizeof(Matrix)), nullptr, RL_DYNAMIC_COPY);
    d.ssbo_out = rlLoadShaderBuffer((unsigned)(d.cap * sizeof(sun_glint)), nullptr, RL_DYNAMIC_COPY);
  }
  rlUpdateShaderBuffer(d.ssbo_in, xf.data(), (unsigned)(n * sizeof(Matrix)), 0);

  rlEnableShader(d.prog);
  Vector3 sun_pos = ctx.sun.pos;
  Vector3 cp = cam.position;
  Vector2 ss = {(float)w, (float)h};
  float ct = std::cos(d.threshold_deg * DEG2RAD);
  rlSetUniform(rlGetLocationUniform(d.prog, "sun_pos"), &sun_pos, RL_SHADER_UNIFORM_VEC3, 1);
  rlSetUniform(rlGetLocationUniform(d.prog, "cam_pos"), &cp, RL_SHADER_UNIFORM_VEC3, 1);
  rlSetUniformMatrix(rlGetLocationUniform(d.prog, "view_proj"), sun_glints_view_proj(cam, w, h));
  rlSetUniform(rlGetLocationUniform(d.prog, "screen_size"), &ss, RL_SHADER_UNIFORM_VEC2, 1);
  rlSetUniform(rlGetLocationUniform(d.prog, "cos_threshold"), &ct, RL_SHADER_UNIFORM_FLOAT, 1);
  rlSetUniform(rlGetLocationUniform(d.prog, "count"), &n, RL_SHADER_UNIFORM_INT, 1);
  rlBindShaderBuffer(d.ssbo_in, 1);
  rlBindShaderBuffer(d.ssbo_out, 2);
  rlComputeShaderDispatch((unsigned)((n + 63) / 64), 1, 1);
  rlDisableShader();

  if (glad_glMemoryBarrier)
    glad_glMemoryBarrier(SUN_GLINTS_STORAGE_BARRIER_BIT | SUN_GLINTS_BUFFER_UPDATE_BARRIER_BIT);
  rlReadShaderBuffer(d.ssbo_out, out.data(), (unsigned)(n * sizeof(sun_glint)), 0);
#endif
}

// ---- the non-entity's functions ----

/** @brief Make the sprite and, where GL 4.3 compute exists, load the compute program. */
inline void sun_glints_init(sun_glints_data& d, const char* comp_path = "assets/shaders/glint.comp") {
  d.sprite = sun_glints_make_sprite(64);
#if !defined(__EMSCRIPTEN__)
  if (sun_glints_gpu_available()) {
    char* code = LoadFileText(comp_path);
    if (code) {
      unsigned sh = rlCompileShader(code, RL_COMPUTE_SHADER);
      if (sh)
        d.prog = rlLoadComputeShaderProgram(sh);
      UnloadFileText(code);
    }
    d.gpu_ready = d.prog != 0;
    TraceLog(d.gpu_ready ? LOG_INFO : LOG_WARNING, "SUNGLINTS: compute program %s (%s)",
             d.gpu_ready ? "loaded" : "FAILED, using CPU path", comp_path);
  } else {
    TraceLog(LOG_INFO, "SUNGLINTS: no GL 4.3 compute context, using CPU path");
  }
#else
  (void)comp_path;
#endif
}

/** @brief Free the sprite, the buffers and the compute program. */
inline void sun_glints_unload(sun_glints_data& d) {
#if !defined(__EMSCRIPTEN__)
  if (d.ssbo_in)
    rlUnloadShaderBuffer(d.ssbo_in);
  if (d.ssbo_out)
    rlUnloadShaderBuffer(d.ssbo_out);
  if (d.prog)
    rlUnloadShaderProgram(d.prog);
#endif
  d.ssbo_in = d.ssbo_out = d.prog = 0;
  d.cap = 0;
  d.gpu_ready = false;
  if (d.sprite.id)
    UnloadTexture(d.sprite);
  d.sprite = {0};
}

/**
 * @brief Find this frame's glints: one result per particle, GPU when active, else CPU. Does
 *        nothing while the glints are disabled.
 */
inline void sun_glints_update(SunGlintsCtx auto& ctx) {
  sun_glints_data& d = ctx.sun_glints;
  if (!d.enabled)
    return;
  d.time += GetFrameTime();
  if (sun_glints_gpu_active(d))
    sun_glints_compute_gpu(ctx, d.results);
  else
    sun_glints_compute_cpu(ctx, d.results);
  d.last_was_gpu = sun_glints_gpu_active(d);
  d.visible = 0;
  for (auto& g : d.results)
    if (g.strength > 0.0f)
      d.visible++;
}

/**
 * @brief An additive sprite at every glint found by sun_glints_update(). Call in 2D, after
 *        RenderAPI::rasterize(). Does nothing while the glints are disabled.
 */
inline void sun_glints_draw(const SunGlintsCtx auto& ctx) {
  const sun_glints_data& d = ctx.sun_glints;
  if (!d.enabled || !d.sprite.id || d.results.empty())
    return;
  Rectangle src = {0, 0, (float)d.sprite.width, (float)d.sprite.height};
  BeginBlendMode(BLEND_ADDITIVE);
  for (size_t i = 0; i < d.results.size(); i++) {
    const sun_glint& g = d.results[i];
    if (g.strength <= 0.0f)
      continue;
    float tw = 0.85f + 0.15f * std::sin(d.time * 9.0f + (float)i); // gentle twinkle
    float k = d.intensity * tw * g.strength;
    Color tint = {(unsigned char)Clamp(d.color.r * k, 0, 255), (unsigned char)Clamp(d.color.g * k, 0, 255),
                  (unsigned char)Clamp(d.color.b * k, 0, 255), 255};
    float s = d.sprite_px * (0.9f + 0.1f * tw);
    Rectangle dst = {g.screen.x - s * 0.5f, g.screen.y - s * 0.5f, s, s};
    DrawTexturePro(d.sprite, src, dst, {0, 0}, 0.0f, tint);
  }
  EndBlendMode();
}

/**
 * @brief Run both paths on the current particles and report how far apart they are.
 * @return max screen-space delta in pixels over particles either path flagged; -1 if no GPU.
 */
inline float sun_glints_check(SunGlintsCtx auto& ctx, int* mismatches = nullptr) {
  if (!ctx.sun_glints.gpu_ready)
    return -1.0f;
  std::vector<sun_glint> g, c;
  sun_glints_compute_gpu(ctx, g);
  sun_glints_compute_cpu(ctx, c);
  float max_d = 0.0f;
  int bad = 0;
  for (size_t i = 0; i < g.size(); i++) {
    bool on_g = g[i].strength > 0.0f, on_c = c[i].strength > 0.0f;
    if (on_g != on_c) {
      bad++;
      continue;
    }
    if (!on_g)
      continue;
    float dist = Vector2Distance(g[i].screen, c[i].screen);
    if (dist > max_d)
      max_d = dist;
  }
  if (mismatches)
    *mismatches = bad;
  return max_d;
}

/** @brief The glints' settings and status. Call inside an ImGui window. */
inline void sun_glints_imgui(SunGlintsCtx auto& ctx) {
  sun_glints_data& d = ctx.sun_glints;
  ImGui::Checkbox("Enabled", &d.enabled);
  ImGui::SameLine();
  ImGui::Text("glints: %d / %zu", d.visible, d.results.size());
  if (d.gpu_ready) {
    ImGui::Text("compute: GL 4.3 program %u", d.prog);
    ImGui::SameLine();
    ImGui::Checkbox("Use GPU", &d.use_gpu);
  } else {
    ImGui::TextDisabled("compute: CPU fallback (%s)",
                        sun_glints_gpu_available() ? "shader failed to load" : "no GL 4.3 context");
  }
  ImGui::SliderFloat("Threshold (deg)", &d.threshold_deg, 0.5f, 30.0f, "%.1f");
  ImGui::SliderFloat("Sprite px", &d.sprite_px, 4.0f, 96.0f, "%.0f");
  ImGui::SliderFloat("Intensity", &d.intensity, 0.0f, 3.0f, "%.2f");
  float col[3] = {d.color.r / 255.0f, d.color.g / 255.0f, d.color.b / 255.0f};
  if (ImGui::ColorEdit3("Glint color", col, ImGuiColorEditFlags_NoInputs))
    d.color = {(unsigned char)(col[0] * 255), (unsigned char)(col[1] * 255), (unsigned char)(col[2] * 255), 255};
}
