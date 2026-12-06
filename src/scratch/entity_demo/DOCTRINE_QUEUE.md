# Doctrine queue

What in `src/scratch/entity_demo/` has not been converted to `DOCTRINE.md` yet. One entry is one
commit. Entries are ordered safest first; work them top to bottom unless told otherwise, because
later ones assume earlier ones are done. Line numbers are from when the entry was written; find
the code by its section comment.

Status: `[ ]` to do, `[x]` done (with the commit), `[!]` blocked (with the reason).

The id is what the factory is given: `python3`-free, just the workflow argument, e.g. `["N1", "S1"]`.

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
- Leave the G-buffer and debug-overlay draws of the ground where they are (they belong to S9 / N6); they just read `ctx.ground.model`.
- Allowlist: remove `ground`, `ground_normal_map`.

### [ ] N2 cloud and grass instances
- Now: loose `cloud` and `grass` globals of type `SplatCloud::System` (`main.cpp`). About 26 uses in `main.cpp`, `update.c`, `lua_bindings.inc`.
- Target: members of `State`, `ctx.cloud` and `ctx.grass`. No new file: the type stays in `src/mylibs/splat_cloud.hpp`. This is a rename.
- Allowlist: remove `cloud`, `grass`.

### [ ] N3 levels
- Now: `request_level`, `reset_level`, `load_pending_level`, `list_levels`, `LEVEL_DIR`, `DEFAULT_LEVEL`, `ctx.current_level`, `ctx.pending_level` (`main.cpp`, "Levels" section) and the "Level" section of `draw_imgui()` with its two `static` locals.
- Target: `non_entitys/levels.c`. `struct levels_data { std::string current, pending; std::vector<std::string> listed; std::string picked; }` as `ctx.levels`. Functions `levels_request`, `levels_load_pending`, `levels_list`, `levels_imgui`.
- Careful: `reset_level()` touches almost everything (entities, Lua VM, models, cloud, grass, game_reset). It is the one function that legitimately needs a wide concept; list every member it resets. It calls helpers defined in `main.cpp` inside `namespace GameCtxAPI` (`clear_entities`, `game_reset`), so `levels.c` cannot be included from `non_entitys.c` at file scope. If that is the case, mark this entry `[!]` and say so instead of bending rule 2.
- Allowlist: remove `main.cpp: std::vector<std::string> levels`, `main.cpp: std::string picked`.

### [ ] N4 camera controller
- Now: `update_crpg_camera(Camera3D& cam)` near the end of `main.cpp` (WASD pan, right-drag orbit, wheel zoom), with its tweakables as locals.
- Target: `non_entitys/camera_controller.c`. `struct camera_controller_data` for the tweakables as `ctx.camera_controller`; `camera_controller_update(CameraControllerCtx auto& ctx)`.
- Needs from ctx: `camera`, `camera_controller`.

### [ ] N5 show_lua_history
- Now: loose `show_lua_history` bool (`main.cpp`), toggled in the Scene panel's dev tools, read where `LuaImGui::draw_history` is called.
- Target: a member of `State` (dev-tools flags). No new file.
- Allowlist: remove `show_lua_history`.

### [ ] N6 point lights (do after S8 and S9)
- Now: `PointLights` struct on `ctx.point_lights` (done), but the pass itself is ~250 lines in `update()` between "point-light shadow capture" and the screen-space passes, with 14 `static` locals (FBO, shaders, uniform locations, G-buffer), plus the "Point Light" and "Render Buffers" sections of `draw_imgui()`, and `spawn_point_light()`.
- Target: `non_entitys/point_lights.c`. The statics become fields of the data struct (rename `PointLights` to `point_lights_data`). Functions: `point_lights_init`, `point_lights_shade(ctx)` (the deferred screen passes), `point_lights_draw_debug(ctx)`, `point_lights_imgui(ctx)`.
- The per-entity halves are trait systems S8 (shadow capture) and S9 (G-buffer); do those first so this entry is only the non-entity half.
- Allowlist: remove every `update.c:` entry.

## Trait systems (in `update()` order)

### [x] S1 sweep expired entities
- Now: `update.c` "sweep expired entities" block.
- Target: `trait_systems/sweep_expired.c`, `system_sweep_expired(ctx)`.

### [ ] S2 mouse ray picking
- Now: `update.c` "mouse ray collision" block. Writes the hovered entity into the current frame record (`ctx.frame_buffer`).
- Target: `trait_systems/pick_hovered.c`, `system_pick_hovered(ctx)`.

### [ ] S3 dragging
- Now: `update.c` "entity dragging logic" block.
- Target: `trait_systems/drag_entities.c`, `system_drag_entities(ctx)`.

### [ ] S4 position update
- Now: `update.c` "entity position update" block (includes `IS_GRID_ALIGNED` and spawner-relative placement).
- Target: `trait_systems/move_entities.c`, `system_move_entities(ctx)`.

### [ ] S5 collision
- Now: `update.c` "entity collision update" block; uses `collides()` and `handle_pair()` from `main.cpp`.
- Target: `trait_systems/collide_entities.c`, `system_collide_entities(ctx)`.

### [ ] S6 mouse-up actions
- Now: `update.c` "mouse up logic" (cross slash) and "click to spawn 2d animation" blocks.
- Target: `trait_systems/cross_slash.c` with `system_cross_slash(ctx)`, and `trait_systems/click_animation.c` with `system_spawn_click_animation(ctx)`.

### [ ] S7 seed deck sweep
- Now: `update.c` "seed deck sweep" block (walks the `group_seed_deck` ring).
- Target: `trait_systems/seed_deck.c`, `system_sweep_seed_deck(ctx)`.

### [ ] S8 point-light shadow capture
- Now: `update.c` "point-light shadow capture": collects `POINT_LIGHT` and `CASTS_SHADOW` entities and renders each caster into each light's cube. Uses the shadow FBO statics.
- Target: `trait_systems/point_shadows.c`, `system_capture_point_shadows(ctx)`. The statics it needs move into `ctx.point_lights` first.

### [ ] S9 G-buffer draw
- Now: `update.c` "G-buffer for the deferred point-light passes": ground plus every lit entity with the G-buffer shader.
- Target: `trait_systems/gbuffer.c`, `system_draw_gbuffer(ctx)`.

### [ ] S10 bloom sources and billboards
- Now: `update.c` "bloom sources" loop (Bloom layer) and the `IS_BILLBOARD` loop (UI_World layer). The Highlight and Focus layers draw one entity each (hovered, selected); they are not trait loops and stay in `update()`.
- Target: `trait_systems/bloom_sources.c` with `system_draw_bloom_sources(ctx)`, `trait_systems/billboards.c` with `system_draw_billboards(ctx)`.

### [ ] S11 2D overlays
- Now: `update.c` "draw animated texture entities" (`IS_ANIMATION`), the `IS_TEXT` label loop, and the `HOVER_CARD` block.
- Target: `trait_systems/animations.c` `system_draw_animations(ctx)`, `trait_systems/text_labels.c` `system_draw_text_labels(ctx)`, `trait_systems/hover_card.c` `system_draw_hover_card(ctx)`.

## Noticed, not queued

Things seen while converting that are not a doctrine move. Add to this list instead of fixing them in a move commit (rule 8).

- The splat cloud has its own `sun_dir`; there are two suns. Pointing it at `ctx.sun` changes the cloud's lighting and invalidates `assets/baked/*.quads`.
- `non_entitys/vfog.c` predates the naming and exact-type rules (`VFog`, `convertible_to`).
- `sun_glints_compute_gpu` looks up its uniform locations every frame.
- `group_names` (`main.cpp`) is a loose name table; constant in practice.
- The old `ground` global carried `// TODO: should be put on entity_things` (make the ground an entity). The global is gone with N1, so the note is kept here; `ground_init` still carries its `TODO: move things like this into procedural_assets.c`.
- `GROUND_SIZE`, `GROUND_THICKNESS`, `GROUND_TOP_Y` are still loose constants and the slab transform `MatrixTranslate(0, GROUND_TOP_Y - GROUND_THICKNESS * 0.5f, 0)` is written out three times (`ground_draw`, the G-buffer pass, the point-light debug overlay).
- `system_sweep_expired` (S1) picks no trait: it ages and removes every entity by `life_time`. By the rule 1 test it is a loop over all entities rather than one "picked by a trait"; it was queued as a trait system and moved as one.
- `system_sweep_expired` uses `std::vector<thing_ref> expired`, a heap allocation every frame, to defer removal until after the loop.
