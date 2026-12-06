// Trait system: draws every visible BLOOM entity again, in e.bloom_color, into whatever layer is
// current. update() makes that the Bloom layer: whatever lands there glows, it is not composited
// as color (the copy system_draw_base_models() drew is what stays on screen).
//   BLOOM          selects the entity
//   IS_BILLBOARD   drawn as a camera-facing billboard instead of its mesh
// Reads: e.render.visible, e.model, e.bloom_color, e.position, e.scale, the entity transform, and
// ctx.camera for the billboards. Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_bloom_sources() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept BloomSourcesCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to draw
    std::same_as<decltype(T::camera), Camera3D>;       // what an IS_BILLBOARD source faces

/**
 * @brief Draw every visible BLOOM entity in its bloom color. Call after
 *        the Bloom layer has been started.
 */
inline void system_draw_bloom_sources(BloomSourcesCtx auto& ctx) {
  for (auto& e : ctx.entities) {
    if (!HAS_TRAIT(e, BLOOM) || !e.render.visible || !e.model.valid())
      continue;
    if (HAS_TRAIT(e, IS_BILLBOARD))
      draw_model_billboard(e.model.name, e.position, e.scale, e.bloom_color, ctx.camera);
    else
      draw_model_colored(e.model.name, entity_transform(e), e.bloom_color);
  }
}
