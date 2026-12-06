// Trait system: draws every visible entity's model, once, into whatever layer is current.
// The shader is picked from the entity's traits:
//   BLOOM            unlit, in e.bloom_color (it is a light)
//   THREE_POINT_LIT  the three-point lighting on the game context
//   neither          the model's own material
//   IS_HITBOX        also draws its world bounding box in red
// Reads: e.render.visible, e.model, e.bloom_color, the entity transform. Writes nothing.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_draw_base_models() needs from the game context. A context missing one of
/// these, or holding it as another type, fails to compile at the call.
template <typename T>
concept BaseModelsCtx =
    std::same_as<decltype(T::entities), EntityList> && // the entities to draw
    ThreePointLight::HasThreePoint<T>;                  // ctx.three_point, for THREE_POINT_LIT

/**
 * @brief Draw the base model of every visible entity. Call between layer_start() and the next
 *        layer, after ThreePointLight::begin_frame().
 */
inline void system_draw_base_models(BaseModelsCtx auto& ctx) {
  for (auto& e : ctx.entities) {

    if (!e.render.visible || !e.model.valid()) {
      continue;
    }

    DECLARE_TRAIT(THREE_POINT_LIT, "visual: drawn with the camera-relative key/fill/rim shader");
    DECLARE_TRAIT(BLOOM, "visual: has_bloom: its texture is a light source, drawn unlit in "
                         "bloom_color and bloomed (see bloom())");
    if (HAS_TRAIT(e, BLOOM))
      draw_model_colored(e.model.name, entity_transform(e),
                         e.bloom_color); // unlit: it IS the light
    else if (HAS_TRAIT(e, THREE_POINT_LIT))
      ThreePointLight::draw_model(ctx.three_point, e.model.model, entity_transform(e));
    else
      draw_model_normal(e.model.name, entity_transform(e));
    DECLARE_TRAIT(IS_HITBOX, "debug: draws its world bounding box in red");
    if (HAS_TRAIT(e, IS_HITBOX)) {
      DrawBoundingBox(compute_world_bbox(e), RED);
    }
  }
}
