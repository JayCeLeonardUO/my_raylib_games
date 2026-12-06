// Trait system: draws every IS_ANIMATION entity as a screen-space frame sequence, centred on the
// entity's position on screen. It draws in 2D, straight onto the finished frame: update() calls it
// after RenderAPI::rasterize() and the screen-space passes.
//   IS_ANIMATION   selects the entity (one with animation_id < 0 is skipped)
//   IS_LOOPING     the frame sequence wraps instead of holding the last frame
// Reads: e.animation_id, e.animation_start_time, e.animation_speed, e.position, e.scale, the
// frames in AnimationRegistry (src/mylibs/animation_registry.hpp), and ctx.camera, which puts the
// entity on screen. Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_animations() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept AnimationsCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to draw
    std::same_as<decltype(T::camera), Camera3D>;       // projects e.position to the screen

/**
 * @brief Draw the current frame of every IS_ANIMATION entity. Call in 2D, after
 *        RenderAPI::rasterize().
 */
inline void system_draw_animations(AnimationsCtx auto& ctx) {
  for (auto& e : ctx.entities) {
    DECLARE_TRAIT(IS_ANIMATION,
                  "visual: draws animation_id as a screen-space frame sequence; no model");
    if (!HAS_TRAIT(e, IS_ANIMATION) || e.animation_id < 0)
      continue;
    float elapsed = ((float)GetTime() - e.animation_start_time) * e.animation_speed;

    DECLARE_TRAIT(IS_LOOPING,
                  "the IS_ANIMATION frame sequence wraps instead of holding the last frame");
    bool looping = HAS_TRAIT(e, IS_LOOPING);

    Texture2D* tex = AnimationRegistry::get_frame(e.animation_id, elapsed, looping);
    if (!tex)
      continue;
    Vector2 screen = GetWorldToScreen(e.position, ctx.camera);
    float draw_size = e.scale * 64.0f; // scale factor to screen pixels
    Rectangle src = {0, 0, (float)tex->width, (float)tex->height};
    Rectangle dst = {screen.x - draw_size * 0.5f, screen.y - draw_size * 0.5f, draw_size,
                     draw_size};
    DrawTexturePro(*tex, src, dst, {0, 0}, 0.0f, WHITE);
  }
}
