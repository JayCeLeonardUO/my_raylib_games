#pragma once
// Splatted cloud: a grey cloud drawn as instanced spheres.
//
// Two steps per frame, both on the GPU:
//   1. compute(): assets/shaders/cloud_splat.comp walks a 3D grid over the cloud's box, evaluates
//      the cloud SDF in every cell and appends a splat (position, radius, normal) for each cell
//      inside the surface.
//   2. draw(): one instanced draw call puts a sphere at every splat. cloud_splat.vs reads the
//      splat buffer by gl_InstanceID, so only the splat count (4 bytes) is read back.
//
// Pixelated mode (Params::pixelate): the spheres are drawn into a small target, which is the grid
// sample, and each of its pixels takes one colour from a ramp by how lit it is. draw() then puts
// that image back with nearest sampling, depth included. Params::pixel_mode says whose grid it is:
//   2 PIXEL_PINNED (default): the grid belongs to the cloud. The image is a square sprite
//     rendered from the view camera's position looking at the cloud's centre, one pixel =
//     pixel_world world units there, and drawn as a quad standing at the cloud. Turning the
//     camera, moving and zooming do not re-sample the grid, so the pixels do not shimmer; only
//     real changes of outline (orbiting, the wind) change pixels.
//   0 PIXEL_SCREEN: the grid belongs to the screen (pixel_size screen pixels per cell). Shimmers
//     whenever the cloud moves across the screen. With Params::ramp_per_fragment it is the very
//     first pixelated version: the colour is also picked per fragment instead of per splat.
//   3 PIXEL_PROBES: probe_count fixed orthographic cameras surround the cloud. Every texel any
//     probe sees becomes one viewer-facing square at the texel's world position, so the cloud is
//     covered with squares from every side. Nothing about a square depends on the view camera:
//     neither where it is nor its colour. The squares are baked: the probes are rendered and
//     turned into a quad list (cloud_bake.comp) only when the cloud changes; on every other
//     frame the SDF pass and the probes are skipped and the list is drawn with one instanced call.
//   1 PIXEL_CAPTURE: the image is rendered from a fixed capture camera and one square per image
//     pixel is placed at the pixel's world position. No shimmer at all, but only what the capture
//     camera sees exists: move away and holes open until you capture again.
//
// Desktop only: needs GL 4.3 compute. Where that is missing (web build) available() is false and
// compute()/draw() do nothing. GPU resources are created on the first compute() that is enabled.

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if !defined(__EMSCRIPTEN__)
// rlgl has no memory-barrier wrapper; glad exports the function pointer from the raylib lib.
extern "C" {
extern void (*glad_glMemoryBarrier)(unsigned int barriers);
}
#else
// Web build: WebGL 2 has no compute shaders, so nothing is baked there. The desktop build
// saves its baked quads to a file (save_baked) and the web build loads and draws that file
// (load_baked). The screen grid (PIXEL_SCREEN) also works there from a saved splat list
// (save_splats / splats_path): the spheres are drawn from that file instead of from the compute
// shader's buffer. The smooth spheres and the other pixel modes stay desktop-only.
#include <GLES3/gl3.h>
#endif
#include <cstdint>
#include <string>

namespace SplatCloud {

/// Mirrors the std430 struct in cloud_splat.comp / cloud_splat.vs (32 bytes).
struct Splat {
  float pos_radius[4];
  float normal_band[4];
};

inline constexpr int MAX_SPLATS = 400000;
inline constexpr int MAX_BLOBS = 16;
inline constexpr int MAX_RAMP = 8;
enum PixelMode { PIXEL_SCREEN = 0, PIXEL_CAPTURE = 1, PIXEL_PINNED = 2, PIXEL_PROBES = 3 };
inline constexpr int MAX_PROBES = 32;
inline constexpr int MAX_QUADS = 1048576; // baked probe quads, all sheet frames together (16 bytes each)
inline constexpr int MAX_SHEET_FRAMES = 64;
inline constexpr unsigned GL_SHADER_STORAGE_BARRIER_BIT_ = 0x2000;

/// Everything that describes the cloud. `Params{}` is the default cloud, switched off.
struct Params {
  bool enabled = false;

  // shape (the SDF)
  int shape = 0; // 0 = blobs with a flat underside, 1 = donut (torus lying flat at center), 2 = grass tufts
  // grass: tufts stand on the bottom face of the box, inside a circle; noise_amp / noise_freq / wind
  // are the sway (how far gusts bend the blades, how big the gusts are, where they flow)
  float tuft_spacing = 1.3f;
  float tuft_height = 2.2f;
  int tuft_blades = 5;
  float blade_radius = 0.2f;  // at the root
  float tuft_spread = 0.3f;   // lean out of the tuft, as a fraction of blade height
  float donut_major = 6.0f; // ring radius
  float donut_minor = 2.2f; // tube radius
  float donut_tilt = 0.0f;  // degrees the donut leans over (about x) from lying flat
  float donut_spin = 0.0f;  // degrees per second it turns about the vertical axis
  Vector3 center = {0.0f, 6.0f, 0.0f};
  Vector3 half_extent = {13.0f, 5.0f, 8.0f}; // box the grid covers
  int blob_count = 9;
  int seed = 4;
  float blob_smooth = 1.6f;
  float squash = 1.5f;
  float noise_amp = 0.9f;
  float noise_freq = 0.45f;
  Vector3 wind = {0.25f, 0.0f, 0.08f};
  bool animate = false; // wind drifts the noise; off by default so the pixelated cloud holds still

  // splats
  float cell_size = 0.3f;
  float radius_scale = 1.3f;
  bool shell_only = true;
  float shell_cells = 2.5f;

  // look
  Vector3 sun_dir = {0.4f, 0.8f, 0.3f};
  float color[3] = {0.78f, 0.78f, 0.80f};
  float normal_blend = 0.7f;
  bool draw_box = false;

  // pixelation
  bool pixelate = false;
  int pixel_mode = PIXEL_PINNED;
  float pixel_world = 0.25f; // PIXEL_PINNED / PIXEL_PROBES: world units per grid pixel
  int probe_count = 14;      // PIXEL_PROBES: cameras around the cloud
  bool probe_snap = true;    // PIXEL_PROBES: squares sit on a world lattice pixel_world wide
  // PIXEL_PROBES animation: bake the loop into the quad buffer once and play it back by slice
  bool sheet = true;      // off: re-bake every frame while animating (the straight, non-looping wind)
  int sheet_frames = 24;  // frames in the loop
  int sheet_fps = 12;     // playback rate; one loop lasts sheet_frames / sheet_fps seconds
  int sheet_hold = -1;    // >= 0: show this frame and stop playing (for inspecting)
  bool use_baked = false; // desktop: draw the baked file (what the web build shows) and bake nothing
  int pixel_size = 6;        // PIXEL_SCREEN / PIXEL_CAPTURE: screen pixels per grid cell
  int ramp_count = 5;
  float ramp[MAX_RAMP][3] = {{0.33f, 0.37f, 0.48f}, {0.49f, 0.53f, 0.63f}, {0.67f, 0.70f, 0.77f},
                             {0.84f, 0.86f, 0.90f}, {0.98f, 0.98f, 0.98f}, {1.0f, 1.0f, 1.0f},
                             {1.0f, 1.0f, 1.0f},    {1.0f, 1.0f, 1.0f}}; // dark to light
  float dither = 0.0f;
  bool ramp_per_fragment = false; // PIXEL_SCREEN only, the first version: each fragment picks its ramp
                                  // colour from its own light, instead of one world-space band per splat
  float shade_smooth = 2.0f; // SDF step of the normal the ramp colour is picked from, in cells
  float pixel_scale = 1.2f; // PIXEL_CAPTURE / PIXEL_PROBES: square size; 1 = exact tiling seen from the probe
};

struct System {
  Params p;

  // state
  Vector4 blobs[MAX_BLOBS] = {};
  int blobs_seed = -1; // seed/box the blobs were made for; remade when they change
  Vector3 blobs_center = {0}, blobs_extent = {0};
  unsigned compute_prog = 0, ssbo_splats = 0, ssbo_count = 0;
  Shader draw_shader = {0};
  Shader pixel_shader = {0};       // puts the low-resolution image back over the frame
  RenderTexture2D pixel_rt = {0};  // low-resolution cloud: color + depth texture
  bool pixel_drawn = false;        // pixel_rt holds this frame's cloud
  Shader world_shader = {0};       // PIXEL_CAPTURE: one square per pixel_rt pixel, placed in the world
  Shader sprite_shader = {0};      // PIXEL_PINNED: pixel_rt as one quad standing at the cloud
  Camera3D capture_cam = {0};      // PIXEL_CAPTURE: the camera pixel_rt is rendered from
  bool capture_valid = false;      // false: take the view camera on the next compute()
  int pixel_frame_mode = 0;        // the PixelMode pixel_rt was rendered for this frame
  RenderTexture2D probe_rt[MAX_PROBES] = {}; // PIXEL_PROBES: one low-resolution image per probe
  Matrix probe_vp[MAX_PROBES] = {};          // and the view * projection it was rendered with
  int probes_live = 0;                       // probes rendered this frame
  Shader composite_shader = {0};             // PIXEL_PROBES: puts the squares' own pass into the scene
  // PIXEL_PROBES bake: the squares as a list, built once and reused until the cloud changes
  unsigned bake_prog = 0, ssbo_quads = 0, ssbo_quad_count = 0, ssbo_occupancy = 0;
  int occupancy_words = 0;                   // size of ssbo_occupancy in uints
  Shader quad_shader = {0};                  // one instanced draw of the quad list
  bool bake_valid = false;
  std::vector<double> baked_signature;       // the settings the bake was made from
  int quad_capacity = MAX_QUADS;             // size of the quad buffer; set before the first frame
  int quad_count = 0, wanted_quads = 0;
  int draw_first = 0, draw_count = 0;        // the slice of the quad buffer drawn this frame
  bool sheet_valid = false, sheet_full = false; // a sheet is being filled / played; it ran out of room
  int sheet_first[MAX_SHEET_FRAMES] = {}, sheet_num[MAX_SHEET_FRAMES] = {}; // each frame's slice
  int sheet_baked = 0, sheet_total = 0;      // frames filled so far, quads they use together
  int sheet_frame = 0;                       // the frame shown
  float sheet_clock = 0.0f;
  int bake_count = 0;                        // how many times it has baked (for the panel / tests)
  double compute_ms = 0.0, bake_ms = 0.0;    // CPU-side time of the last compute() / the last bake
  // web build: the quads live in a vertex buffer, read as a per-instance attribute
  unsigned web_vao = 0, web_vbo = 0, web_plain_vao = 0;
  int web_quad_loc = 0;
  // baked file: the quad sheet saved by the desktop build, drawn without any baking
  std::string baked_path;        // the file this cloud uses when it draws from a baked file
  std::string baked_loaded_path; // what is in the quad buffer now ("" = not a baked file)
  bool baked_failed = false;     // baked_path could not be loaded; do not retry every frame
  // splat file: the splats themselves, saved by the desktop build, for the web's PIXEL_SCREEN
  std::string splats_path;        // the file this cloud's splats come from on the web
  std::string splats_loaded_path; // what is in the web splat buffer now ("" = nothing)
  bool splats_failed = false;     // splats_path could not be loaded; do not retry every frame
  int web_splat_count = 0;
  unsigned web_splat_vbo = 0;
  bool web_splats_ok = false;     // the web build has the shaders and sphere for the splat file
  int baked_frames = 0, baked_bytes = 0;
  uint32_t baked_hash = 0;       // content_hash() of the settings the file was baked from
  float rank_bias = 0.0f;                    // PIXEL_PROBES: NDC depth per lattice rank, this frame
  Matrix capture_vp = {0};         // view * projection pixel_rt was rendered with this frame
  float pass_range[2] = {0.01f, 1000.0f};  // near, far pixel_rt was rendered with this frame
  float scene_range[2] = {0.01f, 1000.0f}; // near, far of the scene it is put back into
  Vector3 sprite_right = {0}, sprite_up = {0}; // PIXEL_PINNED: the quad's half-size axes
  Mesh sphere = {0};
  bool ready = false, failed = false;
  int splat_count = 0;  // drawn this frame
  int wanted_count = 0; // what the compute shader tried to emit (can exceed MAX_SPLATS)
  int dim[3] = {0, 0, 0};
  float time = 0.0f;
  float donut_angle = 0.0f; // degrees turned so far; advances with donut_spin, not with `animate`

  static bool available() {
#if defined(__EMSCRIPTEN__)
    return true; // draws baked files only: see load_baked()
#else
    return rlGetVersion() == RL_OPENGL_43;
#endif
  }

  /// Flat underside of the blob cloud.
  float base_y() const { return p.center.y - p.half_extent.y * 0.55f; }

  /// Height range the fragment shader darkens over: underside (dark) to top (full light).
  float shade_bottom() const { return p.shape == 1 ? p.center.y - donut_half_height() : base_y(); }
  float shade_top() const {
    return p.shape == 1 ? p.center.y + donut_half_height() : p.center.y + p.half_extent.y * 0.6f;
  }
  /// How far the (tilted) donut reaches above and below its centre.
  float donut_half_height() const {
    return p.donut_minor + p.donut_major * std::fabs(std::sin(p.donut_tilt * DEG2RAD));
  }

  /// Back to the default cloud, switched off. Keeps the GPU resources.
  void reset() {
    p = Params{};
    time = 0.0f;
    donut_angle = 0.0f;
    splat_count = wanted_count = 0;
    capture_valid = false;
    bake_valid = false;
    sheet_valid = false;
    baked_path.clear();
    baked_failed = false;
    splats_path.clear();
    splats_failed = false;
  }

  /// PIXEL_PROBES: throw the baked quads away; they are rebuilt on the next frame.
  void rebake() { bake_valid = sheet_valid = false; }

  /// Every setting the baked quads depend on. A change in any of them means bake again.
  std::vector<double> bake_signature() {
    std::vector<double> sig = {p.center.x, p.center.y, p.center.z, p.half_extent.x, p.half_extent.y,
                               p.half_extent.z, (double)p.pixel_mode};
    each_field([&](Field& fd) {
      if (std::strcmp(fd.name, "sheet_hold") == 0)
        return; // which frame is shown is playback, not content
      sig.push_back(fd.kind == Kind::Float ? *(float*)fd.ptr : fd.kind == Kind::Int ? *(int*)fd.ptr : *(bool*)fd.ptr);
    });
    return sig;
  }

  /// PIXEL_CAPTURE: sample the cloud from the current view camera again (takes effect next frame).
  void recapture() { capture_valid = false; }

  /// Scatter the blob spheres along the box's long axis; bigger ones near the middle.
  void make_blobs() {
    SetRandomSeed((unsigned)p.seed);
    auto rnd = [](float lo, float hi) { return lo + (hi - lo) * (float)GetRandomValue(0, 10000) / 10000.0f; };
    for (int i = 0; i < MAX_BLOBS; i++) {
      float t = rnd(-1.0f, 1.0f);
      float r = rnd(2.4f, 4.2f) * (1.0f - 0.45f * std::fabs(t));
      blobs[i] = {p.center.x + t * (p.half_extent.x - 4.0f), base_y() + rnd(1.0f, 3.0f),
                  p.center.z + rnd(-1.0f, 1.0f) * (p.half_extent.z - 4.0f), r};
    }
    blobs_seed = p.seed;
    blobs_center = p.center;
    blobs_extent = p.half_extent;
  }

  bool init() {
    if (ready || failed)
      return ready;
#if !defined(__EMSCRIPTEN__)
    if (!available()) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: needs a GL 4.3 context for compute shaders");
      failed = true;
      return false;
    }
    char* code = LoadFileText("assets/shaders/cloud_splat.comp");
    if (code) {
      unsigned sh = rlCompileShader(code, RL_COMPUTE_SHADER);
      if (sh)
        compute_prog = rlLoadComputeShaderProgram(sh);
      UnloadFileText(code);
    }
    draw_shader = LoadShader("assets/shaders/cloud_splat.vs", "assets/shaders/cloud_splat.fs");
    pixel_shader = LoadShader("assets/shaders/cloud_pixel.vs", "assets/shaders/cloud_pixel.fs");
    world_shader = LoadShader("assets/shaders/cloud_pixel_world.vs", "assets/shaders/cloud_pixel_world.fs");
    sprite_shader = LoadShader("assets/shaders/cloud_sprite.vs", "assets/shaders/cloud_sprite.fs");
    code = LoadFileText("assets/shaders/cloud_bake.comp");
    if (code) {
      unsigned sh = rlCompileShader(code, RL_COMPUTE_SHADER);
      if (sh)
        bake_prog = rlLoadComputeShaderProgram(sh);
      UnloadFileText(code);
    }
    quad_shader = LoadShader("assets/shaders/cloud_quad.vs", "assets/shaders/cloud_pixel_world.fs");
    // full-screen triangle + the sprite's "re-derive scene depth from another pass's depth" fragment stage
    composite_shader = LoadShader("assets/shaders/cloud_pixel.vs", "assets/shaders/cloud_sprite.fs");
    if (!compute_prog || draw_shader.id == rlGetShaderIdDefault() ||
        pixel_shader.id == rlGetShaderIdDefault() || world_shader.id == rlGetShaderIdDefault() ||
        sprite_shader.id == rlGetShaderIdDefault() || composite_shader.id == rlGetShaderIdDefault() ||
        !bake_prog || quad_shader.id == rlGetShaderIdDefault()) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: shaders failed to load (run from the project root)");
      failed = true;
      return false;
    }
    ssbo_splats = rlLoadShaderBuffer(MAX_SPLATS * sizeof(Splat), nullptr, RL_DYNAMIC_COPY);
    ssbo_count = rlLoadShaderBuffer(sizeof(unsigned), nullptr, RL_DYNAMIC_COPY);
    ssbo_quads = rlLoadShaderBuffer(quad_capacity * 4 * sizeof(float), nullptr, RL_DYNAMIC_COPY);
    ssbo_quad_count = rlLoadShaderBuffer(sizeof(unsigned), nullptr, RL_DYNAMIC_COPY);
    sphere = GenMeshSphere(1.0f, 6, 10); // low poly: there are tens of thousands of them
    ready = true;
#else
    quad_shader = load_web_shader("assets/shaders/cloud_quad_web.vs", "assets/shaders/cloud_pixel_world.fs");
    composite_shader = load_web_shader("assets/shaders/cloud_pixel.vs", "assets/shaders/cloud_sprite.fs");
    if (quad_shader.id == rlGetShaderIdDefault() || composite_shader.id == rlGetShaderIdDefault()) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: web shaders failed to load");
      failed = true;
      return false;
    }
    // the quads of every baked frame, back to back, as a per-instance attribute
    web_quad_loc = rlGetLocationAttrib(quad_shader.id, "quad");
    web_vao = rlLoadVertexArray();
    rlEnableVertexArray(web_vao);
    web_vbo = rlLoadVertexBuffer(nullptr, quad_capacity * 4 * (int)sizeof(float), true);
    rlSetVertexAttribute((unsigned)web_quad_loc, 4, RL_FLOAT, false, 16, 0);
    rlEnableVertexAttribute((unsigned)web_quad_loc);
    rlSetVertexAttributeDivisor((unsigned)web_quad_loc, 1);
    rlDisableVertexArray();
    web_plain_vao = rlLoadVertexArray(); // for the full-screen triangle, which reads no attributes
    // PIXEL_SCREEN from a splat file: the sphere mesh, with the splats as two per-instance attributes
    draw_shader = load_web_shader("assets/shaders/cloud_splat_web.vs", "assets/shaders/cloud_splat.fs");
    pixel_shader = load_web_shader("assets/shaders/cloud_pixel.vs", "assets/shaders/cloud_pixel.fs");
    web_splats_ok = draw_shader.id != rlGetShaderIdDefault() && pixel_shader.id != rlGetShaderIdDefault();
    if (web_splats_ok) {
      sphere = GenMeshSphere(1.0f, 6, 10);
      int loc_pos = rlGetLocationAttrib(draw_shader.id, "splat_pos_radius");
      int loc_nrm = rlGetLocationAttrib(draw_shader.id, "splat_normal_band");
      rlEnableVertexArray(sphere.vaoId);
      web_splat_vbo = rlLoadVertexBuffer(nullptr, MAX_SPLATS * (int)sizeof(Splat), true);
      rlSetVertexAttribute((unsigned)loc_pos, 4, RL_FLOAT, false, (int)sizeof(Splat), 0);
      rlEnableVertexAttribute((unsigned)loc_pos);
      rlSetVertexAttributeDivisor((unsigned)loc_pos, 1);
      rlSetVertexAttribute((unsigned)loc_nrm, 4, RL_FLOAT, false, (int)sizeof(Splat), 16);
      rlEnableVertexAttribute((unsigned)loc_nrm);
      rlSetVertexAttributeDivisor((unsigned)loc_nrm, 1);
      rlDisableVertexArray();
      web_splats_ok = loc_pos >= 0 && loc_nrm >= 0;
    }
    if (!web_splats_ok)
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: web splat shaders failed to load: no screen-grid clouds");
    ready = true;
#endif
    return ready;
  }

  void unload() {
#if !defined(__EMSCRIPTEN__)
    if (ssbo_splats)
      rlUnloadShaderBuffer(ssbo_splats);
    if (ssbo_count)
      rlUnloadShaderBuffer(ssbo_count);
    if (ssbo_quads)
      rlUnloadShaderBuffer(ssbo_quads);
    if (ssbo_quad_count)
      rlUnloadShaderBuffer(ssbo_quad_count);
    if (ssbo_occupancy)
      rlUnloadShaderBuffer(ssbo_occupancy);
    if (bake_prog)
      rlUnloadShaderProgram(bake_prog);
    if (compute_prog)
      rlUnloadShaderProgram(compute_prog);
    if (ready) {
      UnloadShader(draw_shader);
      UnloadShader(pixel_shader);
      UnloadShader(world_shader);
      UnloadShader(sprite_shader);
      UnloadShader(composite_shader);
      UnloadShader(quad_shader);
    }
    unload_pixel_target();
    if (sphere.vaoId)
      UnloadMesh(sphere);
#else
    if (ready) {
      UnloadShader(composite_shader);
      UnloadShader(quad_shader);
      rlUnloadVertexBuffer(web_vbo);
      rlUnloadVertexArray(web_vao);
      rlUnloadVertexArray(web_plain_vao);
      if (draw_shader.id && draw_shader.id != rlGetShaderIdDefault())
        UnloadShader(draw_shader);
      if (pixel_shader.id && pixel_shader.id != rlGetShaderIdDefault())
        UnloadShader(pixel_shader);
      if (web_splat_vbo)
        rlUnloadVertexBuffer(web_splat_vbo);
      if (sphere.vaoId)
        UnloadMesh(sphere);
    }
    unload_pixel_target();
    web_reset();
#endif
    ssbo_splats = ssbo_count = compute_prog = 0;
    ssbo_quads = ssbo_quad_count = ssbo_occupancy = bake_prog = 0;
    occupancy_words = 0;
    quad_shader = {0};
    bake_valid = false;
    draw_shader = {0};
    pixel_shader = {0};
    world_shader = {0};
    sprite_shader = {0};
    composite_shader = {0};
    sphere = {0};
    ready = false;
  }

  /// Step 1: run the SDF over the grid on the GPU and fill the splat buffer.
  /// In pixelated mode this also draws the cloud into the low-resolution target, seen from `cam`.
  /// Call outside of any draw pass (before BeginMode3D / the render layers).
  void compute(float dt, const Camera3D& cam) {
    pixel_drawn = false;
    if (!p.enabled || !init()) {
      splat_count = wanted_count = 0;
      return;
    }
#if defined(__EMSCRIPTEN__)
    if (p.pixelate && std::clamp(p.pixel_mode, 0, 3) == PIXEL_SCREEN) {
      compute_splat_file(cam);
      return;
    }
#endif
    if (uses_baked()) {
      compute_baked(dt, cam);
      return;
    }
    baked_loaded_path.clear(); // baking here again: the quad buffer no longer holds the file
    baked_failed = false;
#if !defined(__EMSCRIPTEN__)
    if (p.animate)
      time += dt;
    donut_angle = std::fmod(donut_angle + p.donut_spin * dt, 360.0f);
    if (blobs_seed != p.seed || !Vector3Equals(blobs_center, p.center) ||
        !Vector3Equals(blobs_extent, p.half_extent))
      make_blobs();

    double t_start = GetTime();
    p.cell_size = std::max(p.cell_size, 0.1f);

    bool wants_bake = p.pixelate && std::clamp(p.pixel_mode, 0, 3) == PIXEL_PROBES && p.probe_snap;
    bool moving = p.animate || p.donut_spin != 0.0f;
    std::vector<double> sig = bake_signature();

    // PIXEL_PROBES, animated, sheet on: the whole loop is baked into the quad buffer, frame after
    // frame. Once it is full nothing is sampled again; playing it is choosing which slice to draw.
    if (wants_bake && moving && p.sheet) {
      sheet_step(dt, cam, sig, t_start);
      return;
    }
    sheet_valid = false;

    // PIXEL_PROBES with a valid bake: the cloud has not changed since its squares were listed,
    // so there is nothing to sample. No SDF pass, no probes; just draw the list for this view.
    if (wants_bake && bake_valid && !moving && sig == baked_signature) {
      pixel_frame_mode = PIXEL_PROBES;
      pixel_drawn = draw_count > 0 && render_probe_squares(cam);
      compute_ms = (GetTime() - t_start) * 1000.0;
      return;
    }
    bake_valid = false;
    draw_first = draw_count = 0;
    run_sdf(Vector3Scale(p.wind, time), donut_angle);

    if (p.pixelate && splat_count > 0) {
      // which camera samples the grid, and how big the grid is
      pixel_frame_mode = std::clamp(p.pixel_mode, 0, 3);
      if (pixel_frame_mode == PIXEL_PROBES) {
        bool ok = render_probes();
        if (ok && p.probe_snap) {
          wanted_quads = bake_quads(false);
          draw_first = 0;
          draw_count = quad_count = std::min(wanted_quads, quad_capacity);
          ok = bake_valid = draw_count > 0;
          baked_signature = sig;
          bake_ms = (GetTime() - t_start) * 1000.0; // SDF pass + probes + bake, readbacks included
        }
        pixel_drawn = ok && render_probe_squares(cam);
        compute_ms = (GetTime() - t_start) * 1000.0;
        return;
      }
      Camera3D sample_cam = cam;
      p.pixel_size = std::clamp(p.pixel_size, 1, 64);
      int w = std::max(1, GetScreenWidth() / p.pixel_size), h = std::max(1, GetScreenHeight() / p.pixel_size);
      if (pixel_frame_mode == PIXEL_CAPTURE) {
        // always the capture camera, wherever the view camera has gone since
        if (!capture_valid) {
          capture_cam = cam;
          capture_valid = true;
        }
        sample_cam = capture_cam;
      } else if (pixel_frame_mode == PIXEL_PINNED) {
        // a square sprite centred on the cloud: from the view position, looking at the centre,
        // just wide enough for the cloud's bounding sphere, one pixel = pixel_world at the centre
        p.pixel_world = std::max(p.pixel_world, 0.02f);
        int n = std::clamp((int)std::ceil(2.0f * Vector3Length(p.half_extent) / p.pixel_world), 4, 512);
        float dist = std::max(Vector3Distance(cam.position, p.center), 0.01f);
        float fovy = std::min(2.0f * std::atan(n * p.pixel_world * 0.5f / dist), 150.0f * DEG2RAD);
        float half = dist * std::tan(fovy * 0.5f); // = n * pixel_world / 2 unless the fov was clamped
        sample_cam.target = p.center;
        sample_cam.fovy = fovy * RAD2DEG;
        sample_cam.projection = CAMERA_PERSPECTIVE;
        Vector3 fwd = Vector3Scale(Vector3Subtract(p.center, cam.position), 1.0f / dist);
        Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up));
        sprite_right = Vector3Scale(right, half);
        sprite_up = Vector3Scale(Vector3CrossProduct(right, fwd), half);
        w = h = n;
      }
      if (pixel_frame_mode == PIXEL_SCREEN) {
        render_screen_grid(cam);
        return;
      }
      if (!ensure_target(pixel_rt, w, h))
        return;
      // Depth range for this pass. The scene's 0.01..1000 range leaves the depth buffer steps of
      // several millimetres at the cloud, coarser than the gaps between overlapping spheres, so
      // which sphere won a pixel was a coin toss that changed from frame to frame (z-fighting;
      // the splats also arrive in a different order every frame). This pass has its own depth
      // buffer, so it wraps the range tightly around the cloud. The screen grid's depth does go
      // back into the scene: draw() converts it from this range to the scene's (pass_range).
      double scene_near = rlGetCullDistanceNear(), scene_far = rlGetCullDistanceFar();
      pass_range[0] = (float)scene_near, pass_range[1] = (float)scene_far;
      scene_range[0] = (float)scene_near, scene_range[1] = (float)scene_far;
      if (pixel_frame_mode == PIXEL_PINNED) {
        float dist = Vector3Distance(cam.position, p.center);
        float reach = Vector3Length(p.half_extent) + p.cell_size * p.radius_scale * 2.0f;
        pass_range[0] = std::max(dist - reach, 0.05f), pass_range[1] = dist + reach;
        rlSetClipPlanes(pass_range[0], pass_range[1]);
      }
      BeginTextureMode(pixel_rt);
      ClearBackground(BLANK); // alpha 0 = this grid cell missed the cloud
      BeginMode3D(sample_cam);
      capture_vp = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
      draw_splats(1);
      EndMode3D();
      EndTextureMode();
      rlSetClipPlanes(scene_near, scene_far);
      pixel_drawn = true;
    }
#endif
  }

  /// PIXEL_SCREEN: the spheres into a target pixel_size times smaller than the screen, from the
  /// view camera. The pass has its own depth buffer, so it wraps the depth range tightly round
  /// the cloud (the scene's 0.01..1000 is too coarse to tell overlapping spheres apart, and they
  /// z-fight); draw() converts the depth back into the scene's range. Desktop and web.
  void render_screen_grid(const Camera3D& cam) {
    pixel_frame_mode = PIXEL_SCREEN;
    p.pixel_size = std::clamp(p.pixel_size, 1, 64);
    int w = std::max(1, GetScreenWidth() / p.pixel_size), h = std::max(1, GetScreenHeight() / p.pixel_size);
    if (!ensure_target(pixel_rt, w, h))
      return;
    double scene_near = rlGetCullDistanceNear(), scene_far = rlGetCullDistanceFar();
    scene_range[0] = (float)scene_near, scene_range[1] = (float)scene_far;
    float dist = Vector3Distance(cam.position, p.center);
    float reach = Vector3Length(p.half_extent) + p.cell_size * p.radius_scale * 2.0f;
    pass_range[0] = std::max(dist - reach, 0.05f), pass_range[1] = dist + reach;
    rlSetClipPlanes(pass_range[0], pass_range[1]);
    BeginTextureMode(pixel_rt);
    ClearBackground(BLANK); // alpha 0 = this grid cell missed the cloud
    BeginMode3D(cam);
    capture_vp = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    draw_splats(p.ramp_per_fragment ? 3 : 1);
    EndMode3D();
    EndTextureMode();
    rlSetClipPlanes(scene_near, scene_far);
    pixel_drawn = true;
  }

  // ---- splat file: the splats themselves, for the web's screen grid ----
  struct SplatsHeader {
    char magic[4]; // "SPL1"
    int32_t count;
    uint32_t settings; // content_hash() when it was saved
  };

  /// Desktop: write this frame's splats to `path`. @return bytes written, 0 when nothing was.
  int save_splats(const char* path) {
#if !defined(__EMSCRIPTEN__)
    if (!ready || splat_count <= 0) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: save_splats: no splats this frame (is the cloud on?)");
      return 0;
    }
    SplatsHeader hd = {};
    std::memcpy(hd.magic, "SPL1", 4);
    hd.count = splat_count;
    hd.settings = content_hash();
    std::vector<unsigned char> out(sizeof(hd) + (size_t)splat_count * sizeof(Splat));
    std::memcpy(out.data(), &hd, sizeof(hd));
    rlReadShaderBuffer(ssbo_splats, out.data() + sizeof(hd), (unsigned)splat_count * sizeof(Splat), 0);
    if (!SaveFileData(path, out.data(), (int)out.size()))
      return 0;
    TraceLog(LOG_INFO, "SPLAT_CLOUD: saved %d splats to %s (%d bytes)", splat_count, path, (int)out.size());
    return (int)out.size();
#else
    (void)path;
    return 0;
#endif
  }

  /// Web: PIXEL_SCREEN from the splat file. Loads it once, then renders the screen grid each frame.
  void compute_splat_file(const Camera3D& cam) {
#if defined(__EMSCRIPTEN__)
    splat_count = 0;
    if (!web_splats_ok || splats_path.empty())
      return;
    if (splats_loaded_path != splats_path) {
      if (splats_failed)
        return;
      int size = 0;
      unsigned char* data = LoadFileData(splats_path.c_str(), &size);
      SplatsHeader hd = {};
      bool ok = data && size >= (int)sizeof(hd);
      if (ok) {
        std::memcpy(&hd, data, sizeof(hd));
        ok = std::memcmp(hd.magic, "SPL1", 4) == 0 && hd.count > 0 && hd.count <= MAX_SPLATS &&
             size >= (int)(sizeof(hd) + (size_t)hd.count * sizeof(Splat));
      }
      if (ok) {
        rlUpdateVertexBuffer(web_splat_vbo, data + sizeof(hd), hd.count * (int)sizeof(Splat), 0);
        web_splat_count = hd.count;
        splats_loaded_path = splats_path;
        if (hd.settings != content_hash())
          TraceLog(LOG_WARNING, "SPLAT_CLOUD: %s was saved from other settings than the level has now",
                   splats_path.c_str());
      }
      if (data)
        UnloadFileData(data);
      if (!ok) {
        TraceLog(LOG_WARNING, "SPLAT_CLOUD: could not load splats from %s", splats_path.c_str());
        splats_failed = true;
        return;
      }
    }
    splat_count = web_splat_count;
    render_screen_grid(cam);
#else
    (void)cam;
#endif
  }

  /// A vertex array that reads no attributes, for shaders that build their shape from gl_VertexID.
  unsigned plain_vao() const {
#if defined(__EMSCRIPTEN__)
    return web_plain_vao;
#else
    return sphere.vaoId;
#endif
  }

  void web_reset() {
    web_vao = web_vbo = web_plain_vao = 0;
    web_splat_vbo = 0;
    web_splat_count = 0;
    web_splats_ok = false;
    splats_loaded_path.clear();
    splats_failed = false;
    baked_loaded_path.clear();
    baked_failed = false;
  }

#if defined(__EMSCRIPTEN__)
  /// The cloud's shaders carry a desktop "#version 430" line; the web wants the ES 3.00 header.
  static Shader load_web_shader(const char* vs_path, const char* fs_path) {
    auto read = [](const char* path) {
      std::string src;
      if (char* text = LoadFileText(path)) {
        src = text;
        UnloadFileText(text);
      }
      const std::string desktop = "#version 430";
      if (src.compare(0, desktop.size(), desktop) == 0)
        src = std::string("#version 300 es\nprecision highp float;\nprecision highp int;\n"
                          "precision highp sampler2D;") + src.substr(desktop.size());
      return src;
    };
    std::string vs = read(vs_path), fs = read(fs_path);
    if (vs.empty() || fs.empty())
      return LoadShaderFromMemory(nullptr, nullptr);
    return LoadShaderFromMemory(vs.c_str(), fs.c_str());
  }

  /// WebGL 2 wants the sized DEPTH_COMPONENT24; rlLoadTextureDepth asks for the unsized one.
  static unsigned web_depth_texture(int w, int h) {
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
  }

#endif

  /// True when this cloud is drawn from its baked file instead of being baked here. Always on
  /// the web (nothing can bake there); on desktop only when asked, to see what the web will show.
  bool uses_baked() const {
#if defined(__EMSCRIPTEN__)
    return true;
#else
    return p.use_baked;
#endif
  }

  /// A hash of every setting that changes which quads a bake produces. Stored in the baked file,
  /// so a file made from other settings than the level now has can be pointed out.
  uint32_t content_hash() {
    static const char* const look_only[] = {"use_baked", "sheet_hold", "sheet_fps", "pixel_scale", "show_box", "color_r",
                                            "color_g",   "color_b",    "normal_blend", "pixel_size", "pixelate", "pixel_mode",
                                            "probe_snap", "sheet", "ramp_per_fragment"};
    uint32_t h = 2166136261u;
    auto mix = [&h](double v) {
      float f = (float)v;
      unsigned char b[4];
      std::memcpy(b, &f, 4);
      for (unsigned char c : b)
        h = (h ^ c) * 16777619u;
    };
    for (float v : {p.center.x, p.center.y, p.center.z, p.half_extent.x, p.half_extent.y, p.half_extent.z})
      mix(v);
    each_field([&](Field& fd) {
      for (const char* name : look_only)
        if (std::strcmp(fd.name, name) == 0)
          return;
      mix(fd.kind == Kind::Float ? *(float*)fd.ptr : fd.kind == Kind::Int ? *(int*)fd.ptr : *(bool*)fd.ptr);
    });
    return h;
  }

  /// Header of a baked file. After it: `frames` ints (quads per frame), an int (compressed size),
  /// then the DEFLATE-compressed quads, 4 bytes each: cell x, y, z relative to `origin`
  /// (bits[0], bits[1], bits[2] bits wide) and the ramp band in the top 3 bits.
  struct BakedHeader {
    char magic[4];     // "SPQ1"
    float snap;        // lattice cell size the quads sit on
    int origin[3];     // lattice cell index of packed coordinate 0
    int bits[3];
    int frames;
    uint32_t settings; // content_hash() when it was saved
  };

  /// Desktop: write the baked quads (the still bake, or the whole sprite sheet) to a file.
  /// @return bytes written, 0 on failure (nothing baked yet, sheet still filling, ...).
  int save_baked(const char* path) {
#if !defined(__EMSCRIPTEN__)
    bool moving = p.animate || p.donut_spin != 0.0f;
    int frames = 0;
    std::vector<int> first, num;
    if (p.use_baked || !ready) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: save_baked: showing a baked file (or not running): nothing fresh to save");
      return 0;
    }
    if (moving && p.sheet) {
      int want = std::clamp(p.sheet_frames, 2, MAX_SHEET_FRAMES);
      if (!sheet_valid || sheet_baked < want) {
        TraceLog(LOG_WARNING, "SPLAT_CLOUD: save_baked: the sprite sheet is not complete yet (%d of %d frames)", sheet_baked, want);
        return 0;
      }
      frames = sheet_baked;
      first.assign(sheet_first, sheet_first + frames);
      num.assign(sheet_num, sheet_num + frames);
    } else if (bake_valid && !moving) {
      frames = 1;
      first = {0};
      num = {quad_count};
    } else {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: save_baked: nothing baked (needs pixelate, pixel_mode 3, probe_snap; "
                            "an animated cloud needs the sheet on)");
      return 0;
    }
    int total = 0;
    for (int i = 0; i < frames; i++)
      total = std::max(total, first[i] + num[i]);
    if (total <= 0)
      return 0;
    std::vector<float> quads((size_t)total * 4);
    rlReadShaderBuffer(ssbo_quads, quads.data(), (unsigned)total * 16, 0);

    BakedHeader hd = {};
    std::memcpy(hd.magic, "SPQ1", 4);
    hd.snap = p.pixel_world;
    hd.frames = frames;
    hd.settings = content_hash();
    auto cell_of = [&](float v) { return (int)std::lround(v / hd.snap - 0.5f); };
    int lo[3] = {INT32_MAX, INT32_MAX, INT32_MAX}, hi[3] = {INT32_MIN, INT32_MIN, INT32_MIN};
    for (int i = 0; i < total; i++)
      for (int a = 0; a < 3; a++) {
        int c = cell_of(quads[(size_t)i * 4 + a]);
        lo[a] = std::min(lo[a], c), hi[a] = std::max(hi[a], c);
      }
    int bit_sum = 0;
    for (int a = 0; a < 3; a++) {
      hd.origin[a] = lo[a];
      hd.bits[a] = 1;
      while ((1 << hd.bits[a]) <= hi[a] - lo[a])
        hd.bits[a]++;
      bit_sum += hd.bits[a];
    }
    if (bit_sum > 29) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: save_baked: the cloud spans too many lattice cells to pack (%d bits, 29 max)", bit_sum);
      return 0;
    }
    std::vector<uint32_t> packed((size_t)total);
    for (int i = 0; i < total; i++) {
      const float* q = &quads[(size_t)i * 4];
      uint32_t x = (uint32_t)(cell_of(q[0]) - lo[0]), y = (uint32_t)(cell_of(q[1]) - lo[1]), z = (uint32_t)(cell_of(q[2]) - lo[2]);
      uint32_t band = (uint32_t)std::clamp((int)q[3], 0, 7);
      packed[(size_t)i] = x | (y << hd.bits[0]) | (z << (hd.bits[0] + hd.bits[1])) | (band << 29);
    }
    // frames back to back in file order, whatever order they sit in the buffer
    std::vector<uint32_t> ordered;
    ordered.reserve((size_t)total);
    for (int f = 0; f < frames; f++)
      ordered.insert(ordered.end(), packed.begin() + first[f], packed.begin() + first[f] + num[f]);
    int comp_size = 0;
    unsigned char* comp = CompressData((const unsigned char*)ordered.data(), (int)(ordered.size() * 4), &comp_size);
    if (!comp)
      return 0;
    std::vector<unsigned char> file(sizeof(hd) + (size_t)frames * 4 + 4 + (size_t)comp_size);
    unsigned char* w = file.data();
    std::memcpy(w, &hd, sizeof(hd)), w += sizeof(hd);
    std::memcpy(w, num.data(), (size_t)frames * 4), w += (size_t)frames * 4;
    std::memcpy(w, &comp_size, 4), w += 4;
    std::memcpy(w, comp, (size_t)comp_size);
    MemFree(comp);
    if (!SaveFileData(path, file.data(), (int)file.size()))
      return 0;
    TraceLog(LOG_INFO, "SPLAT_CLOUD: saved %s: %d frame(s), %d quads, %d bytes (%d before compression)", path, frames,
             (int)ordered.size(), (int)file.size(), (int)ordered.size() * 4);
    return (int)file.size();
#else
    (void)path;
    return 0;
#endif
  }

  /// Read a baked file into the quad buffer and the frame table. Works on desktop and web.
  bool load_baked(const char* path) {
    int size = 0;
    unsigned char* data = LoadFileData(path, &size);
    BakedHeader hd = {};
    bool ok = data && size > (int)sizeof(hd);
    if (ok) {
      std::memcpy(&hd, data, sizeof(hd));
      ok = std::memcmp(hd.magic, "SPQ1", 4) == 0 && hd.frames >= 1 && hd.frames <= MAX_SHEET_FRAMES && hd.snap > 0.0f &&
           size >= (int)(sizeof(hd) + (size_t)hd.frames * 4 + 4);
    }
    std::vector<float> quads;
    int total = 0;
    if (ok) {
      const unsigned char* r = data + sizeof(hd);
      int counts[MAX_SHEET_FRAMES] = {};
      std::memcpy(counts, r, (size_t)hd.frames * 4), r += (size_t)hd.frames * 4;
      int comp_size = 0;
      std::memcpy(&comp_size, r, 4), r += 4;
      for (int f = 0; f < hd.frames; f++)
        total += std::max(counts[f], 0);
      int raw_size = 0;
      unsigned char* raw = comp_size > 0 && r + comp_size <= data + size ? DecompressData(r, comp_size, &raw_size) : nullptr;
      ok = raw && raw_size == total * 4 && total <= quad_capacity;
      if (ok) {
        quads.resize((size_t)total * 4);
        uint32_t mx = (1u << hd.bits[0]) - 1, my = (1u << hd.bits[1]) - 1, mz = (1u << hd.bits[2]) - 1;
        for (int i = 0; i < total; i++) {
          uint32_t v;
          std::memcpy(&v, raw + (size_t)i * 4, 4);
          int x = (int)(v & mx) + hd.origin[0], y = (int)((v >> hd.bits[0]) & my) + hd.origin[1];
          int z = (int)((v >> (hd.bits[0] + hd.bits[1])) & mz) + hd.origin[2];
          float* q = &quads[(size_t)i * 4];
          q[0] = ((float)x + 0.5f) * hd.snap, q[1] = ((float)y + 0.5f) * hd.snap, q[2] = ((float)z + 0.5f) * hd.snap;
          q[3] = (float)(v >> 29);
        }
        int at = 0;
        for (int f = 0; f < hd.frames; f++) {
          sheet_first[f] = at;
          sheet_num[f] = std::max(counts[f], 0);
          at += sheet_num[f];
        }
      }
      if (raw)
        MemFree(raw);
    }
    if (data)
      UnloadFileData(data);
    if (!ok) {
      TraceLog(LOG_WARNING, "SPLAT_CLOUD: could not load baked file %s (missing, damaged, or too big)", path);
      return false;
    }
#if defined(__EMSCRIPTEN__)
    rlUpdateVertexBuffer(web_vbo, quads.data(), total * 16, 0);
#else
    rlUpdateShaderBuffer(ssbo_quads, quads.data(), (unsigned)total * 16, 0);
#endif
    baked_frames = sheet_baked = hd.frames;
    sheet_total = total;
    baked_hash = hd.settings;
    baked_bytes = size;
    p.pixel_world = hd.snap; // the quads sit on the lattice they were baked on
    TraceLog(LOG_INFO, "SPLAT_CLOUD: loaded %s: %d frame(s), %d quads, %d bytes%s", path, hd.frames, total, size,
             baked_hash != content_hash() ? " (baked from other settings than the level has now)" : "");
    return true;
  }

  /// Draw from the baked file: no SDF, no probes, no bake. Only the frame is chosen here.
  void compute_baked(float dt, const Camera3D& cam) {
    double t_start = GetTime();
    bake_valid = sheet_valid = false; // the quad buffer holds the file now, not a fresh bake
    draw_first = draw_count = quad_count = splat_count = 0;
    if (baked_path.empty())
      return;
    if (baked_loaded_path != baked_path) {
      if (baked_failed)
        return;
      if (!load_baked(baked_path.c_str())) {
        baked_failed = true;
        return;
      }
      baked_loaded_path = baked_path;
      sheet_clock = 0.0f;
    }
    int frame = 0;
    p.sheet_fps = std::clamp(p.sheet_fps, 1, 60);
    if (baked_frames > 1 && (p.animate || p.donut_spin != 0.0f)) {
      sheet_clock += dt;
      frame = (int)(sheet_clock * (float)p.sheet_fps) % baked_frames;
    }
    if (p.sheet_hold >= 0)
      frame = std::min(p.sheet_hold, baked_frames - 1);
    sheet_frame = frame;
    draw_first = sheet_first[frame];
    draw_count = quad_count = splat_count = sheet_num[frame];
    pixel_frame_mode = PIXEL_PROBES;
    pixel_drawn = draw_count > 0 && render_probe_squares(cam);
    compute_ms = (GetTime() - t_start) * 1000.0;
  }

  /// Step 1 proper: run the SDF over the grid for one moment of the cloud (where the noise has
  /// drifted to, how far the donut has turned) and fill the splat buffer.
  void run_sdf(Vector3 offset, float angle_deg) {
#if !defined(__EMSCRIPTEN__)
    Vector3 box_min = Vector3Subtract(p.center, p.half_extent);
    dim[0] = std::max(1, (int)std::ceil(2.0f * p.half_extent.x / p.cell_size));
    dim[1] = std::max(1, (int)std::ceil(2.0f * p.half_extent.y / p.cell_size));
    dim[2] = std::max(1, (int)std::ceil(2.0f * p.half_extent.z / p.cell_size));

    unsigned zero = 0;
    rlUpdateShaderBuffer(ssbo_count, &zero, sizeof(zero), 0);

    unsigned prog = compute_prog;
    auto loc = [prog](const char* name) { return rlGetLocationUniform(prog, name); };
    rlEnableShader(prog);
    int max_splats = MAX_SPLATS;
    int blob_count = std::clamp(p.blob_count, 1, MAX_BLOBS);
    float by = base_y();
    float shell = p.shell_only ? p.shell_cells : 0.0f;
    rlSetUniform(loc("grid_dim"), dim, RL_SHADER_UNIFORM_IVEC3, 1);
    rlSetUniform(loc("box_min"), &box_min, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(loc("cell_size"), &p.cell_size, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("max_splats"), &max_splats, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("shape"), &p.shape, RL_SHADER_UNIFORM_INT, 1);
    float ground_y = p.center.y - p.half_extent.y;
    float patch_radius = std::min(p.half_extent.x, p.half_extent.z) * 0.85f; // room for blades to lean out
    float wl = std::sqrt(p.wind.x * p.wind.x + p.wind.z * p.wind.z);
    Vector2 wind_dir = wl > 1e-5f ? Vector2{p.wind.x / wl, p.wind.z / wl} : Vector2{1.0f, 0.0f};
    p.tuft_spacing = std::max(p.tuft_spacing, 0.3f);
    p.tuft_blades = std::clamp(p.tuft_blades, 1, 12);
    rlSetUniform(loc("ground_y"), &ground_y, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("patch_radius"), &patch_radius, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("tuft_spacing"), &p.tuft_spacing, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("tuft_height"), &p.tuft_height, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("tuft_blades"), &p.tuft_blades, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("blade_radius"), &p.blade_radius, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("tuft_spread"), &p.tuft_spread, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("wind_dir"), &wind_dir, RL_SHADER_UNIFORM_VEC2, 1);
    rlSetUniform(loc("cloud_center"), &p.center, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(loc("donut_major"), &p.donut_major, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("donut_minor"), &p.donut_minor, RL_SHADER_UNIFORM_FLOAT, 1);
    // donut -> world is "lean over, then turn about the vertical"; the shader wants the inverse
    Matrix donut_to_world = MatrixMultiply(MatrixRotateX(p.donut_tilt * DEG2RAD), MatrixRotateY(angle_deg * DEG2RAD));
    rlSetUniformMatrix(loc("donut_rot"), MatrixTranspose(donut_to_world));
    rlSetUniform(loc("blobs"), blobs, RL_SHADER_UNIFORM_VEC4, MAX_BLOBS);
    rlSetUniform(loc("blob_count"), &blob_count, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("blob_smooth"), &p.blob_smooth, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("squash"), &p.squash, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("base_y"), &by, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("noise_amp"), &p.noise_amp, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("noise_freq"), &p.noise_freq, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("noise_offset"), &offset, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(loc("radius_scale"), &p.radius_scale, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("shell_cells"), &shell, RL_SHADER_UNIFORM_FLOAT, 1);
    // the pixelated cloud's colours are chosen per splat here, not per screen sample in the draw
    Vector3 sun = Vector3Normalize(p.sun_dir);
    float sb = shade_bottom(), st = shade_top();
    int ramp_count = std::clamp(p.ramp_count, 1, MAX_RAMP);
    p.shade_smooth = std::max(p.shade_smooth, 0.25f);
    rlSetUniform(loc("sun_dir"), &sun, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(loc("shade_bottom"), &sb, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("shade_top"), &st, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("ramp_count"), &ramp_count, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("dither"), &p.dither, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("shade_smooth"), &p.shade_smooth, RL_SHADER_UNIFORM_FLOAT, 1);
    rlBindShaderBuffer(ssbo_splats, 1);
    rlBindShaderBuffer(ssbo_count, 2);
    rlComputeShaderDispatch((dim[0] + 3) / 4, (dim[1] + 3) / 4, (dim[2] + 3) / 4);
    rlDisableShader();

    // the draw call reads what the compute shader just wrote
    if (glad_glMemoryBarrier)
      glad_glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT_);
    unsigned n = 0;
    rlReadShaderBuffer(ssbo_count, &n, sizeof(n), 0);
    wanted_count = (int)n;
    splat_count = std::min(wanted_count, MAX_SPLATS);
#else
    (void)offset;
    (void)angle_deg;
#endif
  }

  /// Where the noise is at `phase` (0..1) of the sprite sheet's loop. Live wind slides the noise
  /// in a straight line, which never repeats; here it goes once round a circle so the last frame
  /// leads back into the first. The circle is sized so one frame moves as far as live wind does
  /// in 1 / sheet_fps seconds.
  Vector3 sheet_noise_offset(float phase, int frames) const {
    float speed = Vector3Length(p.wind);
    if (!p.animate || speed < 1e-5f)
      return Vector3Scale(p.wind, time);
    Vector3 u = Vector3Scale(p.wind, 1.0f / speed);
    Vector3 side = std::fabs(u.y) > 0.95f ? Vector3{1.0f, 0.0f, 0.0f} : Vector3{0.0f, 1.0f, 0.0f};
    Vector3 v = Vector3Normalize(Vector3CrossProduct(u, side));
    float radius = speed / (float)std::max(p.sheet_fps, 1) * (float)frames / (2.0f * PI);
    float a = phase * 2.0f * PI;
    return Vector3Add(Vector3Scale(u, radius * std::sin(a)), Vector3Scale(v, radius * (1.0f - std::cos(a))));
  }

  /// PIXEL_PROBES sprite sheet: bake the next missing frame of the loop, or, when the sheet is
  /// full, just pick the frame to show. One sheet frame is baked per game frame.
  void sheet_step(float dt, const Camera3D& cam, const std::vector<double>& sig, double t_start) {
#if !defined(__EMSCRIPTEN__)
    int frames = std::clamp(p.sheet_frames, 2, MAX_SHEET_FRAMES);
    p.sheet_fps = std::clamp(p.sheet_fps, 1, 60);
    if (!sheet_valid || sig != baked_signature) { // new sheet: start filling from frame 0
      sheet_valid = true;
      baked_signature = sig;
      sheet_baked = sheet_total = 0;
      sheet_full = false;
      sheet_clock = 0.0f;
    }
    bake_valid = false; // the quad buffer holds the sheet now, not the still bake
    pixel_frame_mode = PIXEL_PROBES;

    int frame = 0;
    if (sheet_baked < frames && !sheet_full) {
      int i = sheet_baked;
      float phase = (float)i / (float)frames;
      float angle = p.donut_spin != 0.0f ? (p.donut_spin > 0.0f ? 360.0f : -360.0f) * phase : donut_angle;
      run_sdf(sheet_noise_offset(phase, frames), angle);
      int total = sheet_total;
      if (splat_count > 0 && render_probes())
        total = bake_quads(i > 0); // frame 0 restarts the buffer, the rest append after it
      if (total > quad_capacity) {
        sheet_full = true; // this frame does not fit: play what is there
        wanted_quads = total;
      } else {
        sheet_first[i] = sheet_total;
        sheet_num[i] = total - sheet_total;
        sheet_total = total;
        sheet_baked++;
      }
      bake_ms = (GetTime() - t_start) * 1000.0;
      frame = std::max(sheet_baked - 1, 0); // show the frame just baked while the sheet fills
    } else {
      sheet_clock += dt;
      frame = (int)(sheet_clock * (float)p.sheet_fps) % std::max(sheet_baked, 1);
    }
    if (p.sheet_hold >= 0)
      frame = std::min(p.sheet_hold, std::max(sheet_baked - 1, 0));
    sheet_frame = frame;
    draw_first = sheet_baked > 0 ? sheet_first[frame] : 0;
    draw_count = quad_count = sheet_baked > 0 ? sheet_num[frame] : 0;
    pixel_drawn = draw_count > 0 && render_probe_squares(cam);
    compute_ms = (GetTime() - t_start) * 1000.0;
#else
    (void)dt;
    (void)cam;
    (void)sig;
    (void)t_start;
#endif
  }

  static void unload_target(RenderTexture2D& rt) {
    if (rt.id) {
      rlUnloadTexture(rt.texture.id);
      rlUnloadFramebuffer(rt.id); // also deletes the depth attachment
    }
    rt = {0};
  }

  void unload_pixel_target() {
    unload_target(pixel_rt);
    for (auto& rt : probe_rt)
      unload_target(rt);
  }

  /// A low-resolution target, w x h: color + depth as textures, nearest filtered. Rebuilt on a size change.
  static bool ensure_target(RenderTexture2D& rt, int w, int h) {
    if (rt.id && rt.texture.width == w && rt.texture.height == h)
      return true;
    unload_target(rt);
    rt.id = rlLoadFramebuffer();
    if (!rt.id)
      return false;
    rlEnableFramebuffer(rt.id);
    rt.texture = {rlLoadTexture(nullptr, w, h, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1), w, h, 1,
                  PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
#if defined(__EMSCRIPTEN__)
    rt.depth = {web_depth_texture(w, h), w, h, 1, 19};
#else
    rt.depth = {rlLoadTextureDepth(w, h, false), w, h, 1, 19};
#endif
    rlFramebufferAttach(rt.id, rt.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(rt.id, rt.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    bool ok = rlFramebufferComplete(rt.id);
    rlDisableFramebuffer();
    SetTextureFilter(rt.texture, TEXTURE_FILTER_POINT);
    SetTextureFilter(rt.depth, TEXTURE_FILTER_POINT);
    if (!ok)
      unload_target(rt);
    return ok;
  }

  /// PIXEL_PROBES: direction from the cloud's centre to probe i of n, spread evenly over a sphere.
  static Vector3 probe_dir(int i, int n) {
    float y = 1.0f - 2.0f * ((float)i + 0.5f) / (float)n;
    float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
    float phi = (float)i * 2.39996323f; // golden angle
    return {r * std::cos(phi), y, r * std::sin(phi)};
  }

  /// PIXEL_PROBES: render the cloud from every probe. Each is an orthographic camera looking at
  /// the centre, so one texel is pixel_world world units everywhere and from every probe.
  bool render_probes() {
#if !defined(__EMSCRIPTEN__)
    p.pixel_world = std::max(p.pixel_world, 0.02f);
    p.probe_count = std::clamp(p.probe_count, 1, MAX_PROBES);
    float reach = Vector3Length(p.half_extent) + p.cell_size * p.radius_scale * 2.0f;
    int n = std::clamp((int)std::ceil(2.0f * reach / p.pixel_world), 4, 512);
    double scene_near = rlGetCullDistanceNear(), scene_far = rlGetCullDistanceFar();
    rlSetClipPlanes(1.0, 2.0 * reach + 1.0); // tight around the cloud: see the z-fighting note in compute()
    probes_live = 0;
    for (int i = 0; i < p.probe_count; i++) {
      if (!ensure_target(probe_rt[i], n, n))
        break;
      Vector3 dir = probe_dir(i, p.probe_count);
      Camera3D cam = {0};
      cam.position = Vector3Add(p.center, Vector3Scale(dir, reach + 1.0f));
      cam.target = p.center;
      cam.up = std::fabs(dir.y) > 0.9f ? Vector3{0.0f, 0.0f, 1.0f} : Vector3{0.0f, 1.0f, 0.0f};
      cam.fovy = n * p.pixel_world; // orthographic: the view's height in world units
      cam.projection = CAMERA_ORTHOGRAPHIC;
      BeginTextureMode(probe_rt[i]);
      ClearBackground(BLANK);
      BeginMode3D(cam);
      probe_vp[i] = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
      draw_splats(2); // the ramp band itself, not its colour: the bake and the draw look the colour up
      EndMode3D();
      EndTextureMode();
      probes_live++;
    }
    rlSetClipPlanes(scene_near, scene_far);
    return probes_live > 0;
#else
    return false;
#endif
  }

  /// Step 2: the cloud. Smooth mode: one instanced draw, a sphere per splat. Pixelated mode: the
  /// low-resolution image compute() rendered, put back with its depth. Call inside BeginMode3D.
  void draw() {
    if (!p.enabled || !ready)
      return;
    if (p.draw_box)
      DrawCubeWiresV(p.center, Vector3Scale(p.half_extent, 2.0f), YELLOW);
    bool screen_grid = pixel_drawn && pixel_frame_mode == PIXEL_SCREEN;
    if (uses_baked() && !screen_grid) {
      if (pixel_drawn)
        draw_composite();
      return;
    }
#if !defined(__EMSCRIPTEN__)
    if (splat_count <= 0)
      return;
    if (!p.pixelate) {
      draw_splats(0);
      return;
    }
    if (!pixel_drawn)
      return;
    if (pixel_frame_mode == PIXEL_CAPTURE) {
      draw_locked_pixels(pixel_rt, capture_vp);
      return;
    }
    if (pixel_frame_mode == PIXEL_PROBES) {
      draw_composite();
      return;
    }
    if (pixel_frame_mode == PIXEL_PINNED) {
      draw_sprite();
      return;
    }
#endif
    if (!screen_grid)
      return;
    rlDrawRenderBatchActive();
    rlEnableShader(pixel_shader.id);
    int slot_color = 0, slot_depth = 1;
    rlSetUniform(GetShaderLocation(pixel_shader, "tex_color"), &slot_color, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(pixel_shader, "tex_depth"), &slot_depth, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(pixel_shader, "pass_range"), pass_range, RL_SHADER_UNIFORM_VEC2, 1);
    rlSetUniform(GetShaderLocation(pixel_shader, "scene_range"), scene_range, RL_SHADER_UNIFORM_VEC2, 1);
    rlActiveTextureSlot(1);
    rlEnableTexture(pixel_rt.depth.id);
    rlActiveTextureSlot(0);
    rlEnableTexture(pixel_rt.texture.id);
    rlEnableVertexArray(plain_vao()); // any VAO: the shader builds its triangle from gl_VertexID
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
  }

  /// Save the low-resolution cloud image of the last frame as a PNG (transparent where it missed).
  bool export_pixels(const char* path) {
    const Texture2D& tex = pixel_frame_mode == PIXEL_PROBES ? probe_rt[0].texture : pixel_rt.texture;
    if (!pixel_drawn || !tex.id)
      return false;
    Image img = LoadImageFromTexture(tex);
    ImageFlipVertical(&img); // GL textures are bottom-up
    if (pixel_frame_mode == PIXEL_PROBES) { // probe images hold the ramp band, not its colour
      Color* px = (Color*)img.data;
      for (int i = 0; i < img.width * img.height; i++) {
        if (px[i].a == 0)
          continue;
        const float* rc = p.ramp[std::min((int)px[i].r, MAX_RAMP - 1)];
        px[i] = {(unsigned char)(rc[0] * 255.0f), (unsigned char)(rc[1] * 255.0f), (unsigned char)(rc[2] * 255.0f), 255};
      }
    }
    bool ok = ExportImage(img, path);
    UnloadImage(img);
    return ok;
  }

  /// PIXEL_PROBES: turn the probe images into the quad list (cloud_bake.comp), one probe after
  /// another so a cell seen by several probes is listed once, by the first of them.
  /// @param append keep the quads already in the buffer and add after them (sprite sheet frames).
  /// @return the quad counter afterwards: every quad wanted so far, which can exceed quad_capacity.
  int bake_quads(bool append) {
#if !defined(__EMSCRIPTEN__)
    float snap = p.pixel_world;
    float reach = Vector3Length(p.half_extent) + p.cell_size * p.radius_scale * 2.0f;
    int lattice_min[3], lattice_dim[3];
    const float c[3] = {p.center.x, p.center.y, p.center.z};
    for (int a = 0; a < 3; a++) {
      lattice_min[a] = (int)std::floor((c[a] - reach) / snap) - 1;
      lattice_dim[a] = (int)std::ceil(2.0f * reach / snap) + 3;
    }
    int words = (int)(((long long)lattice_dim[0] * lattice_dim[1] * lattice_dim[2] + 31) / 32);
    if (words != occupancy_words) {
      if (ssbo_occupancy)
        rlUnloadShaderBuffer(ssbo_occupancy);
      ssbo_occupancy = rlLoadShaderBuffer((unsigned)words * sizeof(unsigned), nullptr, RL_DYNAMIC_COPY);
      occupancy_words = words;
    }
    std::vector<unsigned> zeros((size_t)words, 0u);
    rlUpdateShaderBuffer(ssbo_occupancy, zeros.data(), (unsigned)words * sizeof(unsigned), 0);
    if (!append) {
      unsigned zero = 0;
      rlUpdateShaderBuffer(ssbo_quad_count, &zero, sizeof(zero), 0);
    }

    unsigned prog = bake_prog;
    auto loc = [prog](const char* name) { return rlGetLocationUniform(prog, name); };
    rlEnableShader(prog);
    int slot_color = 0, slot_depth = 1, max_quads = quad_capacity;
    rlSetUniform(loc("tex_color"), &slot_color, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("tex_depth"), &slot_depth, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(loc("snap"), &snap, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(loc("lattice_min"), lattice_min, RL_SHADER_UNIFORM_IVEC3, 1);
    rlSetUniform(loc("lattice_dim"), lattice_dim, RL_SHADER_UNIFORM_IVEC3, 1);
    rlSetUniform(loc("max_quads"), &max_quads, RL_SHADER_UNIFORM_INT, 1);
    rlBindShaderBuffer(ssbo_quads, 3);
    rlBindShaderBuffer(ssbo_quad_count, 4);
    rlBindShaderBuffer(ssbo_occupancy, 5);
    for (int i = 0; i < probes_live; i++) {
      int grid[2] = {probe_rt[i].texture.width, probe_rt[i].texture.height};
      rlSetUniform(loc("grid"), grid, RL_SHADER_UNIFORM_IVEC2, 1);
      rlSetUniformMatrix(loc("probe_inv"), MatrixInvert(probe_vp[i]));
      rlActiveTextureSlot(1);
      rlEnableTexture(probe_rt[i].depth.id);
      rlActiveTextureSlot(0);
      rlEnableTexture(probe_rt[i].texture.id);
      rlComputeShaderDispatch((grid[0] + 7) / 8, (grid[1] + 7) / 8, 1);
      // the next probe must see the cells this one took
      if (glad_glMemoryBarrier)
        glad_glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT_);
    }
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();

    unsigned n = 0;
    rlReadShaderBuffer(ssbo_quad_count, &n, sizeof(n), 0);
    bake_count++;
    return (int)n;
#else
    (void)append;
    return 0;
#endif
  }

  /// PIXEL_PROBES: the baked quad list, one instanced draw. Into whatever target and 3D mode is current.
  void draw_quads() {
    rlDrawRenderBatchActive();
    Matrix view = rlGetMatrixModelview();
    Vector3 right = {view.m0, view.m4, view.m8}, up = {view.m1, view.m5, view.m9};
    Shader& sh = quad_shader;
    rlEnableShader(sh.id);
    rlSetUniform(GetShaderLocation(sh, "view_right"), &right, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "view_up"), &up, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "snap"), &p.pixel_world, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(GetShaderLocation(sh, "pixel_scale"), &p.pixel_scale, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(GetShaderLocation(sh, "rank_bias"), &rank_bias, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(GetShaderLocation(sh, "ramp"), p.ramp, RL_SHADER_UNIFORM_VEC3, MAX_RAMP);
    rlSetUniformMatrix(GetShaderLocation(sh, "mvp"), MatrixMultiply(view, rlGetMatrixProjection()));
    rlDisableBackfaceCulling();
#if defined(__EMSCRIPTEN__)
    // WebGL 2 has no "first instance": the slice is chosen by where the attribute starts
    rlEnableVertexArray(web_vao);
    rlEnableVertexBuffer(web_vbo);
    rlSetVertexAttribute((unsigned)web_quad_loc, 4, RL_FLOAT, false, 16, draw_first * 16);
#else
    rlSetUniform(GetShaderLocation(sh, "first_quad"), &draw_first, RL_SHADER_UNIFORM_INT, 1);
    rlBindShaderBuffer(ssbo_quads, 3);
    rlEnableVertexArray(sphere.vaoId); // any VAO: the shader builds its squares from gl_VertexID
#endif
    rlDrawVertexArrayInstanced(0, 6, draw_count); // only this slice of the buffer: one frame
    rlDisableVertexArray();
    rlEnableBackfaceCulling();
    rlDisableShader();
  }

  /// PIXEL_PROBES: draw every probe's squares, seen from the view camera, into pixel_rt at screen
  /// size. They get a pass of their own because they overlap each other while all facing the
  /// viewer, which makes neighbours nearly coplanar. In the scene's depth buffer (0.01..1000,
  /// steps of several millimetres at the cloud) those near-ties flip with the slightest camera
  /// move. Here the depth range is wrapped tightly around the cloud, a few thousand times finer.
  bool render_probe_squares(const Camera3D& cam) {
    if (!ensure_target(pixel_rt, GetScreenWidth(), GetScreenHeight()))
      return false;
    float reach = Vector3Length(p.half_extent) + p.cell_size * p.radius_scale * 2.0f + p.pixel_world * 2.0f;
    float dist = Vector3Distance(cam.position, p.center);
    double n = std::max(dist - reach, 0.05f), f = dist + reach;
    // one lattice rank = 2 mm towards the viewer at the cloud's centre, expressed in NDC depth
    double at = std::max((double)dist, n);
    rank_bias = (float)(0.002 * 2.0 * f * n / ((f - n) * at * at));
    double scene_near = rlGetCullDistanceNear(), scene_far = rlGetCullDistanceFar();
    rlSetClipPlanes(n, f);
    BeginTextureMode(pixel_rt);
    ClearBackground(BLANK);
    BeginMode3D(cam);
    capture_vp = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    if ((p.probe_snap || uses_baked()) && draw_count > 0) {
      draw_quads(); // the baked list (or the current sheet frame's slice of it): one instanced call
    } else {
      for (int i = 0; i < probes_live; i++) // unsnapped: each probe's raw texels, straight from its image
        draw_locked_pixels(probe_rt[i], probe_vp[i], 0.0f, true);
    }
    EndMode3D();
    EndTextureMode();
    rlSetClipPlanes(scene_near, scene_far);
    return true;
  }

  /// PIXEL_PROBES: pixel_rt (screen size, rendered with capture_vp) over the scene, with each
  /// pixel's depth converted to the scene's depth so the cloud still sorts against everything else.
  void draw_composite() {
    rlDrawRenderBatchActive();
    int slot_color = 0, slot_depth = 1;
    Shader& sh = composite_shader;
    rlEnableShader(sh.id);
    rlSetUniform(GetShaderLocation(sh, "tex_color"), &slot_color, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "tex_depth"), &slot_depth, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniformMatrix(GetShaderLocation(sh, "sprite_inv"), MatrixInvert(capture_vp));
    rlSetUniformMatrix(GetShaderLocation(sh, "view_vp"), MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
    rlActiveTextureSlot(1);
    rlEnableTexture(pixel_rt.depth.id);
    rlActiveTextureSlot(0);
    rlEnableTexture(pixel_rt.texture.id);
    rlEnableVertexArray(plain_vao()); // any VAO: the shader builds its triangle from gl_VertexID
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
  }

  /// PIXEL_PINNED: pixel_rt as one quad standing at the cloud's centre, facing the camera.
  void draw_sprite() {
#if !defined(__EMSCRIPTEN__)
    rlDrawRenderBatchActive();
    Matrix view_vp = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    int slot_color = 0, slot_depth = 1;
    Shader& sh = sprite_shader;
    rlEnableShader(sh.id);
    rlSetUniform(GetShaderLocation(sh, "tex_color"), &slot_color, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "tex_depth"), &slot_depth, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "center"), &p.center, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "axis_right"), &sprite_right, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "axis_up"), &sprite_up, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniformMatrix(GetShaderLocation(sh, "sprite_inv"), MatrixInvert(capture_vp));
    rlSetUniformMatrix(GetShaderLocation(sh, "view_vp"), view_vp);
    rlSetUniformMatrix(GetShaderLocation(sh, "mvp"), view_vp);
    rlActiveTextureSlot(1);
    rlEnableTexture(pixel_rt.depth.id);
    rlActiveTextureSlot(0);
    rlEnableTexture(pixel_rt.texture.id);
    rlDisableBackfaceCulling();
    rlEnableVertexArray(sphere.vaoId); // any VAO: the shader builds its quad from gl_VertexID
    rlDrawVertexArray(0, 6);
    rlDisableVertexArray();
    rlEnableBackfaceCulling();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
#endif
  }

  /// PIXEL_CAPTURE / PIXEL_PROBES: one viewer-facing square per pixel of `rt` (rendered with the
  /// view * projection `rt_vp`), at that pixel's world position.
  void draw_locked_pixels(const RenderTexture2D& rt, const Matrix& rt_vp, float snap = 0.0f,
                          bool color_is_band = false) {
#if !defined(__EMSCRIPTEN__)
    rlDrawRenderBatchActive();
    Matrix view = rlGetMatrixModelview();
    Vector3 right = {view.m0, view.m4, view.m8}, up = {view.m1, view.m5, view.m9};
    int grid[2] = {rt.texture.width, rt.texture.height};
    int slot_color = 0, slot_depth = 1;
    Shader& sh = world_shader;
    rlEnableShader(sh.id);
    rlSetUniform(GetShaderLocation(sh, "tex_color"), &slot_color, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "tex_depth"), &slot_depth, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "grid"), grid, RL_SHADER_UNIFORM_IVEC2, 1);
    rlSetUniform(GetShaderLocation(sh, "view_right"), &right, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "view_up"), &up, RL_SHADER_UNIFORM_VEC3, 1);
    rlSetUniform(GetShaderLocation(sh, "pixel_scale"), &p.pixel_scale, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(GetShaderLocation(sh, "snap"), &snap, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(GetShaderLocation(sh, "rank_bias"), &rank_bias, RL_SHADER_UNIFORM_FLOAT, 1);
    int is_band = color_is_band ? 1 : 0;
    rlSetUniform(GetShaderLocation(sh, "color_is_band"), &is_band, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(GetShaderLocation(sh, "ramp"), p.ramp, RL_SHADER_UNIFORM_VEC3, MAX_RAMP);
    rlSetUniformMatrix(GetShaderLocation(sh, "capture_inv"), MatrixInvert(rt_vp));
    rlSetUniformMatrix(GetShaderLocation(sh, "mvp"), MatrixMultiply(view, rlGetMatrixProjection()));
    rlActiveTextureSlot(1);
    rlEnableTexture(rt.depth.id);
    rlActiveTextureSlot(0);
    rlEnableTexture(rt.texture.id);
    rlDisableBackfaceCulling();
    rlEnableVertexArray(sphere.vaoId); // any VAO: the shader builds its squares from gl_VertexID
    rlDrawVertexArrayInstanced(0, 6, grid[0] * grid[1]);
    rlDisableVertexArray();
    rlEnableBackfaceCulling();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
#endif
  }

  /// The instanced sphere draw, into whatever target and 3D mode is current.
  /// ramp_mode: 0 = smooth lit spheres, 1 = flat ramp colour per splat, 2 = the ramp band as a value,
  /// 3 = ramp colour picked per fragment from its light (Params::ramp_per_fragment).
  void draw_splats(int ramp_mode) {
#if defined(__EMSCRIPTEN__)
    if (!web_splats_ok)
      return;
#endif
    rlDrawRenderBatchActive(); // flush raylib's own batch before issuing a raw draw
    int ramp_on = ramp_mode;
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "use_ramp"), &ramp_on, SHADER_UNIFORM_INT);
    SetShaderValueV(draw_shader, GetShaderLocation(draw_shader, "ramp"), p.ramp, SHADER_UNIFORM_VEC3, MAX_RAMP);
    int ramp_count = std::clamp(p.ramp_count, 1, MAX_RAMP);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "ramp_count"), &ramp_count, SHADER_UNIFORM_INT);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "dither"), &p.dither, SHADER_UNIFORM_FLOAT);

    Vector3 sun = Vector3Normalize(p.sun_dir);
    float by = shade_bottom(), ty = shade_top();
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "sun_dir"), &sun, SHADER_UNIFORM_VEC3);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "cloud_color"), p.color, SHADER_UNIFORM_VEC3);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "normal_blend"), &p.normal_blend,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "base_y"), &by, SHADER_UNIFORM_FLOAT);
    SetShaderValue(draw_shader, GetShaderLocation(draw_shader, "top_y"), &ty, SHADER_UNIFORM_FLOAT);

    rlEnableShader(draw_shader.id);
    rlSetUniformMatrix(GetShaderLocation(draw_shader, "mvp"),
                       MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()));
#if !defined(__EMSCRIPTEN__)
    rlBindShaderBuffer(ssbo_splats, 1);
#endif
    rlEnableVertexArray(sphere.vaoId);
    if (sphere.indices)
      rlDrawVertexArrayElementsInstanced(0, sphere.triangleCount * 3, 0, splat_count);
    else
      rlDrawVertexArrayInstanced(0, sphere.vertexCount, splat_count);
    rlDisableVertexArray();
    rlDisableShader();
  }

  // ---- parameters by name (for script bindings) ----

  enum class Kind { Float, Int, Bool };
  struct Field {
    const char* name;
    Kind kind;
    void* ptr;
  };

  /// Every scalar setting. Vectors are exposed per component (wind_x, sun_y, ...).
  template <typename F> void each_field(F&& f) {
    Field fields[] = {
        {"shape", Kind::Int, &p.shape}, // 0 blobs, 1 donut, 2 grass
        {"tuft_spacing", Kind::Float, &p.tuft_spacing},
        {"tuft_height", Kind::Float, &p.tuft_height},
        {"tuft_blades", Kind::Int, &p.tuft_blades},
        {"blade_radius", Kind::Float, &p.blade_radius},
        {"tuft_spread", Kind::Float, &p.tuft_spread},
        {"donut_radius", Kind::Float, &p.donut_major},
        {"donut_thickness", Kind::Float, &p.donut_minor},
        {"donut_tilt", Kind::Float, &p.donut_tilt},
        {"donut_spin", Kind::Float, &p.donut_spin},
        {"blobs", Kind::Int, &p.blob_count},
        {"seed", Kind::Int, &p.seed},
        {"blob_smooth", Kind::Float, &p.blob_smooth},
        {"squash", Kind::Float, &p.squash},
        {"noise_amount", Kind::Float, &p.noise_amp},
        {"noise_frequency", Kind::Float, &p.noise_freq},
        {"wind_x", Kind::Float, &p.wind.x},
        {"wind_y", Kind::Float, &p.wind.y},
        {"wind_z", Kind::Float, &p.wind.z},
        {"animate", Kind::Bool, &p.animate},
        {"cell_size", Kind::Float, &p.cell_size},
        {"radius", Kind::Float, &p.radius_scale},
        {"shell_only", Kind::Bool, &p.shell_only},
        {"shell_depth", Kind::Float, &p.shell_cells},
        {"sun_x", Kind::Float, &p.sun_dir.x},
        {"sun_y", Kind::Float, &p.sun_dir.y},
        {"sun_z", Kind::Float, &p.sun_dir.z},
        {"color_r", Kind::Float, &p.color[0]},
        {"color_g", Kind::Float, &p.color[1]},
        {"color_b", Kind::Float, &p.color[2]},
        {"normal_blend", Kind::Float, &p.normal_blend},
        {"show_box", Kind::Bool, &p.draw_box},
        {"pixelate", Kind::Bool, &p.pixelate},
        {"pixel_size", Kind::Int, &p.pixel_size},
        {"ramp_steps", Kind::Int, &p.ramp_count},
        {"dither", Kind::Float, &p.dither},
        {"ramp_per_fragment", Kind::Bool, &p.ramp_per_fragment},
        {"shade_smooth", Kind::Float, &p.shade_smooth},
        {"pixel_mode", Kind::Int, &p.pixel_mode}, // 0 screen grid, 1 capture camera, 2 pinned to the cloud, 3 probes
        {"probes", Kind::Int, &p.probe_count},
        {"probe_snap", Kind::Bool, &p.probe_snap},
        {"sheet", Kind::Bool, &p.sheet},
        {"sheet_frames", Kind::Int, &p.sheet_frames},
        {"sheet_fps", Kind::Int, &p.sheet_fps},
        {"sheet_hold", Kind::Int, &p.sheet_hold},
        {"use_baked", Kind::Bool, &p.use_baked},
        {"pixel_world", Kind::Float, &p.pixel_world},
        {"pixel_scale", Kind::Float, &p.pixel_scale},
    };
    for (auto& fd : fields)
      f(fd);
  }

  /// @return false when no setting has that name.
  bool get_param(const char* name, double& out) {
    bool found = false;
    each_field([&](Field& fd) {
      if (std::strcmp(fd.name, name) != 0)
        return;
      found = true;
      out = fd.kind == Kind::Float ? *(float*)fd.ptr : fd.kind == Kind::Int ? *(int*)fd.ptr : *(bool*)fd.ptr;
    });
    return found;
  }

  bool set_param(const char* name, double v) {
    bool found = false;
    each_field([&](Field& fd) {
      if (std::strcmp(fd.name, name) != 0)
        return;
      found = true;
      if (fd.kind == Kind::Float)
        *(float*)fd.ptr = (float)v;
      else if (fd.kind == Kind::Int)
        *(int*)fd.ptr = (int)v;
      else
        *(bool*)fd.ptr = v != 0.0;
    });
    return found;
  }

  // ---- ui ----

  void draw_imgui() {
    { // the baked file: what the web build draws, and what desktop draws with "use baked file" on
#if defined(__EMSCRIPTEN__)
      ImGui::TextWrapped("Web build: drawn from a baked file. Shape settings do nothing here; colours, "
                         "square scale, sheet fps and hold frame do.");
#else
      ImGui::Checkbox("Use baked file (what the web shows)", &p.use_baked);
      if (!baked_path.empty() && ImGui::Button("Save baked file"))
        save_baked(baked_path.c_str());
#endif
      ImGui::Text("baked file: %s", baked_path.empty() ? "(none named)" : baked_path.c_str());
      if (uses_baked()) {
        if (baked_failed)
          ImGui::TextColored({1.0f, 0.4f, 0.3f, 1.0f}, "could not load it");
        else if (!baked_loaded_path.empty()) {
          ImGui::Text("%d frame(s), %d quads, %d bytes; showing frame %d", baked_frames, sheet_total, baked_bytes, sheet_frame + 1);
          if (baked_hash != content_hash())
            ImGui::TextColored({1.0f, 0.75f, 0.3f, 1.0f}, "baked from other settings than these: re-save it on desktop");
        }
      }
      ImGui::Separator();
    }
    if (!available()) {
      ImGui::TextDisabled("needs GL 4.3 compute (not in this build)");
      return;
    }
    ImGui::Checkbox("Cloud enabled", &p.enabled);
    if (failed)
      ImGui::TextColored({1.0f, 0.4f, 0.3f, 1.0f}, "shaders failed to load; see the log");
    if (!p.enabled)
      return;
    ImGui::Text("splats %d   (%d x %d x %d = %d cells)", splat_count, dim[0], dim[1], dim[2],
                dim[0] * dim[1] * dim[2]);
    ImGui::Text("triangles %.2f M", (double)splat_count * sphere.triangleCount / 1e6);
    if (wanted_count > MAX_SPLATS)
      ImGui::TextColored({1.0f, 0.4f, 0.3f, 1.0f}, "over capacity: %d wanted, %d max", wanted_count, MAX_SPLATS);

    if (ImGui::TreeNodeEx("Shape (SDF)", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::DragFloat3("Center", &p.center.x, 0.1f);
      ImGui::DragFloat3("Half extent", &p.half_extent.x, 0.1f, 4.5f, 40.0f);
      ImGui::Combo("Shape", &p.shape, "Blobs\0Donut\0Grass\0");
      if (p.shape == 2) {
        ImGui::SliderFloat("Tuft spacing", &p.tuft_spacing, 0.5f, 4.0f, "%.2f");
        ImGui::SliderFloat("Tuft height", &p.tuft_height, 0.5f, 5.0f, "%.2f");
        ImGui::SliderInt("Blades per tuft", &p.tuft_blades, 1, 12);
        ImGui::SliderFloat("Blade radius", &p.blade_radius, 0.05f, 0.5f, "%.2f");
        ImGui::SliderFloat("Tuft spread", &p.tuft_spread, 0.0f, 0.8f, "%.2f");
        ImGui::TextDisabled("sway: Noise amount = bend, Noise frequency = gust size, Wind = flow");
      } else if (p.shape == 1) {
        ImGui::SliderFloat("Donut radius", &p.donut_major, 1.0f, 15.0f, "%.1f");
        ImGui::SliderFloat("Donut thickness", &p.donut_minor, 0.3f, 6.0f, "%.1f");
        ImGui::SliderFloat("Donut tilt (deg)", &p.donut_tilt, -90.0f, 90.0f, "%.0f");
        ImGui::SliderFloat("Donut spin (deg/s)", &p.donut_spin, -180.0f, 180.0f, "%.0f");
      } else {
        ImGui::SliderInt("Blobs", &p.blob_count, 1, MAX_BLOBS);
        ImGui::SliderInt("Seed", &p.seed, 0, 50);
        ImGui::SliderFloat("Blob smoothing", &p.blob_smooth, 0.05f, 4.0f, "%.2f");
        ImGui::SliderFloat("Squash", &p.squash, 1.0f, 3.0f, "%.2f");
      }
      ImGui::SliderFloat("Noise amount", &p.noise_amp, 0.0f, 2.5f, "%.2f");
      ImGui::SliderFloat("Noise frequency", &p.noise_freq, 0.05f, 2.0f, "%.2f");
      ImGui::Checkbox("Animate", &p.animate);
      ImGui::DragFloat3("Wind", &p.wind.x, 0.01f, -2.0f, 2.0f, "%.2f");
      ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Splats", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::SliderFloat("Cell size", &p.cell_size, 0.15f, 1.0f, "%.2f");
      ImGui::SliderFloat("Radius (cells)", &p.radius_scale, 0.2f, 3.0f, "%.2f");
      ImGui::Checkbox("Surface shell only", &p.shell_only);
      if (p.shell_only)
        ImGui::SliderFloat("Shell depth (cells)", &p.shell_cells, 0.5f, 8.0f, "%.1f");
      ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Look", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::ColorEdit3("Color", p.color, ImGuiColorEditFlags_NoInputs);
      ImGui::SliderFloat("Cloud normal blend", &p.normal_blend, 0.0f, 1.0f, "%.2f");
      ImGui::DragFloat3("Sun direction", &p.sun_dir.x, 0.01f, -1.0f, 1.0f, "%.2f");
      ImGui::Checkbox("Show grid box", &p.draw_box);
      ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Pixelation", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Checkbox("Pixelate", &p.pixelate);
      if (p.pixelate) {
        ImGui::Combo("Pixel grid", &p.pixel_mode,
                     "Screen (shimmers)\0Capture camera\0Pinned to cloud\0Probes (squares in the world)\0");
        if (p.pixel_mode == PIXEL_PROBES) {
          ImGui::SliderInt("Probes", &p.probe_count, 1, MAX_PROBES);
          ImGui::Checkbox("Snap squares to a world lattice", &p.probe_snap);
          ImGui::SliderFloat("Pixel square size", &p.pixel_scale, 0.5f, 3.0f, "%.2f");
          ImGui::Text("%d probes x %d x %d texels", probes_live, probe_rt[0].texture.width, probe_rt[0].texture.height);
          if (p.probe_snap) {
            bool moving = p.animate || p.donut_spin != 0.0f;
            ImGui::Checkbox("Bake animation to a sprite sheet", &p.sheet);
            if (p.sheet) {
              ImGui::SliderInt("Sheet frames", &p.sheet_frames, 2, MAX_SHEET_FRAMES);
              ImGui::SliderInt("Sheet fps", &p.sheet_fps, 1, 30);
              ImGui::SliderInt("Hold frame (-1 plays)", &p.sheet_hold, -1, MAX_SHEET_FRAMES - 1);
            }
            if (moving && p.sheet) {
              int frames = std::clamp(p.sheet_frames, 2, MAX_SHEET_FRAMES);
              ImGui::Text("sheet: frame %d / %d%s, %d quads in all", sheet_frame + 1, sheet_baked,
                          sheet_baked < frames && !sheet_full ? " (filling)" : "", sheet_total);
              if (sheet_full)
                ImGui::TextColored({1.0f, 0.4f, 0.3f, 1.0f}, "sheet does not fit: %d of %d frames (%d quads max)",
                                   sheet_baked, frames, quad_capacity);
            } else {
              ImGui::Text("quads %d, %s", quad_count, moving ? "re-baking every frame" : "baked");
              if (wanted_quads > quad_capacity)
                ImGui::TextColored({1.0f, 0.4f, 0.3f, 1.0f}, "over capacity: %d wanted, %d max", wanted_quads, quad_capacity);
            }
            ImGui::Text("bake #%d took %.1f ms", bake_count, bake_ms);
            if (ImGui::Button("Re-bake"))
              rebake();
          }
          ImGui::Text("cloud update %.2f ms this frame", compute_ms);
        }
        if (p.pixel_mode == PIXEL_PINNED || p.pixel_mode == PIXEL_PROBES)
          ImGui::SliderFloat("Pixel size (world)", &p.pixel_world, 0.05f, 1.0f, "%.2f");
        else
          ImGui::SliderInt("Pixel size (screen)", &p.pixel_size, 1, 24);
        ImGui::Text("grid %d x %d", pixel_rt.texture.width, pixel_rt.texture.height);
        ImGui::SliderInt("Ramp steps", &p.ramp_count, 1, MAX_RAMP);
        ImGui::TextUnformatted("Ramp (dark to light)");
        for (int i = 0; i < std::clamp(p.ramp_count, 1, MAX_RAMP); i++) {
          ImGui::PushID(i);
          ImGui::SameLine();
          ImGui::ColorEdit3("##ramp", p.ramp[i], ImGuiColorEditFlags_NoInputs);
          ImGui::PopID();
        }
        ImGui::SliderFloat("Dither", &p.dither, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Band smoothing (cells)", &p.shade_smooth, 0.5f, 4.0f, "%.1f");
        ImGui::TextDisabled("colours are fixed per splat; \"Cloud normal blend\" has no effect here");
        if (p.pixel_mode == PIXEL_CAPTURE) {
          if (ImGui::Button("Capture from this view"))
            recapture();
          ImGui::SameLine();
          ImGui::TextDisabled("sampled from (%.0f, %.0f, %.0f)", capture_cam.position.x, capture_cam.position.y,
                              capture_cam.position.z);
          ImGui::SliderFloat("Pixel square size", &p.pixel_scale, 0.5f, 3.0f, "%.2f");
        }
      }
      ImGui::TreePop();
    }
  }
};

} // namespace SplatCloud
