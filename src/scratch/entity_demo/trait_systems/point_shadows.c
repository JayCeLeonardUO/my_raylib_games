// Trait system: point-light shadow capture. Every CASTS_SHADOW entity is drawn six more times
// from each POINT_LIGHT entity's position (the first MAX_POINT_LIGHTS of them), into the faces of
// that light's cube map. Each texel stores distance-to-light / ctx.point_lights.shadow_far
// (1.0 = nothing there). The deferred point-light passes and the fog sample the cubes.
//   POINT_LIGHT    selects the lights; each also takes its marker's color and visibility from
//                  ctx.point_lights
//   CASTS_SHADOW   selects what is drawn into the cubes (visible, with a model)
//   IS_BILLBOARD   never drawn into a cube
// Two calls, because the point lights' first-use set-up in the render section of update.c runs
// between them, as it did when all of this was one stretch of that section:
//   system_collect_point_shadows(ctx)   picks the lights and the casters, sets the lights' markers
//   system_capture_point_shadows(ctx)   draws the casters into the lights' cubes
// Reads: the entities' position, model and transform; ctx.point_lights settings and the GPU
// objects the set-up made (FBO, distance material).
// Writes: e.bloom_color, e.render.visible, e.flags.is_draggable and e.flags.is_highlightable of
// each light; ctx.point_lights.lights, shadow_casters, cubes, positions, count, shadow_drawn.
// The capture does nothing more than clear count and shadow_drawn while the cubes are
// unavailable or there is no light. The focus clamp, the debug material's uniforms and the cube
// preview sheet that follow a capture are not per-entity and stay in update.c.
//
// Unity-build style: included once, through trait_systems.c, inside namespace GameCtxAPI in
// main.cpp. It is C++ despite the extension and is not compiled on its own.

/// Everything system_collect_point_shadows() and system_capture_point_shadows() need from the game context. A context missing one
/// of these, or holding it as another type, fails to compile at the call.
template <typename T>
concept PointShadowsCtx =
    std::same_as<decltype(T::entities), EntityList> &&      // the lights and the shadow casters
    std::same_as<decltype(T::point_lights), PointLights>;   // settings, this frame's lights and casters, cubes, FBO, distance material

/**
 * @brief Collect this frame's POINT_LIGHT and CASTS_SHADOW entities into ctx.point_lights, and
 *        give each light its marker's color and visibility. Call first in the render section,
 *        before the point lights' first-use set-up.
 */
inline void system_collect_point_shadows(PointShadowsCtx auto& ctx) {
  DECLARE_TRAIT(
      POINT_LIGHT,
      "visual: a point light at this entity's position; shadow casters are redrawn from it");
  DECLARE_TRAIT(CASTS_SHADOW,
                "visual: draw flag: drawn again into the shadow pass, so it casts a shadow");
  ctx.point_lights.lights.clear();
  ctx.point_lights.shadow_casters.clear();
  for (auto& e : ctx.entities) {
    if (HAS_TRAIT(e, POINT_LIGHT)) {
      ctx.point_lights.lights.push_back(e.this_ref());
      e.bloom_color = ctx.point_lights.color;     // its marker sphere shows the light's color
      e.render.visible = ctx.point_lights.marker; // hidden = not drawn and not pickable; still lights
      e.flags.is_draggable = ctx.point_lights.marker;
      e.flags.is_highlightable = ctx.point_lights.marker;
    }
    if (HAS_TRAIT(e, CASTS_SHADOW) && !HAS_TRAIT(e, IS_BILLBOARD) && e.render.visible &&
        e.model.valid())
      ctx.point_lights.shadow_casters.push_back(e.this_ref());
  }
}

/**
 * @brief Fill one shadow cube per collected POINT_LIGHT entity with the collected CASTS_SHADOW
 *        entities. Call before any layer is started, after system_collect_point_shadows() and
 *        once the point lights' GPU objects exist.
 */
inline void system_capture_point_shadows(PointShadowsCtx auto& ctx) {
  static const float SHADOW_NEAR = 0.1f;

  ctx.point_lights.shadow_drawn = false;
  ctx.point_lights.count = 0;
  if (ctx.point_lights.shadow_ok && !ctx.point_lights.lights.empty()) {
    // standard cube-map face directions / ups, so a lookup is texture(cube, fragWorld - lightPos)
    static const Vector3 dirs[6] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                    {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    static const Vector3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1},
                                   {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

    SetShaderValue(ctx.point_lights.distMaterial.shader, ctx.point_lights.locFar, &ctx.point_lights.shadow_far, SHADER_UNIFORM_FLOAT);
    rlDrawRenderBatchActive();
    rlViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
    rlEnableDepthTest();
    rlDisableColorBlend();
    rlClearColor(255, 255, 255, 255); // 1.0 = nothing there
    rlSetMatrixProjection(MatrixPerspective(90.0 * DEG2RAD, 1.0, SHADOW_NEAR, ctx.point_lights.shadow_far));

    // the first MAX_POINT_LIGHTS lights each fill their own cube
    int light_n =
        (int)ctx.point_lights.lights.size() < MAX_POINT_LIGHTS ? (int)ctx.point_lights.lights.size() : MAX_POINT_LIGHTS;
    for (int li = 0; li < light_n; li++) {
      thing_ref light_ref = ctx.point_lights.lights[li];
      Vector3 lp = ctx.entities[light_ref].position;
      ctx.point_lights.positions[li] = lp;
      if (ctx.point_lights.cubes[li] == 0)
        ctx.point_lights.cubes[li] = make_shadow_cube();
      SetShaderValue(ctx.point_lights.distMaterial.shader, ctx.point_lights.locLightPos, &lp, SHADER_UNIFORM_VEC3);
      for (int i = 0; i < 6; i++) {
        rlFramebufferAttach(ctx.point_lights.shadowFbo, ctx.point_lights.cubes[li], RL_ATTACHMENT_COLOR_CHANNEL0,
                            RL_ATTACHMENT_CUBEMAP_POSITIVE_X + i, 0);
        rlEnableFramebuffer(ctx.point_lights.shadowFbo); // rlFramebufferAttach leaves framebuffer 0 bound
        rlClearScreenBuffers();
        rlSetMatrixModelview(MatrixLookAt(lp, Vector3Add(lp, dirs[i]), ups[i]));
        for (thing_ref ref : ctx.point_lights.shadow_casters) {
          if (ref == light_ref)
            continue; // the light sits at the eye
          auto& e = ctx.entities[ref];
          Matrix t = entity_transform(e);
          for (int m = 0; m < e.model.model.meshCount; m++)
            DrawMesh(e.model.model.meshes[m], ctx.point_lights.distMaterial, t);
        }
      }
    }

    rlEnableColorBlend();
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlClearColor(0, 0, 0, 0);
    ctx.point_lights.shadow_drawn = true;
    ctx.point_lights.count = light_n;
  }
}
