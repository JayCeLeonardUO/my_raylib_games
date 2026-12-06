// The ground platform for entity_demo: one flat slab lit by the three-point shader, with a
// procedural noise normal map so the key/fill/rim colors read across the surface. Everything it
// is, in one file: the data struct, its size constants, the set-up and the lit draw.
//
// It is not an entity: there is one, it lives in State as ctx.ground. It reacts to one other thing
// on the game context, which the GroundCtx concept below names and the compiler checks:
//   ctx.three_point  the lighting it is drawn with   (non_entitys/three_point_lighting.c)
//
// Reads: ctx.ground, ctx.three_point. Writes: only its own struct, in ground_init/ground_unload.
// The G-buffer pass and the point-light debug overlay (update.c) draw the same slab again with
// their own shaders; they read ctx.ground.model and the GROUND_* constants directly.
//
//   ground_init(ctx.ground)     once, after the window exists
//   ground_draw(ctx)            in a 3D layer, after ThreePointLight::begin_frame()
//   ground_unload(ctx.ground)
//
// Unity-build style: included once, through non_entitys.c, at file scope in main.cpp, after
// three_point_lighting.c. It is C++ despite the extension and is not compiled on its own.

/// The ground slab and the normal map it owns. Data only.
struct ground_data {
  Model model = {0};
  Texture2D normal_map = {0};
};

/// Everything ground_draw() needs from the game context. A context missing one of these, or
/// holding it as another type, fails to compile at the call.
template <typename T>
concept GroundCtx =
    std::same_as<decltype(T::ground), ground_data> && // the slab to draw
    ThreePointLight::HasThreePoint<T>;                // ctx.three_point, the lighting it is drawn with

inline constexpr float GROUND_SIZE = 60.0f;
inline constexpr float GROUND_THICKNESS = 0.4f;
inline constexpr float GROUND_TOP_Y = -0.1f; // same height the old tiles sat at

/** @brief Build the slab and its normal map. Call once, after the window exists. */
inline void ground_init(ground_data& d) { // TODO: move things like this into procedural_assets.c
  Mesh slab = GenMeshCube(GROUND_SIZE, GROUND_THICKNESS, GROUND_SIZE);
  GenMeshTangents(&slab); // the normal map needs a tangent frame
  d.model = LoadModelFromMesh(slab);
  d.normal_map = NormalMapUtils::make_noise_normal_map(1024, 0.9f);
  d.model.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = Color{76, 78, 86, 255};
  d.model.materials[0].maps[MATERIAL_MAP_NORMAL].texture = d.normal_map;
}

/** @brief Free the slab and its normal map. */
inline void ground_unload(ground_data& d) {
  d.model.materials[0].maps[MATERIAL_MAP_NORMAL].texture = Texture2D{0}; // owned below
  UnloadTexture(d.normal_map);
  UnloadModel(d.model);
}

/**
 * @brief Draw the slab with the three-point lighting, into whatever layer is current. Call after
 *        ThreePointLight::begin_frame().
 */
inline void ground_draw(const GroundCtx auto& ctx) {
  ThreePointLight::draw_model(ctx.three_point, ctx.ground.model,
                              MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0));
}
