# Doctrine queue

What in `src/scratch/entity_demo/` has not been converted to `DOCTRINE.md` yet. One entry is one
commit. Entries are ordered safest first; work them top to bottom unless told otherwise, because
later ones assume earlier ones are done. Line numbers are from when the entry was written; find
the code by its section comment.

Status: `[ ]` to do, `[x]` done (with the commit), `[!]` blocked (with the reason).

The id is what the factory is given as its argument, e.g. `["N2", "S10"]`.

## Already done (the reference set)

- `non_entitys/vfog.c`: volumetric fog (`ctx.v_fog`). Older style: struct `VFog`, concept uses `convertible_to`.
- `non_entitys/three_point_lighting.c`: `ctx.three_point`, `HasThreePoint`.
- `non_entitys/sun.c`: `ctx.sun`, `HasSun`.
- `non_entitys/sun_glints.c`: `ctx.sun_glints`, `SunGlintsCtx`. **The reference for a non-entity.**
- `trait_systems/base_models.c`: `system_draw_base_models`. **The reference for a trait system.**
- State moved onto `ctx` without a file of its own: `ctx.point_lights`, `ctx.particles`.

## Non-entities

### [x] N1 ground
- Now: `ground` and `ground_normal_map` globals, `init_ground()`, `unload_ground()`, the `GROUND_*` constants (`main.cpp`, "ground platform" section). Drawn in `update.c` three times: in the G-buffer pass, in the `Background` layer with `ThreePointLight::draw_model`, and again in the point-light debug overlay.
- Target: `non_entitys/ground.c`. `struct ground_data { Model model; Texture2D normal_map; }` as `ctx.ground`. `ground_init(ground_data&)`, `ground_unload(ground_data&)`, `ground_draw(const GroundCtx auto& ctx)` for the three-point draw in the `Background` layer.
- Needs from ctx: `ground`, `three_point` (`HasThreePoint`).
- Leave the G-buffer and debug-overlay draws of the ground where they are (they belong to N6); they just read `ctx.ground.model`.
- Allowlist: remove `ground`, `ground_normal_map`.

### [x] N2 cloud and grass instances
- Now: loose `cloud` and `grass` globals of type `SplatCloud::System` (`main.cpp`). About 26 uses in `main.cpp`, `update.c`, `lua_bindings.inc`.
- Target: members of `State`, `ctx.cloud` and `ctx.grass`. No new file: the type stays in `src/mylibs/splat_cloud.hpp`. This is a rename.
- Allowlist: remove `cloud`, `grass`.

### [!] N3 levels
- Blocked: N3 is correctly classified as a non-entity (one level state, applied once per frame regardless of entities), but it cannot be placed where rule 2 requires, which is the exact case the queue entry says to stop on. non_entitys.c is included at file scope at main.cpp:175, above namespace GameCtxAPI, while reset_level() (main.cpp:746) depends on things defined later and inside that namespace: clear_entities() (main.cpp:536, which also reaches the global ctx, against rule 4), game_reset() (game.c, or the empty web stub at main.cpp:724), FrameBuffer (main.cpp:193) and default_camera() (main.cpp:209). Leaving reset_level() behind in main.cpp does not help, because levels_load_pending() must call it and it would not be declared yet at file scope; including levels.c inside the namespace instead would bend rule 2. Nothing was edited: no source, allowlist or queue changes, and the gate was not run.
- Now: `request_level`, `reset_level`, `load_pending_level`, `list_levels`, `LEVEL_DIR`, `DEFAULT_LEVEL`, `ctx.current_level`, `ctx.pending_level` (`main.cpp`, "Levels" section) and the "Level" section of `draw_imgui()` with its two `static` locals.
- Target: `non_entitys/levels.c`. `struct levels_data { std::string current, pending; std::vector<std::string> listed; std::string picked; }` as `ctx.levels`. Functions `levels_request`, `levels_load_pending`, `levels_list`, `levels_imgui`.
- Careful: `reset_level()` touches almost everything (entities, Lua VM, models, cloud, grass, game_reset). It is the one function that legitimately needs a wide concept; list every member it resets. It calls helpers defined in `main.cpp` inside `namespace GameCtxAPI` (`clear_entities`, `game_reset`), so `levels.c` cannot be included from `non_entitys.c` at file scope. If that is the case, mark this entry `[!]` and say so instead of bending rule 2.
- Allowlist: remove `main.cpp: std::vector<std::string> levels`, `main.cpp: std::string picked`.

### [x] N4 camera controller
- Now: `update_crpg_camera(Camera3D& cam)` near the end of `main.cpp` (WASD pan, right-drag orbit, wheel zoom), with its tweakables as locals.
- Target: `non_entitys/camera_controller.c`. `struct camera_controller_data` for the tweakables as `ctx.camera_controller`; `camera_controller_update(CameraControllerCtx auto& ctx)`.
- Needs from ctx: `camera`, `camera_controller`.

### [x] N5 show_lua_history
- Now: loose `show_lua_history` bool (`main.cpp`), toggled in the Scene panel's dev tools, read where `LuaImGui::draw_history` is called.
- Target: a member of `State` (dev-tools flags). No new file.
- Allowlist: remove `show_lua_history`.

### [!] N6 point lights (do after S8)
- Blocked: N6 is blocked and nothing was edited (no source, allowlist or queue changes; the gate was not run). The point lights are correctly a non-entity as a whole, but the unit cannot be placed where rule 2 requires, the same case that blocked N3. non_entitys.c is included at file scope at main.cpp:175, above namespace GameCtxAPI, while three of the target functions need names defined later and inside that namespace. point_lights_draw_gbuffer and the forward debug overlay call entity_transform() (main.cpp:426); it cannot be found from a file-scope template, because Entity is in the global namespace so argument-dependent lookup never searches GameCtxAPI (reasoned from the lookup rules, not compiled). The "Point Light" panel calls spawn_point_light() (main.cpp:736), which reads the global ctx itself and calls spawn() (main.cpp:521), which takes no context; giving it a ctx parameter would still hide the dependency one call down, against rule 4. Getting past this means either including point_lights.c inside the namespace (bends rule 2) or moving entity_transform out of the namespace and re-signing spawn() and its callers (more than the one edit rule 8 allows). A smaller unit would fit without bending anything: rename PointLights to point_lights_data in non_entitys/point_lights.c, move the 7 statics onto it with SHADOW_SIZE, SHADOW_PREVIEW_TILE and make_shadow_cube(), and move only the parts that touch no entity (point_lights_init, the after-capture focus clamp / debug uniforms / preview sheet, point_lights_shade). That clears every update.c allowlist entry and leaves the G-buffer loop, the forward debug overlay, the panel and spawn_point_light() in main.cpp/update.c until entity_transform and spawn() are reachable.
- Now: `PointLights` struct on `ctx.point_lights` (done), but the pass itself is still in `update()`: the first-use set-up under the "point lights, first use" comment, the block after `system_capture_point_shadows(ctx)` (focus clamp, debug material uniforms, cube preview sheet), the G-buffer draw, and the point-light and debug-tint passes in the screen-space passes. It keeps 7 `static` locals (`deferredShader`, `shadeShader`, `locDef`/`locShade`, `gbuffer`, `gbufferShader`, `locGbufUseNM`, `shadow_tried`); the shadow FBO, materials and uniform locations S8 needed are already fields of `PointLights`. Plus the "Point Light" and "Render Buffers" sections of `draw_imgui()`, and `spawn_point_light()`.
- Target: `non_entitys/point_lights.c`. The statics become fields of the data struct (rename `PointLights` to `point_lights_data`). Functions: `point_lights_init`, `point_lights_shade(ctx)` (the deferred screen passes), `point_lights_draw_debug(ctx)`, `point_lights_imgui(ctx)`.
- Includes the G-buffer draw ("G-buffer for the deferred point-light passes" in `update.c`): it draws the ground and every visible entity except `BLOOM` and `IS_BILLBOARD` for this pass. It excludes by trait rather than selecting by one, and exists only for the point lights, so it is part of this non-entity (`point_lights_draw_gbuffer(ctx)`), not a trait system.
- The per-entity half that IS trait-selected is S8 (shadow capture); do that first.
- Allowlist: remove every `update.c:` entry.

## Trait systems

Each entry names the trait that selects its entities. If it cannot, it is not a trait system
(`DOCTRINE.md` rule 1).

### [x] S8 point-light shadow capture
- Selected by: `POINT_LIGHT` (the lights), `CASTS_SHADOW` (what is drawn into their cubes).
- Now: `update.c` "point-light shadow capture": collects the lights and casters and renders each caster into each light's cube. Uses the shadow FBO statics.
- Target: `trait_systems/point_shadows.c`, `system_capture_point_shadows(ctx)`. The statics it needs move into `ctx.point_lights` first.
- Done as two calls, `system_collect_point_shadows(ctx)` before the first-use set-up and `system_capture_point_shadows(ctx)` after it, so the order in `update()` is what it was. The part of the old block that follows the capture and touches no entity stayed in `update()` for N6.

### [x] S10 bloom sources and billboards
- First attempt blocked: `draw_model_billboard()` read the global `ctx.camera`, so the concepts could not state the camera. Fixed since: the helper takes `const Camera3D& camera` and both callers pass `ctx.camera`; list `camera` in both concepts.
- Selected by: `BLOOM`; `IS_BILLBOARD`.
- Now: `update.c` "bloom sources" loop (Bloom layer) and the `IS_BILLBOARD` loop (UI_World layer). The Highlight and Focus layers draw one entity each (hovered, selected); they are not trait loops and stay in `update()`.
- Target: `trait_systems/bloom_sources.c` with `system_draw_bloom_sources(ctx)`, `trait_systems/billboards.c` with `system_draw_billboards(ctx)`.

### [x] S11 2D overlays
- Selected by: `IS_ANIMATION`; `IS_TEXT`; `HOVER_CARD`.
- Now: `update.c` "draw animated texture entities" (`IS_ANIMATION`), the `IS_TEXT` label loop, and the `HOVER_CARD` block.
- Target: `trait_systems/animations.c` `system_draw_animations(ctx)`, `trait_systems/text_labels.c` `system_draw_text_labels(ctx)`, `trait_systems/hover_card.c` `system_draw_hover_card(ctx)`.

## Core: stays in `update()`

Not queued and not to be moved. These select no trait; they are how entities exist
(`DOCTRINE.md` rule 1). Listed so nobody queues them again.

- sweep expired entities: ages and removes every entity. (Moved to `trait_systems/` by the pilot as S1 and reverted: it was never a trait system.)
- mouse ray picking: finds the entity under the mouse.
- entity dragging: moves the picked entity.
- entity position update: every entity.
- entity collision update: every pair. `handle_pair()` reacts to traits, but the loop does not select by one.
- seed deck sweep: walks a group ring, not a trait.

## Noticed, not queued

Things seen while converting that are not a doctrine move. Add to this list instead of fixing them in a move commit (rule 8).

- Cross slash ("mouse up logic") and click-to-spawn animation in `update()` are input handlers that spawn entities and add traits to them. They select no entities by trait, so they are not trait systems; they stay in `update()` until there is a level for input actions.
- The splat cloud has its own `sun_dir`; there are two suns. Pointing it at `ctx.sun` changes the cloud's lighting and invalidates `assets/baked/*.quads`.
- `non_entitys/vfog.c` predates the naming and exact-type rules (`VFog`, `convertible_to`).
- `sun_glints_compute_gpu` looks up its uniform locations every frame.
- `group_names` (`main.cpp`) is a loose name table; constant in practice.
- The old `ground` global carried `// TODO: should be put on entity_things` (make the ground an entity). The global is gone with N1, so the note is kept here; `ground_init` still carries its `TODO: move things like this into procedural_assets.c`.
- `GROUND_SIZE`, `GROUND_THICKNESS`, `GROUND_TOP_Y` are still loose constants and the slab transform `MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0)` is written out three times (`ground_draw`, the G-buffer pass, the point-light debug overlay).
- `main.cpp`, just below `inline State ctx;`: the comment `TODO:: this should be in the state ctx so I dont have to chase down when reloading level. should be an arena.` now has nothing under it. It used to head the loose `particles`, `glints`, `cloud` and `grass` globals, all of which are on `ctx` since N2; only its "should be an arena" half is still open.
- `reset_level()` resets `ctx.cloud` and `ctx.grass` by hand, member by member with the rest of `State`; nothing checks that a new `State` member is reset there.
- `reset_level()` does not reset `ctx.show_lua_history`, so the Lua history window stays open across a level load, as it did when the flag was a loose global. `tools/doctrine_allow.json` `main_globals` is now empty.
- The N4 entry described the camera controller as "WASD pan, right-drag orbit, wheel zoom". There is no wheel zoom in the code: it only pans and orbits.
- `camera_controller_update` does its own console gating (rule 6) by calling `GameConsoleAPI::visible()`, the way it already calls `ImGui::GetIO()` and `IsKeyDown`. The console's visibility is a static inside `src/mylibs/game_console_api.hpp`, not a field of `ctx`, so the `CameraControllerCtx` concept does not show that dependency; only the file header does.
- `camera_controller_update` divides by `radius` in the orbit (`asinf(offset.y / radius)`) with no guard for the camera sitting on its target.
- `ctx.camera_controller` has no panel and `reset_level()` does not reset it. Its four values were constants before N4, so nothing can change them yet.
- `system_draw_billboards` (S10) does not check `e.render.visible` or `e.model.valid()`, unlike `system_draw_bloom_sources`: a hidden `IS_BILLBOARD` entity is still drawn in the UI_World layer. Moved as it was.
- A `BLOOM` + `IS_BILLBOARD` entity is drawn three times: its mesh by `system_draw_base_models`, a billboard in the Bloom layer, and a billboard in UI_World.
- The doc comment above `draw_model_billboard` (`main.cpp`) still lists `transform` and `color`; the parameters are `position`, `size`, `tint`, `camera`.
- `tools/doctrine_check.py` reads a word followed by `(` at the start of a doc-comment continuation line in `trait_systems/` as a function definition and fails the rule 4 naming lint (`layer_start(...)` and `update()` both tripped it). The S10 headers are worded around it.
- `system_draw_text_labels` (`trait_systems/text_labels.c`) computes `alpha` from `e.life_time` and `ctx.log_layout.fade_time_sec` and never uses it: the label is drawn in solid `RED`, so the "fading" label does not fade. Moved as it was (S11); `log_layout` is in the concept only for that line.
- `State::log_layout` is an unnamed struct, so a concept cannot name its type. `TextLabelsCtx` checks the field instead (`decltype(T::log_layout.fade_time_sec)` is `float`). Rule 3 would call it `log_layout_data`.
- `view_depth_of()` (`main.cpp`) still reads the global `ctx.camera`, and `spawn_label()` the global `ctx.log_layout` and `ctx.entities`. Neither is called from `non_entitys/` or `trait_systems/` yet; whichever unit moves a caller has to give them parameters (rule 4).
- The Highlight-layer and Bloom-layer "hovered item glows" blocks and the Focus-layer selection block in `update()` act on the hovered or selected entity with no trait; they are core by rule 1 and are not queued.
- S8 moved the collect loop into `system_collect_point_shadows` and the capture into `system_capture_point_shadows` (`trait_systems/point_shadows.c`). They are two calls because the first-use set-up ran between the loop and the capture and still does (rule 8: same order). The two lists the loop fills were locals of `update()`; they are now `ctx.point_lights.lights` and `ctx.point_lights.shadow_casters`, cleared at the start of each collect. The first-use set-up block (`if (!shadow_tried)`) stayed in `update()`: it also creates the deferred shaders and the G-buffer and calls `vfog_init`, so it is N6's `point_lights_init`, not part of the trait system. The fifteen statics the capture reads are now fields of `PointLights` under their old camelCase names (`shadowFbo`, `distMaterial`, `litDebugMaterial`, `locDbg*`, `previewShader`, `white1x1`, `locLightPos`, `locFar`, `locCube`, `locScale`); N6 can rename them with the struct. Seven statics are left in `update.c` for N6 (`deferredShader`, `shadeShader`, `locDef`/`locShade`, `gbuffer`, `gbufferShader`, `locGbufUseNM`, `shadow_tried`); the N6 entry now says so.
- The tail of the old capture block is not per-entity: it clamps `ctx.point_lights.focus`, sets the debug material's uniforms and redraws the cube preview sheet. No trait selects anything in it, so S8 left it in `update()`, right after the `system_capture_point_shadows(ctx)` call, behind `ctx.point_lights.shadow_drawn` (it was inside the capture's `if`) and reading `ctx.point_lights.count` where it read the local `light_n`. It belongs to the point-lights non-entity (N6: `point_lights_draw_debug` or a preview function).
- `system_collect_point_shadows` writes `e.bloom_color`, `e.render.visible`, `e.flags.is_draggable` and `e.flags.is_highlightable` on every `POINT_LIGHT` entity each frame, inside the loop that collects them. A collect that also edits the lights' marker is two jobs in one loop.
- `make_shadow_cube()` was a lambda in `update()`; it is now a free function in `main.cpp` beside `SHADOW_SIZE`, because both the set-up in `update()` and the trait system call it and `trait_systems/` may only define `system_*` functions. N6 should take it into `non_entitys/point_lights.c`.
- The old comment above the capture said the cubes are filled "from the first POINT_LIGHT entity's position, into the faces of one cube map" and "nothing samples the cube for shading yet". Both were stale (one cube per light, up to `MAX_POINT_LIGHTS`; the deferred passes and the fog sample them). The new file header says what the code does.
- `SHADOW_NEAR` is a `static const float` local of the capture while `SHADOW_SIZE` and `shadow_far` live elsewhere (`main.cpp` constant, `PointLights` field).
- `ctx.point_lights.lights` and `shadow_casters` keep last frame's refs until the next collect; `reset_level()` does not clear them. Nothing reads them between a level load and the next collect.
- The point-light GPU objects (cubes, FBO, materials, shaders, preview sheet, G-buffer) are never unloaded.
