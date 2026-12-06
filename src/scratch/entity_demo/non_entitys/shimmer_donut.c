// Non-entity: the shimmering donut. The very first pixelated donut, kept beside the current one
// (ctx.cloud, baked probe squares) so the two can be compared. It is a second splat system set
// up the way that first version worked:
//   - the spheres are drawn into a target pixel_size times smaller than the screen, so the pixel
//     grid belongs to the screen and every camera move samples the donut again;
//   - each fragment picks its ramp colour from its own light value (ramp_per_fragment).
// Both make its pixels change as the camera moves: that is the shimmer.
// It can stand on its own patch of grass. That grass is not a shimmer version: it is a copy of
// the level's grass (ctx.grass, baked probe squares), moved under this donut.
// The type is SplatCloud::System (src/mylibs/splat_cloud.hpp); this file only owns the instance,
// its settings and when it runs. On desktop the compute shader places the splats every frame.
// The web build has no compute shaders: there the splats come from a file the desktop build
// saved (cloud.splats_path), and the grass patch from its baked quad file.
// Reads: ctx.camera, the frame time. Writes: ctx.shimmer_donut.
//
//   shimmer_donut_reset(d)     reset_level(): the first version's settings, switched off
//   shimmer_donut_copy_grass(d, grass_params, on, baked_path)   Lua shimmer_donut_grass(): grass like
//                              the level's, under it
//   shimmer_donut_save(d)      Lua shimmer_donut_bake_save(): write the files the web build draws
//   shimmer_donut_update(ctx)  update(), beside ctx.cloud.compute(): SDF pass + low-resolution image
//   shimmer_donut_draw(d)      update(), beside ctx.cloud.draw(): the image goes over the frame
//   shimmer_donut_imgui(d)     Scene panel
//   shimmer_donut_unload(d)    main(), at exit
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp. It is C++
// despite the extension and is not compiled on its own.

struct shimmer_donut_data {
  SplatCloud::System cloud; // its own splat system; ctx.cloud is the current donut
  SplatCloud::System grass; // the patch it stands on: the level's grass settings, moved here
};

/// Everything shimmer_donut_update() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept ShimmerDonutCtx =
    std::same_as<decltype(T::shimmer_donut), shimmer_donut_data> && // the donut itself
    std::same_as<decltype(T::camera), Camera3D>;                    // the grid is sampled from the view

/** @brief Back to the first version's settings, switched off. The same donut as donut.lua, moved aside. */
inline void shimmer_donut_reset(shimmer_donut_data& d) {
  d.grass.reset();
  d.cloud.reset();
  SplatCloud::Params& p = d.cloud.p;
  p.shape = 1;                         // donut
  p.center = {24.0f, 7.0f, 0.0f};      // right of the current donut (at x 0), clear of the grass
  p.half_extent = {10.0f, 6.5f, 10.0f};
  p.donut_major = 6.0f;
  p.donut_minor = 2.2f;
  p.donut_tilt = 25.0f;
  p.cell_size = 0.3f;
  p.noise_amp = 0.6f;
  p.pixelate = true;
  p.pixel_mode = SplatCloud::PIXEL_SCREEN; // the grid belongs to the screen
  p.pixel_size = 6;                        // screen pixels per grid cell
  p.ramp_per_fragment = true;              // colour from each fragment's own light
  p.ramp_count = 5;                        // the default ramp is the same five colours donut.lua sets
}

/**
 * @brief Give it a patch of grass with the settings of `level_grass`, centred under the donut.
 *        It cannot share the level's baked file: the squares in that one are where the level's
 *        own patch stands. `baked_path` names this patch's own file (what the web build draws).
 */
inline void shimmer_donut_copy_grass(shimmer_donut_data& d, const SplatCloud::Params& level_grass, bool on,
                                     const char* baked_path) {
  d.grass.reset();
  d.grass.p = level_grass;
  d.grass.p.center.x = d.cloud.p.center.x;
  d.grass.p.center.z = d.cloud.p.center.z;
  d.grass.p.use_baked = false;
  d.grass.p.enabled = on && SplatCloud::System::available();
  d.grass.baked_path = baked_path ? baked_path : "";
}

/**
 * @brief Desktop: write the files the web build draws from: the donut's splats (cloud.splats_path)
 *        and the grass patch's baked quads (grass.baked_path).
 * @return bytes written in all; 0 when either file is unnamed or could not be written yet.
 */
inline int shimmer_donut_save(shimmer_donut_data& d) {
  if (d.cloud.splats_path.empty())
    return 0;
  int splats = d.cloud.save_splats(d.cloud.splats_path.c_str());
  int grass = d.grass.p.enabled && !d.grass.baked_path.empty() ? d.grass.save_baked(d.grass.baked_path.c_str()) : 0;
  if (!splats || (d.grass.p.enabled && !grass))
    return 0;
  return splats + grass;
}

/** @brief Place the splats and render the low-resolution image for this frame. No-op while off. */
inline void shimmer_donut_update(ShimmerDonutCtx auto& ctx) {
  ctx.shimmer_donut.cloud.compute(GetFrameTime(), ctx.camera);
  ctx.shimmer_donut.grass.compute(GetFrameTime(), ctx.camera);
}

/** @brief Put this frame's image over the scene, depth included. Call inside the 3D pass. */
inline void shimmer_donut_draw(shimmer_donut_data& d) {
  d.grass.draw();
  d.cloud.draw();
}

/** @brief Scene panel: the switch and the settings that matter for the comparison. */
inline void shimmer_donut_imgui(shimmer_donut_data& d) {
  SplatCloud::Params& p = d.cloud.p;
  if (!SplatCloud::System::available()) {
    ImGui::TextDisabled("needs GL 4.3 compute");
    return;
  }
  ImGui::Checkbox("Show (the first pixelated donut)", &p.enabled);
  ImGui::TextWrapped("Screen-fixed pixel grid, colour picked per fragment. Move the camera: its "
                     "pixels change, the current donut's do not.");
  ImGui::SliderInt("Pixel size", &p.pixel_size, 1, 24);
  ImGui::Checkbox("Colour per fragment", &p.ramp_per_fragment);
  ImGui::SliderFloat("Dither", &p.dither, 0.0f, 1.0f, "%.2f");
  ImGui::DragFloat3("Centre", &p.center.x, 0.1f);
  ImGui::Text("%d splats, grid %d x %d", d.cloud.splat_count, d.cloud.pixel_rt.texture.width,
              d.cloud.pixel_rt.texture.height);
  ImGui::Checkbox("Grass under it (baked squares, set up by shimmer_donut_grass)", &d.grass.p.enabled);
}

/** @brief Free its GPU resources. */
inline void shimmer_donut_unload(shimmer_donut_data& d) {
  d.cloud.unload();
  d.grass.unload();
}
