// Trait system: draws every IS_TEXT entity's log_text as a screen-space label at the entity's
// position on screen. It draws in 2D, straight onto the finished frame: update() calls it after
// RenderAPI::rasterize() and the screen-space passes. spawn_label() (main.cpp) makes the labels.
//   IS_TEXT   selects the entity
// Reads: e.log_text, e.position, e.life_time, ctx.camera, which puts the entity on screen, and
// ctx.log_layout.fade_time_sec. Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_text_labels() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept TextLabelsCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to draw
    std::same_as<decltype(T::camera), Camera3D> &&     // projects e.position to the screen
    std::same_as<decltype(T::log_layout.fade_time_sec), float>; // a label's fade, from life_time

/**
 * @brief Draw the label of every IS_TEXT entity. Call in 2D, after RenderAPI::rasterize().
 */
inline void system_draw_text_labels(TextLabelsCtx auto& ctx) {
  for (auto& e : ctx.entities) {
    DECLARE_TRAIT(IS_TEXT, "visual: fading screen-space label from log_text (spawn_label)");
    if (!HAS_TRAIT(e, IS_TEXT))
      continue;
    Vector2 screen = GetWorldToScreen(e.position, ctx.camera);
    float alpha = Clamp(e.life_time / ctx.log_layout.fade_time_sec, 0.0f, 1.0f);
    DrawText(e.log_text.data(), (int)screen.x, (int)screen.y, 20, RED);
  }
}
