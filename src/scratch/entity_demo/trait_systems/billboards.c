// Trait system: draws every IS_BILLBOARD entity as a camera-facing billboard, untinted, into
// whatever layer is current. update() makes that the UI_World layer.
//   IS_BILLBOARD   selects the entity
// Reads: e.model.name, e.position, e.scale, and ctx.camera, which the billboards face.
// Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_billboards() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept BillboardsCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to draw
    std::same_as<decltype(T::camera), Camera3D>;       // what the billboards face

/**
 * @brief Draw every IS_BILLBOARD entity as a billboard. Call after
 *        the UI_World layer has been started.
 */
inline void system_draw_billboards(BillboardsCtx auto& ctx) {
  for (auto& e : ctx.entities) {
    DECLARE_TRAIT(IS_BILLBOARD, "visual: drawn as a camera-facing billboard in the UI_World layer");
    if (HAS_TRAIT(e, IS_BILLBOARD)) {
      draw_model_billboard(e.model.name, e.position, e.scale, WHITE, ctx.camera);
    }
  }
}
