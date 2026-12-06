// The frame for entity_demo: update() runs once per frame and does everything the engine does
// with the entities, in order: sweep expired ones, input, movement, hitboxes, the game logic
// (game_update() in game.c), then all of the rendering.
//
// Unity-build style: main.cpp #includes this file inside namespace GameCtxAPI, below game.c and
// the level functions, so it sees ctx, Entity, the trait macros and everything defined above the
// include. It is C++ despite the extension and is not compiled on its own.

/**
 * @brief Main per-frame update: sweeps expired entities, performs mouse ray picking,
 *        handles dragging, updates positions, ticks traits, detects collisions,
 *        processes cross-slash on mouse release, and renders all entities.
 */
inline void update() {
  ctx.frame_buffer.advance();
  auto& frame = ctx.frame_buffer.current();
  const auto& last = ctx.frame_buffer.previous();

  //
  // sweep expired entities
  //

  {
    float dt = GetFrameTime();
    std::vector<thing_ref> expired;
    for (auto& e : ctx.entities) {
      e.life_time -= dt;
      if (e.life_time <= 0.0f)
        expired.push_back(e.this_ref());
    }
    for (auto& r : expired) {
      if (r == ctx.selected)
        ctx.selected = thing_ref::get_nil_ref();
      ctx.entities.remove(r);
    }
  }

  //
  //  mouse ray collision
  //

  frame.mouse = GetMousePosition();
  frame.mouse_ray = GetScreenToWorldRay(frame.mouse, ctx.camera);
  for (auto& e : ctx.entities) {
    if (!e.render.visible || !e.model.valid())
      continue;
    BoundingBox wb = compute_world_bbox(e);
    RayCollision col = GetRayCollisionBox(frame.mouse_ray, wb);
    if (col.hit)
      frame.under_mouse.push_back({e.this_ref(), col.distance});
  }
  std::sort(
      frame.under_mouse.begin(), frame.under_mouse.end(),
      [](const FrameCtx::RayHit& a, const FrameCtx::RayHit& b) { return a.distance < b.distance; });

  if (!ImGui::GetIO().WantCaptureMouse) {
    for (auto& hit : frame.under_mouse) {
      auto& e = ctx.entities[hit.ref];
      if (e.flags.is_highlightable) {
        frame.hovered.push_back(hit.ref);
        break;
      }
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !frame.hovered.empty())
      ctx.selected = frame.hovered.front();
  }

  //
  // entity dragging logic
  //

  if (!ImGui::GetIO().WantCaptureMouse && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
    for (auto& ref : last.dragging) {
      auto& e = ctx.entities[ref];
      if (e)
        frame.dragging.insert(ref);
    }
    for (auto& hit : frame.under_mouse) {
      auto& e = ctx.entities[hit.ref];
      if (e && e.flags.is_draggable && !frame.dragging.count(hit.ref))
        frame.dragging.insert(hit.ref);
    }
  }

  //
  //  entity position update
  //

  for (auto& e : ctx.entities) {
    if (frame.dragging.count(e.this_ref())) {
      // slide on the horizontal plane at the entity's own height. Skip when the mouse ray does
      // not reach that plane in front of the camera (ray going the other way, or nearly level
      // with it): otherwise a floating entity such as the point light jumps to the camera or far
      // away.
      if (fabsf(frame.mouse_ray.direction.y) > 0.02f) {
        float t = (e.position.y - frame.mouse_ray.position.y) / frame.mouse_ray.direction.y;
        if (t > 0.0f && t < 200.0f) {
          Vector3 point =
              Vector3Add(frame.mouse_ray.position, Vector3Scale(frame.mouse_ray.direction, t));
          entity_update_position(e.this_ref(), {point.x, e.position.y, point.z});
        }
      }
    } else if (e.spawner != thing_ref::get_nil_ref()) {
      auto& parent = ctx.entities[e.spawner];
      if (parent) {
        e.position = Vector3Add(parent.position, e.parent_offset);
        e.rotation = parent.rotation;
      }
    }
    // velocity update with friction
    if (!is_unset(e.velocity)) {
      float dt = GetFrameTime();
      e.position = Vector3Add(e.position, Vector3Scale(e.velocity, dt));
      constexpr float friction = 3.0f;
      float decay = expf(-friction * dt);
      e.velocity = Vector3Scale(e.velocity, decay);
      if (Vector3Length(e.velocity) < 0.05f)
        e.velocity = make_unset<Vector3>();
    }
  }

  //
  //   traits update
  // NOTE: Im pretty sure that I decited against entity wise uptdates and that If I removed this
  // nothing would change

  TraitAPI::tick_all(ctx.entities);

  //
  // entity collision update
  //

  {
    std::vector<thing_ref> collidables;
    for (auto& e : ctx.entities) {
      if (e.flags.is_collidable)
        collidables.push_back(e.this_ref());
    }

    for (size_t i = 0; i < collidables.size(); i++) {
      auto& a = ctx.entities[collidables[i]];
      if (!a)
        continue;
      for (size_t j = i + 1; j < collidables.size(); j++) {
        auto& b = ctx.entities[collidables[j]];
        if (!b)
          continue;
        if (!collides(a, b))
          continue;
        // I have both directions of the collision pair
        // becuase I dont handle symmetric collisions
        frame.collision_pairs.insert({a.this_ref(), b.this_ref()});
        frame.collision_pairs.insert({b.this_ref(), a.this_ref()});
      }
    }
    for (auto& pair : frame.collision_pairs) {
      if (last.collision_pairs.count(pair))
        continue;
      auto& a = ctx.entities[pair.first];
      auto& b = ctx.entities[pair.second];
      if (a && b)
        handle_pair(a, b);
    }
  }

  //
  // mouse up logic
  //

  if (!ImGui::GetIO().WantCaptureMouse && IsMouseButtonReleased(MOUSE_BUTTON_LEFT) &&
      !last.dragging.empty()) {
    for (auto& hit : frame.under_mouse) {
      auto& target = ctx.entities[hit.ref];
      if (!target || !HAS_TRAIT(target, WSAD))
        continue;

      TraceLog(LOG_INFO, "cross slash on: %s", target.model.name);
      spawn_label(TextFormat("cross slash at (%.1f, %.1f, %.1f)", target.position.x,
                             target.position.y, target.position.z),
                  target.this_ref());

      thing_ref spawner_ref = target.this_ref();
      struct {
        float dx, dz;
        const char* name;
      } dirs[] = {
          {0, 1, "north slash hitbox"},      {0, -1, "south slash hitbox"},
          {1, 0, "east slash hitbox"},       {-1, 0, "west slash hitbox"},
          {-2, 0, "west west slash hitbox"},
      };

      for (auto& d : dirs) {
        thing_ref ref = spawn({
            .model_name = target.model.name,
            .pos = {target.position.x + d.dx, target.position.y, target.position.z + d.dz},
            .life_time = 1.0f,
            .spawner = spawner_ref,
            .debug_name = d.name,
            .push_distance = 1.0f,
        });
        auto& ent = ctx.entities[ref];
        ADD_TRAIT(ent, CROSS_SLASH_HITBOX);
        ADD_TRAIT(ent, IS_HITBOX);
      }
      break;
    }
  }

  //
  // click to spawn 2d animation
  //

  if (!ImGui::GetIO().WantCaptureMouse && IsMouseButtonReleased(MOUSE_BUTTON_LEFT) &&
      ctx.click_2d_animation >= 0) {
    // raycast to y=0 ground plane
    if (frame.mouse_ray.direction.y !=
        0) { // TODO: I have code quality conernes here. Im pretty sure if I thought about it that
             // the order of checks is is causing undessary checks
      float t = -frame.mouse_ray.position.y / frame.mouse_ray.direction.y;
      if (t > 0) {
        Vector3 hit =
            Vector3Add(frame.mouse_ray.position, Vector3Scale(frame.mouse_ray.direction, t));
        auto ref = spawn({.model_name = NO_MODEL_NAME,
                          .pos = hit,
                          .scale = ctx.click_anim_scale,
                          .debug_name = "click_anim"});
        if (ref.kind !=
            ilist_kind::nil) { // the fact there is a explicit nil check here. is a bad omen
          auto& ent = ctx.entities[ref];
          ent.animation_id = ctx.click_2d_animation;
          ent.animation_speed = ctx.click_anim_speed;
          const auto* def = AnimationRegistry::get(ctx.click_2d_animation);
          if (def)
            ent.life_time =
                (def->frame_duration / ctx.click_anim_speed) * (float)def->frames.size();
          ADD_TRAIT(ent, IS_ANIMATION);
        }
      }
    }
  }

  //
  // seed deck sweep -- while the deck head is populated, walk the ring until
  // it comes back around to the head (members never point at nil)
  //

  if (auto& head = ctx.entities[ctx.group_heads[group_seed_deck]]) {
    thing_ref head_ref = head.this_ref();
    for (thing_ref cur = head.groups[group_seed_deck].next; cur != head_ref;) {
      auto& s = ctx.entities[cur];
      if (!s)
        break;
      // per-member turn logic goes here. Lua owns seed position -- do not write it
      cur = s.groups[group_seed_deck].next;
    }
  }

  //
  // game logic (game.c)
  //

  game_update();

  //
  //  render
  //

  //
  // point-light shadow capture: every CASTS_SHADOW entity is drawn six more times from the first
  // POINT_LIGHT entity's position, into the faces of one cube map. Each texel stores
  // distance-to-light / ctx.point_lights.shadow_far (1.0 = nothing there). Nothing samples the cube for shading
  // yet; the preview sheet below is only there to show that it was filled.
  //

  DECLARE_TRAIT(
      POINT_LIGHT,
      "visual: a point light at this entity's position; shadow casters are redrawn from it");
  DECLARE_TRAIT(CASTS_SHADOW,
                "visual: draw flag: drawn again into the shadow pass, so it casts a shadow");
  std::vector<thing_ref> point_lights;
  std::vector<thing_ref> shadow_casters;
  for (auto& e : ctx.entities) {
    if (HAS_TRAIT(e, POINT_LIGHT)) {
      point_lights.push_back(e.this_ref());
      e.bloom_color = ctx.point_lights.color;     // its marker sphere shows the light's color
      e.render.visible = ctx.point_lights.marker; // hidden = not drawn and not pickable; still lights
      e.flags.is_draggable = ctx.point_lights.marker;
      e.flags.is_highlightable = ctx.point_lights.marker;
    }
    if (HAS_TRAIT(e, CASTS_SHADOW) && !HAS_TRAIT(e, IS_BILLBOARD) && e.render.visible &&
        e.model.valid())
      shadow_casters.push_back(e.this_ref());
  }

  static const float SHADOW_NEAR = 0.1f;
  static unsigned int shadowFbo = 0, shadowDepth = 0;
  auto make_shadow_cube = []() { // raylib refuses an *empty* float cube map, so hand it zeros
    std::vector<float> zeros((size_t)6 * SHADOW_SIZE * SHADOW_SIZE, 0.0f);
    return rlLoadTextureCubemap(zeros.data(), SHADOW_SIZE, PIXELFORMAT_UNCOMPRESSED_R32, 1);
  };
  static Material distMaterial = {0};
  static Material litDebugMaterial = {0}; // debug overlay: red where the point light reaches
  static int locDbgLightPos = -1, locDbgFar = -1, locDbgBias = -1, locDbgRadius = -1,
             locDbgTint = -1;
  static Shader previewShader = {0};
  // deferred passes: locations shared by the shading shader and the debug tint shader (-1 = unused)
  struct DeferredLocs {
    int cube, camPos, camForward, camRight, camUp, tanHalfFov, zNear, zFar, lightPos, farPlane,
        bias, radius;
    int gDepth, gNormal, gAlbedo, tint, lightColor, intensity, specStrength, specPower;
  };
  static Shader deferredShader = {0}; // debug tint from the camera depth, one full-screen pass
  static Shader shadeShader = {0};    // point-light shading from the camera depth + G-buffer
  static DeferredLocs locDef = {}, locShade = {};
  // G-buffer: ground + entities drawn once with two color outputs (world normal with the normal
  // map applied, surface color) and a depth texture that says which screen pixels belong to them
  static RenderTexture2D gbuffer = {0};
  static Shader gbufferShader = {0};
  static int locGbufUseNM = -1;
  static Texture2D white1x1 = {0};
  static int locLightPos = -1, locFar = -1, locCube = -1, locScale = -1;
  static bool shadow_tried = false;
  if (!shadow_tried) { // first use: cube map, FBO, distance material, preview sheet
    shadow_tried = true;
    unsigned int shadowCube = ctx.point_lights.cubes[0] = make_shadow_cube();
    shadowFbo = rlLoadFramebuffer();
    shadowDepth = rlLoadTextureDepth(SHADOW_SIZE, SHADOW_SIZE, true); // renderbuffer: z-test only
    rlEnableFramebuffer(shadowFbo);
    rlFramebufferAttach(shadowFbo, shadowCube, RL_ATTACHMENT_COLOR_CHANNEL0,
                        RL_ATTACHMENT_CUBEMAP_POSITIVE_X, 0);
    rlFramebufferAttach(shadowFbo, shadowDepth, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_RENDERBUFFER, 0);
    bool fbo_ok = shadowCube != 0 && rlFramebufferComplete(shadowFbo);
    rlDisableFramebuffer();

    Shader dist = ShaderPortable::load_memory(SHADOW_DIST_VS, SHADOW_DIST_FS);
    distMaterial = LoadMaterialDefault();
    distMaterial.shader = dist;
    locLightPos = GetShaderLocation(dist, "lightPos");
    locFar = GetShaderLocation(dist, "farPlane");

    // debug overlay: redrawn over the normal draw; keeps only the fragments the light reaches
    // (in range, facing the light, and not behind a shadow caster in the cube) and paints them red
    Shader lit_dbg = ShaderPortable::load_memory(POINT_LIGHT_DEBUG_VS, POINT_LIGHT_DEBUG_FS);
    litDebugMaterial = LoadMaterialDefault();
    litDebugMaterial.shader = lit_dbg;
    // DrawMesh binds maps[MATERIAL_MAP_CUBEMAP] as a cube map and points this sampler at it
    lit_dbg.locs[SHADER_LOC_MAP_CUBEMAP] = GetShaderLocation(lit_dbg, "shadowCube");
    locDbgLightPos = GetShaderLocation(lit_dbg, "lightPos");
    locDbgFar = GetShaderLocation(lit_dbg, "farPlane");
    locDbgBias = GetShaderLocation(lit_dbg, "bias");
    locDbgRadius = GetShaderLocation(lit_dbg, "radius");
    locDbgTint = GetShaderLocation(lit_dbg, "tint");

    auto deferred_locs = [](const Shader& sh) {
      auto L = [&](const char* n) { return GetShaderLocation(sh, n); };
      return DeferredLocs{L("shadowCube"), L("camPos"),     L("camForward"),   L("camRight"),
                          L("camUp"),      L("tanHalfFov"), L("zNear"),        L("zFar"),
                          L("lightPos"),   L("farPlane"),   L("bias"),         L("radius"),
                          L("gDepth"),     L("gNormal"),    L("gAlbedo"),      L("tint"),
                          L("lightColor"), L("intensity"),  L("specStrength"), L("specPower")};
    };
    deferredShader = ShaderPortable::load_memory(nullptr, POINT_LIGHT_DEFERRED_FS);
    locDef = deferred_locs(deferredShader);
    shadeShader = ShaderPortable::load_memory(nullptr, POINT_LIGHT_SHADE_FS);
    locShade = deferred_locs(shadeShader);

    bool fog_ok = vfog_init(ctx.v_fog); // non_entitys/vfog.c

    int gw = GetScreenWidth(), gh = GetScreenHeight();
    gbuffer = RenderAPI::load_render_texture_depth_tex(gw, gh); // color 0 (normal) + depth texture
    unsigned int albedo_id = rlLoadTexture(nullptr, gw, gh, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    rlFramebufferAttach(gbuffer.id, albedo_id, RL_ATTACHMENT_COLOR_CHANNEL1,
                        RL_ATTACHMENT_TEXTURE2D, 0);
    rlEnableFramebuffer(gbuffer.id);
    rlActiveDrawBuffers(2); // stored with the framebuffer
    bool gbuffer_ok = rlFramebufferComplete(gbuffer.id);
    rlDisableFramebuffer();
    ctx.point_lights.gbuffer_normal_tex = gbuffer.texture;
    ctx.point_lights.gbuffer_albedo_tex = {albedo_id, gw, gh, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    gbufferShader = ShaderPortable::load_memory(GBUFFER_VS, GBUFFER_FS);
    locGbufUseNM = GetShaderLocation(gbufferShader, "useNormalMap");

    // preview: the whole 3x2 sheet is read through one samplerCube
    previewShader = ShaderPortable::load_memory(nullptr, SHADOW_PREVIEW_FS);
    locCube = GetShaderLocation(previewShader, "shadowCube");
    locScale = GetShaderLocation(previewShader, "scale");
    Image white = GenImageColor(1, 1, WHITE);
    white1x1 = LoadTextureFromImage(white); // only there to give the preview quad 0..1 UVs
    UnloadImage(white);
    ctx.point_lights.shadow_preview = LoadRenderTexture(SHADOW_PREVIEW_TILE * 3, SHADOW_PREVIEW_TILE * 2);

    ctx.point_lights.shadow_ok =
        fbo_ok && dist.id != rlGetShaderIdDefault() && previewShader.id != rlGetShaderIdDefault() &&
        lit_dbg.id != rlGetShaderIdDefault() && deferredShader.id != rlGetShaderIdDefault() &&
        shadeShader.id != rlGetShaderIdDefault() && gbufferShader.id != rlGetShaderIdDefault() &&
        gbuffer_ok && fog_ok;
    if (!ctx.point_lights.shadow_ok)
      TraceLog(LOG_WARNING, "SHADOW: point-light shadow cube unavailable (fbo %d)", (int)fbo_ok);
  }

  ctx.point_lights.shadow_drawn = false;
  ctx.point_lights.count = 0;
  if (ctx.point_lights.shadow_ok && !point_lights.empty()) {
    // standard cube-map face directions / ups, so a lookup is texture(cube, fragWorld - lightPos)
    static const Vector3 dirs[6] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                    {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    static const Vector3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1},
                                   {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

    SetShaderValue(distMaterial.shader, locFar, &ctx.point_lights.shadow_far, SHADER_UNIFORM_FLOAT);
    rlDrawRenderBatchActive();
    rlViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
    rlEnableDepthTest();
    rlDisableColorBlend();
    rlClearColor(255, 255, 255, 255); // 1.0 = nothing there
    rlSetMatrixProjection(MatrixPerspective(90.0 * DEG2RAD, 1.0, SHADOW_NEAR, ctx.point_lights.shadow_far));

    // the first MAX_POINT_LIGHTS lights each fill their own cube
    int light_n =
        (int)point_lights.size() < MAX_POINT_LIGHTS ? (int)point_lights.size() : MAX_POINT_LIGHTS;
    for (int li = 0; li < light_n; li++) {
      thing_ref light_ref = point_lights[li];
      Vector3 lp = ctx.entities[light_ref].position;
      ctx.point_lights.positions[li] = lp;
      if (ctx.point_lights.cubes[li] == 0)
        ctx.point_lights.cubes[li] = make_shadow_cube();
      SetShaderValue(distMaterial.shader, locLightPos, &lp, SHADER_UNIFORM_VEC3);
      for (int i = 0; i < 6; i++) {
        rlFramebufferAttach(shadowFbo, ctx.point_lights.cubes[li], RL_ATTACHMENT_COLOR_CHANNEL0,
                            RL_ATTACHMENT_CUBEMAP_POSITIVE_X + i, 0);
        rlEnableFramebuffer(shadowFbo); // rlFramebufferAttach leaves framebuffer 0 bound
        rlClearScreenBuffers();
        rlSetMatrixModelview(MatrixLookAt(lp, Vector3Add(lp, dirs[i]), ups[i]));
        for (thing_ref ref : shadow_casters) {
          if (ref == light_ref)
            continue; // the light sits at the eye
          auto& e = ctx.entities[ref];
          Matrix t = entity_transform(e);
          for (int m = 0; m < e.model.model.meshCount; m++)
            DrawMesh(e.model.model.meshes[m], distMaterial, t);
        }
      }
    }

    rlEnableColorBlend();
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlClearColor(0, 0, 0, 0);
    ctx.point_lights.shadow_drawn = true;
    ctx.point_lights.count = light_n;
    if (ctx.point_lights.focus >= light_n)
      ctx.point_lights.focus = light_n - 1;
    if (ctx.point_lights.focus < 0)
      ctx.point_lights.focus = 0;
    unsigned int shadowCube =
        ctx.point_lights.cubes[ctx.point_lights.focus]; // the preview and the debug tint show this one

    litDebugMaterial.maps[MATERIAL_MAP_CUBEMAP].texture.id = shadowCube;
    SetShaderValue(litDebugMaterial.shader, locDbgLightPos,
                   &ctx.point_lights.positions[ctx.point_lights.focus], SHADER_UNIFORM_VEC3);
    SetShaderValue(litDebugMaterial.shader, locDbgFar, &ctx.point_lights.shadow_far, SHADER_UNIFORM_FLOAT);
    SetShaderValue(litDebugMaterial.shader, locDbgBias, &ctx.point_lights.debug_bias,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(litDebugMaterial.shader, locDbgRadius, &ctx.point_lights.radius,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(litDebugMaterial.shader, locDbgTint, &ctx.point_lights.tint, SHADER_UNIFORM_FLOAT);

    // preview sheet for the ImGui panel
    float scale = ctx.point_lights.shadow_far / ctx.point_lights.shadow_preview_range;
    int unit = 1;
    BeginTextureMode(ctx.point_lights.shadow_preview);
    ClearBackground(BLACK);
    BeginShaderMode(previewShader);
    SetShaderValue(previewShader, locScale, &scale, SHADER_UNIFORM_FLOAT);
    SetShaderValue(previewShader, locCube, &unit, SHADER_UNIFORM_INT);
    rlActiveTextureSlot(1);
    rlEnableTextureCubemap(shadowCube); // SetShaderValueTexture only binds 2D textures
    rlActiveTextureSlot(0);
    DrawTexturePro(
        white1x1, {0, 0, 1, 1},
        {0, 0, (float)ctx.point_lights.shadow_preview.texture.width, (float)ctx.point_lights.shadow_preview.texture.height}, {0, 0},
        0.0f, WHITE);
    EndShaderMode(); // flushes the quad while the cube is still bound to unit 1
    rlActiveTextureSlot(1);
    rlDisableTextureCubemap();
    rlActiveTextureSlot(0);
    // one bordered, labelled tile per cube face
    static const char* face_names[6] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
    for (int i = 0; i < 6; i++) {
      int tx = (i % 3) * SHADOW_PREVIEW_TILE, ty = (i / 3) * SHADOW_PREVIEW_TILE;
      DrawRectangleLinesEx(
          {(float)tx, (float)ty, (float)SHADOW_PREVIEW_TILE, (float)SHADOW_PREVIEW_TILE}, 2.0f,
          ORANGE);
      DrawText(face_names[i], tx + 7, ty + 6, 20, ORANGE);
    }
    EndTextureMode();
  }

  // G-buffer for the deferred point-light passes. Everything the light may shade is drawn once
  // with its own material (so textures and normal maps bind) and the G-buffer shader swapped in.
  // Not in it, so never point-lit: particles, BLOOM entities (they are lights), billboards.
  ctx.point_lights.gbuffer_drawn = false;
  bool want_tint = ctx.point_lights.debug && ctx.point_lights.shadow_drawn && ctx.point_lights.tint > 0.0f;
  bool want_shade = ctx.point_lights.shading && ctx.point_lights.shadow_drawn && ctx.point_lights.intensity > 0.0f;
  if (want_shade || (want_tint && ctx.point_lights.deferred)) {
    auto draw_gbuffer = [&](const Model& model, Matrix t) {
      for (int m = 0; m < model.meshCount; m++) {
        Material mat = model.materials[model.meshMaterial[m]];
        mat.shader = gbufferShader;
        int use_nm = mat.maps[MATERIAL_MAP_NORMAL].texture.id > 0 ? 1 : 0;
        SetShaderValue(gbufferShader, locGbufUseNM, &use_nm, SHADER_UNIFORM_INT);
        DrawMesh(model.meshes[m], mat, t);
      }
    };
    BeginTextureMode(gbuffer);
    ClearBackground(BLANK);
    rlDisableColorBlend(); // both targets are written as-is
    BeginMode3D(ctx.camera);
    draw_gbuffer(ground, MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0));
    for (auto& e : ctx.entities) {
      if (!e.render.visible || !e.model.valid() || HAS_TRAIT(e, BLOOM) ||
          HAS_TRAIT(e, IS_BILLBOARD))
        continue;
      draw_gbuffer(e.model.model, entity_transform(e));
    }
    EndMode3D();
    rlEnableColorBlend();
    EndTextureMode();
    ctx.point_lights.gbuffer_drawn = true;
  }

  // splat cloud, step 1: the compute shader fills the splat buffer (no-op while disabled).
  // In pixelated mode it also renders the cloud to its low-resolution target here.
  cloud.compute(GetFrameTime(), ctx.camera);
  grass.compute(GetFrameTime(), ctx.camera);

  RenderAPI::layer_start(RenderLayer::Background, ctx.camera);
  ThreePointLight::begin_frame(ctx.three_point, ctx.camera);
  ThreePointLight::draw_model(ctx.three_point, ground,
                              MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0));
  // debug: the ground again with the point-light shader (see the entity overlay below). The
  // patches the shadow casters hide from the light stay untinted, which is what shows the shadows.
  bool lit_debug = want_tint && !ctx.point_lights.deferred;     // forward: redraw the meshes
  bool deferred_debug = want_tint && ctx.point_lights.deferred; // deferred: one pass after rasterize()
  if (lit_debug) {
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD,
                              RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    for (int m = 0; m < ground.meshCount; m++)
      DrawMesh(ground.meshes[m], litDebugMaterial,
               MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0));
    EndBlendMode();
  }

  RenderAPI::layer_start(RenderLayer::Highlight, ctx.camera);
  if (auto& h = ctx.entities[get_hovered()]) {
    if (h.render.visible && h.model.valid()) {
      draw_model_colored(h.model.name, entity_transform(h, h.scale * 1.1f), ctx.highlight_color);
    }
  }

  // Rendering entity models

  RenderAPI::layer_start(RenderLayer::Entities, ctx.camera);
  ThreePointLight::begin_frame(ctx.three_point, ctx.camera);
  ctx.particles.update(GetFrameTime());
  ctx.particles.draw(ctx);
  sun_draw_marker(ctx); // non_entitys/sun.c
  grass.draw();
  cloud.draw(); // splat cloud, step 2: instanced spheres, or the pixelated image of them
  system_draw_base_models(ctx); // trait_systems/base_models.c

  // debug: the entities again with the point-light shader. It passes the depth test at equal
  // depth, keeps only the fragments the light reaches and blends red over the regular color.
  // The blend leaves the layer's alpha alone, so a faint tint does not turn the entity see-through.
  if (lit_debug) {
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD,
                              RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    for (auto& e : ctx.entities) {
      if (!e.render.visible || !e.model.valid() || HAS_TRAIT(e, POINT_LIGHT))
        continue;
      Matrix t = entity_transform(e);
      for (int m = 0; m < e.model.model.meshCount; m++)
        DrawMesh(e.model.model.meshes[m], litDebugMaterial, t);
    }
    EndBlendMode();
  }

  // bloom sources: whatever lands in this layer glows (it is not composited as color; the BLOOM
  // entities above and the Highlight copy are what stay on screen)
  RenderAPI::layer_start(RenderLayer::Bloom, ctx.camera);
  for (auto& e : ctx.entities) {
    if (!HAS_TRAIT(e, BLOOM) || !e.render.visible || !e.model.valid())
      continue;
    if (HAS_TRAIT(e, IS_BILLBOARD))
      draw_model_billboard(e.model.name, e.position, e.scale, e.bloom_color);
    else
      draw_model_colored(e.model.name, entity_transform(e), e.bloom_color);
  }
  if (auto& h =
          ctx.entities[get_hovered()]) { // demo: the hovered item glows in the highlight color
    if (h.render.visible && h.model.valid())
      draw_model_colored(h.model.name, entity_transform(h, h.scale * 1.1f), ctx.highlight_color);
  }

  RenderAPI::layer_start(RenderLayer::Focus, ctx.camera);
  if (auto& sel = ctx.entities[ctx.selected]) {
    if (sel.render.visible && sel.model.valid())
      draw_model_colored(sel.model.name, entity_transform(sel, sel.scale * 1.15f),
                         ctx.selection_color);
  }

  RenderAPI::layer_start(RenderLayer::UI_World, ctx.camera);
  for (auto& e : ctx.entities) {
    DECLARE_TRAIT(IS_BILLBOARD, "visual: drawn as a camera-facing billboard in the UI_World layer");
    if (HAS_TRAIT(e, IS_BILLBOARD)) {
      draw_model_billboard(e.model.name, e.position, e.scale, WHITE);
    }
  }

  bool want_fog = vfog_wanted(ctx.v_fog, ctx);
  RenderAPI::want_depth_min = ctx.point_lights.gbuffer_drawn || want_fog;
  RenderAPI::rasterize();

  // screen-space passes over the finished frame. No mesh is redrawn here: each is one full-screen
  // quad that reads the camera's depth (RenderAPI::dof_depth, nearest over all layers) and works
  // from the world position that depth gives: point-light shading (added), the debug tint, then
  // the volumetric fog on top.
  ctx.v_fog.drawn = false;
  if (RenderAPI::dof_depth_drawn && (ctx.point_lights.gbuffer_drawn || want_fog)) {
    Vector3 fwd = Vector3Normalize(Vector3Subtract(ctx.camera.target, ctx.camera.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, ctx.camera.up));
    Vector3 up = Vector3CrossProduct(right, fwd);
    float tan_y = tanf(ctx.camera.fovy * DEG2RAD * 0.5f);
    Vector2 tan_half = {tan_y * (float)GetScreenWidth() / (float)GetScreenHeight(), tan_y};
    float z_near = (float)RL_CULL_DISTANCE_NEAR, z_far = (float)RL_CULL_DISTANCE_FAR;
    Vector3 light_rgb = {ctx.point_lights.color.r / 255.0f, ctx.point_lights.color.g / 255.0f,
                         ctx.point_lights.color.b / 255.0f};
    auto& depth = RenderAPI::dof_depth.texture;
    auto screen_pass = [&](const Shader& sh, const DeferredLocs& l, int li) {
      int unit = 5; // clear of the units the batch hands out to SetShaderValueTexture (1..4)
      BeginShaderMode(sh);
      SetShaderValue(sh, l.cube, &unit, SHADER_UNIFORM_INT);
      SetShaderValue(sh, l.camPos, &ctx.camera.position, SHADER_UNIFORM_VEC3);
      SetShaderValue(sh, l.camForward, &fwd, SHADER_UNIFORM_VEC3);
      SetShaderValue(sh, l.camRight, &right, SHADER_UNIFORM_VEC3);
      SetShaderValue(sh, l.camUp, &up, SHADER_UNIFORM_VEC3);
      SetShaderValue(sh, l.tanHalfFov, &tan_half, SHADER_UNIFORM_VEC2);
      SetShaderValue(sh, l.zNear, &z_near, SHADER_UNIFORM_FLOAT);
      SetShaderValue(sh, l.zFar, &z_far, SHADER_UNIFORM_FLOAT);
      SetShaderValue(sh, l.lightPos, &ctx.point_lights.positions[li], SHADER_UNIFORM_VEC3);
      SetShaderValue(sh, l.farPlane, &ctx.point_lights.shadow_far, SHADER_UNIFORM_FLOAT);
      SetShaderValue(sh, l.bias, &ctx.point_lights.debug_bias, SHADER_UNIFORM_FLOAT);
      SetShaderValue(sh, l.radius, &ctx.point_lights.radius, SHADER_UNIFORM_FLOAT);
      SetShaderValueTexture(sh, l.gDepth, gbuffer.depth);
      if (l.gNormal >= 0)
        SetShaderValueTexture(sh, l.gNormal, ctx.point_lights.gbuffer_normal_tex);
      if (l.gAlbedo >= 0)
        SetShaderValueTexture(sh, l.gAlbedo, ctx.point_lights.gbuffer_albedo_tex);
      if (l.tint >= 0)
        SetShaderValue(sh, l.tint, &ctx.point_lights.tint, SHADER_UNIFORM_FLOAT);
      if (l.lightColor >= 0) {
        SetShaderValue(sh, l.lightColor, &light_rgb, SHADER_UNIFORM_VEC3);
        SetShaderValue(sh, l.intensity, &ctx.point_lights.intensity, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh, l.specStrength, &ctx.point_lights.spec_strength, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh, l.specPower, &ctx.point_lights.spec_power, SHADER_UNIFORM_FLOAT);
      }
      rlActiveTextureSlot(unit);
      rlEnableTextureCubemap(ctx.point_lights.cubes[li]);
      rlActiveTextureSlot(0);
      DrawTextureRec(depth, {0, 0, (float)depth.width, (float)-depth.height}, {0, 0}, WHITE);
      EndShaderMode(); // flushes the quad while the cube is still bound
      rlActiveTextureSlot(unit);
      rlDisableTextureCubemap();
      rlActiveTextureSlot(0);
    };
    if (ctx.point_lights.gbuffer_drawn && want_shade) {
      rlSetBlendFactors(RL_ONE, RL_ONE, RL_FUNC_ADD); // light adds onto the frame
      BeginBlendMode(BLEND_CUSTOM);
      for (int li = 0; li < ctx.point_lights.count; li++) // one pass per light, each with its own cube
        screen_pass(shadeShader, locShade, li);
      EndBlendMode();
    }
    if (ctx.point_lights.gbuffer_drawn && deferred_debug)
      screen_pass(deferredShader, locDef, ctx.point_lights.focus);

    // volumetric fog, after the point lighting: march each pixel's ray through fBm noise up to the
    // scene depth; every step is lit by the point lights through their shadow cubes, so the
    // shadow casters cut dark shafts through the fog.
    if (want_fog)
      vfog_draw(ctx.v_fog, ctx);
  }

  //
  // draw animated texture entities
  //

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

  for (auto& e : ctx.entities) {
    DECLARE_TRAIT(IS_TEXT, "visual: fading screen-space label from log_text (spawn_label)");
    if (!HAS_TRAIT(e, IS_TEXT))
      continue;
    Vector2 screen = GetWorldToScreen(e.position, ctx.camera);
    float alpha = Clamp(e.life_time / ctx.log_layout.fade_time_sec, 0.0f, 1.0f);
    DrawText(e.log_text.data(), (int)screen.x, (int)screen.y, 20, RED);
  }

  // sun glints: compute shader (or CPU fallback) finds particles mirroring the sun at the
  // camera and hands back screen positions; one uniform additive sprite is drawn at each.
  sun_glints_update(ctx); // non_entitys/sun_glints.c
  sun_glints_draw(ctx);

  // hover card: a trait that also reads entity data (log_text), not just a bit
  DECLARE_TRAIT(HOVER_CARD, "shows this entity's log_text in a card at the mouse while hovered");
  if (auto& h = ctx.entities[get_hovered()]) {
    if (HAS_TRAIT(h, HOVER_CARD))
      draw_hover_card(h, frame.mouse);
  }
}
