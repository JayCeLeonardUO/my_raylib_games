
// ============================================================================
// Lua bindings for entity_demo
// ============================================================================
// Game-specific C functions exposed to Lua, plus the table that documents them.
// Included from main.cpp after GameCtxAPI, TraitAPI, ModelAPI and lua_api.hpp exist.
// main() calls EntityDemoLua::register_lua_bindings() after LuaAPI::init().
//
// Every function here follows the Lua C convention: read arguments off the stack with
// luaL_check*/luaL_opt*, push results, return how many results were pushed.

namespace EntityDemoLua {

// spawn(model_name, x, y, z, [scale]) -> entity index, or -1 on failure
static int l_spawn(lua_State* L) {
  const char* model = luaL_checkstring(L, 1);
  float x = (float)luaL_optnumber(L, 2, 0);
  float y = (float)luaL_optnumber(L, 3, 0);
  float z = (float)luaL_optnumber(L, 4, 0);
  float scale = (float)luaL_optnumber(L, 5, 1.0);

  auto ref = GameCtxAPI::spawn(
      GameCtxAPI::SpawnArgs{.model_name = std::string(model), .pos = {x, y, z}, .scale = scale});

  if (ref.kind == ilist_kind::nil) {
    lua_pushinteger(L, -1);
    return 1;
  }
  // find the positional index of the new entity (same counting scheme set_flag/trait_add use)
  int idx = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (e.this_ref() == ref)
      break;
    idx++;
  }
  lua_pushinteger(L, idx);
  return 1;
}
// spawn_child(parent_index, model_name, x, y, z, [scale])
static int l_spawn_child(lua_State* L) {
  int parent_idx = (int)luaL_checkinteger(L, 1);
  const char* model = luaL_checkstring(L, 2);
  float x = (float)luaL_optnumber(L, 3, 0);
  float y = (float)luaL_optnumber(L, 4, 0);
  float z = (float)luaL_optnumber(L, 5, 0);
  float scale = (float)luaL_optnumber(L, 6, 1.0);

  thing_ref parent_ref = thing_ref::get_nil_ref();
  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == parent_idx) {
      parent_ref = e.this_ref();
      break;
    }
    i++;
  }

  if (parent_ref == thing_ref::get_nil_ref()) {
    LuaAPI::log("lua: spawn_child: invalid parent index");
    lua_pushboolean(L, false);
    return 1;
  }

  auto ref = GameCtxAPI::spawn(GameCtxAPI::SpawnArgs{
      .model_name = std::string(model), .pos = {x, y, z}, .scale = scale, .spawner = parent_ref});
  lua_pushboolean(L, ref.kind != ilist_kind::nil);
  return 1;
}

// load_model(path, [name])
static int l_load_model(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  const char* name = luaL_optstring(L, 2, nullptr);

  std::string sname;
  if (name) {
    sname = name;
  } else {
    // extract name from path
    std::string spath(path);
    size_t slash = spath.find_last_of('/');
    sname = (slash != std::string::npos) ? spath.substr(slash + 1) : spath;
    size_t dot = sname.find_last_of('.');
    if (dot != std::string::npos)
      sname = sname.substr(0, dot);
  }

  bool ok = ModelAPI::load(sname, std::string(path));
  if (!ok)
    LuaAPI::log("lua: failed to load model: " + std::string(path));
  lua_pushboolean(L, ok);
  return 1;
}

// load_primitive(name, type, a, b, c)
// type: "cube", "sphere", "cylinder", "plane", "torus", "knot", "cone"
static int l_load_primitive(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  const char* type = luaL_checkstring(L, 2);
  float a = (float)luaL_optnumber(L, 3, 1.0);
  float b = (float)luaL_optnumber(L, 4, 1.0);
  float c = (float)luaL_optnumber(L, 5, 1.0);

  Mesh mesh = {0};
  if (strcmp(type, "cube") == 0)
    mesh = GenMeshCube(a, b, c);
  else if (strcmp(type, "sphere") == 0)
    mesh = GenMeshSphere(a, (int)b, (int)c);
  else if (strcmp(type, "cylinder") == 0)
    mesh = GenMeshCylinder(a, b, (int)c);
  else if (strcmp(type, "plane") == 0)
    mesh = GenMeshPlane(a, b, (int)c, (int)c);
  else if (strcmp(type, "torus") == 0)
    mesh = GenMeshTorus(a, b, (int)c, (int)c);
  else if (strcmp(type, "knot") == 0)
    mesh = GenMeshKnot(a, b, (int)c, (int)c);
  else if (strcmp(type, "cone") == 0)
    mesh = GenMeshCone(a, b, (int)c);
  else {
    LuaAPI::log("lua: unknown primitive type: " + std::string(type));
    lua_pushboolean(L, false);
    return 1;
  }

  bool ok = ModelAPI::load(std::string(name), mesh);
  lua_pushboolean(L, ok);
  return 1;
}

// console_print(msg)
static int l_console_print(lua_State* L) {
  const char* msg = luaL_checkstring(L, 1);
  LuaAPI::log(std::string(msg));
  return 0;
}

// trait_add(entity_index, trait_name)
static int l_trait_add(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  const char* trait = luaL_checkstring(L, 2);

  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == idx) {
      bool ok = TraitAPI::apply(e, trait);
      if (!ok)
        LuaAPI::log("lua: trait_add: unknown trait '" + std::string(trait) + "'");
      lua_pushboolean(L, ok);
      return 1;
    }
    i++;
  }
  lua_pushboolean(L, false);
  return 1;
}

// trait_rm(entity_index, trait_name)
static int l_trait_rm(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  const char* trait = luaL_checkstring(L, 2);

  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == idx) {
      bool ok = TraitAPI::remove(e, trait);
      if (!ok)
        LuaAPI::log("lua: trait_rm: unknown trait '" + std::string(trait) + "'");
      lua_pushboolean(L, ok);
      return 1;
    }
    i++;
  }
  lua_pushboolean(L, false);
  return 1;
}

// entity_count()
static int l_entity_count(lua_State* L) {
  lua_pushinteger(L, (int)GameCtxAPI::entity_count());
  return 1;
}

// model_count()
static int l_model_count(lua_State* L) {
  lua_pushinteger(L, (int)ModelAPI::count());
  return 1;
}

// color(model_name, r, g, b)
static int l_color(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  int r = (int)luaL_checkinteger(L, 2);
  int g = (int)luaL_checkinteger(L, 3);
  int b = (int)luaL_checkinteger(L, 4);

  Model* m = ModelAPI::get(std::string(name));
  if (!m) {
    LuaAPI::log("lua: unknown model: " + std::string(name));
    lua_pushboolean(L, false);
    return 1;
  }
  m->materials[0].maps[MATERIAL_MAP_DIFFUSE].color = {(unsigned char)r, (unsigned char)g,
                                                      (unsigned char)b, 255};
  lua_pushboolean(L, true);
  return 1;
}

// set_text(entity_index, text) -> bool
static int l_set_text(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  const char* text = luaL_checkstring(L, 2);

  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == idx) {
      snprintf(e.log_text.data(), e.log_text.size(), "%s", text);
      lua_pushboolean(L, true);
      return 1;
    }
    i++;
  }
  lua_pushboolean(L, false);
  return 1;
}

// set_flag(entity_index, flag_name, value)
static int l_set_flag(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1); // is this not the id? what the fuck I mea index
  const char* flag = luaL_checkstring(L, 2);
  bool val = lua_toboolean(L, 3);

  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == idx) {
      if (strcmp(flag, "is_draggable") == 0)
        e.flags.is_draggable = val;
      else if (strcmp(flag, "is_highlightable") == 0)
        e.flags.is_highlightable = val;
      else {
        LuaAPI::log("lua: unknown flag: " + std::string(flag));
        lua_pushboolean(L, false);
        return 1;
      }
      lua_pushboolean(L, true);
      return 1;
    }
    i++;
  }
  lua_pushboolean(L, false);
  return 1;
}

// register_animation(name, dir_path, frame_duration)
static int l_register_animation(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  const char* dir_path = luaL_checkstring(L, 2);
  float frame_duration = (float)luaL_checknumber(L, 3);
  int id =
      AnimationRegistry::register_anim(std::string(name), std::string(dir_path), frame_duration);
  if (id < 0)
    LuaAPI::log("lua: register_animation: no frames found in " + std::string(dir_path));
  lua_pushinteger(L, id);
  return 1;
}

// spawn_animation(anim_name, x, y, z, [scale], [looping])
static int l_spawn_animation(lua_State* L) {
  const char* anim_name = luaL_checkstring(L, 1);
  float x = (float)luaL_optnumber(L, 2, 0);
  float y = (float)luaL_optnumber(L, 3, 0);
  float z = (float)luaL_optnumber(L, 4, 0);
  float scale = (float)luaL_optnumber(L, 5, 1.0);
  bool looping = lua_toboolean(L, 6);

  int anim_id = AnimationRegistry::find(std::string(anim_name));
  if (anim_id < 0) {
    LuaAPI::log("lua: spawn_animation: unknown animation: " + std::string(anim_name));
    lua_pushboolean(L, false);
    return 1;
  }

  // animation entities have no model (NO_MODEL_NAME); they draw via texture
  auto ref = GameCtxAPI::spawn(GameCtxAPI::SpawnArgs{
      .model_name = NO_MODEL_NAME, .pos = {x, y, z}, .scale = scale, .debug_name = "animation"});
  if (ref.kind == ilist_kind::nil) {
    lua_pushboolean(L, false);
    return 1;
  }

  auto& ent = GameCtxAPI::ctx.entities[ref];
  ent.animation_id = anim_id;
  ADD_TRAIT(ent, IS_ANIMATION);

  if (looping)
    ADD_TRAIT(ent, IS_LOOPING);

  lua_pushboolean(L, true);
  return 1;
}

// set_click_animation(anim_name) — set a 2d animation to play on click, or nil to disable
static int l_set_click_animation(lua_State* L) {
  if (lua_isnil(L, 1) || lua_isnone(L, 1)) {
    GameCtxAPI::ctx.click_2d_animation = -1;
    lua_pushboolean(L, true);
    return 1;
  }
  const char* anim_name = luaL_checkstring(L, 1);
  int anim_id = AnimationRegistry::find(std::string(anim_name));
  if (anim_id < 0) {
    LuaAPI::log("lua: set_click_animation: unknown animation: " + std::string(anim_name));
    lua_pushboolean(L, false);
    return 1;
  }
  GameCtxAPI::ctx.click_2d_animation = anim_id;
  lua_pushboolean(L, true);
  return 1;
}

// load_level(file_name) -- queue a level from assets/level_file. The main loop applies it at the
// start of the next frame (GameCtxAPI::load_pending_level): the switch restarts this VM, so it
// cannot happen inside this call.
static int l_load_level(lua_State* L) {
  GameCtxAPI::request_level(luaL_checkstring(L, 1));
  return 0;
}

// point_light(x, y, z) -> index
static int l_point_light(lua_State* L) {
  Vector3 pos = {(float)luaL_optnumber(L, 1, 0.0), (float)luaL_optnumber(L, 2, 0.35),
                 (float)luaL_optnumber(L, 3, 0.0)};
  thing_ref ref = GameCtxAPI::spawn_point_light(pos);
  int i = 0, found = -1;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (e.this_ref() == ref)
      found = i;
    i++;
  }
  lua_pushinteger(L, found);
  return 1;
}

// clear()
static int l_clear(lua_State* L) {
  (void)L;
  GameCtxAPI::clear_entities();
  return 0;
}

// light_scheme([name]) -> current scheme name; with a name, switches to it
static int l_light_scheme(lua_State* L) {
  const char* name = luaL_optstring(L, 1, nullptr);
  if (name && !ThreePointLight::set_scheme(GameCtxAPI::ctx.three_point, name)) {
    std::string known;
    for (const auto& n : ThreePointLight::scheme_names())
      known += (known.empty() ? "" : ", ") + n;
    LuaAPI::log("lua: unknown light scheme: " + std::string(name) + " (known: " + known + ")");
    lua_pushboolean(L, false);
    return 1;
  }
  lua_pushstring(L, ThreePointLight::current(GameCtxAPI::ctx.three_point).name);
  return 1;
}

// light_intensity([x]) -> master intensity; with a number, sets it.
// light_intensity(light, [x]) -> that light's intensity; light is key, fill, rim or ambient.
static int l_light_intensity(lua_State* L) {
  if (lua_type(L, 1) == LUA_TSTRING) {
    const char* name = lua_tostring(L, 1);
    float* v = ThreePointLight::intensity_of(GameCtxAPI::ctx.three_point, name);
    if (!v) {
      LuaAPI::log("lua: light_intensity: unknown light: " + std::string(name) +
                  " (key, fill, rim, ambient)");
      lua_pushboolean(L, false);
      return 1;
    }
    if (lua_gettop(L) >= 2)
      *v = (float)luaL_checknumber(L, 2);
    lua_pushnumber(L, *v);
    return 1;
  }
  if (lua_gettop(L) >= 1)
    GameCtxAPI::ctx.three_point.master_intensity = (float)luaL_checknumber(L, 1);
  lua_pushnumber(L, GameCtxAPI::ctx.three_point.master_intensity);
  return 1;
}

// screenshot([path]) -> path. Deferred: the main loop saves it at the end of the current
// frame (see LuaAPI::take_pending_screenshot) so the framebuffer is complete.
inline std::string pending_screenshot;
static int l_screenshot(lua_State* L) {
  const char* path = luaL_optstring(L, 1, "screenshot.png");
  pending_screenshot = path;
  lua_pushstring(L, path);
  return 1;
}
/// Call right before EndDrawing().
inline void take_pending_screenshot() {
  if (pending_screenshot.empty())
    return;
  // raylib saves GetFileName(path) into its storage base path (the working directory);
  // move the file to where the caller actually asked for it when a directory was given.
  std::string requested = pending_screenshot;
  pending_screenshot.clear();
  TakeScreenshot(requested.c_str());
  std::string written = std::string(GetWorkingDirectory()) + "/" + GetFileName(requested.c_str());
  if (requested.find('/') != std::string::npos && written != requested) {
    if (std::rename(written.c_str(), requested.c_str()) != 0)
      LuaAPI::log("lua: screenshot saved to " + written + " (could not move to " + requested + ")");
  }
}

// camera([x, y, z, [tx, ty, tz]]) -> x, y, z, tx, ty, tz. Get or set camera position/target.
static int l_camera(lua_State* L) {
  Camera3D& cam = GameCtxAPI::ctx.camera;
  if (lua_gettop(L) >= 3) {
    cam.position = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2),
                    (float)luaL_checknumber(L, 3)};
    if (lua_gettop(L) >= 6)
      cam.target = {(float)luaL_checknumber(L, 4), (float)luaL_checknumber(L, 5),
                    (float)luaL_checknumber(L, 6)};
  }
  lua_pushnumber(L, cam.position.x);
  lua_pushnumber(L, cam.position.y);
  lua_pushnumber(L, cam.position.z);
  lua_pushnumber(L, cam.target.x);
  lua_pushnumber(L, cam.target.y);
  lua_pushnumber(L, cam.target.z);
  return 6;
}


// traits() -> string
static int l_traits(lua_State* L) {
  std::string out = TraitAPI::debug_registered();
  if (!out.empty() && out.back() == '\n')
    out.pop_back();
  lua_pushstring(L, out.c_str());
  return 1;
}

// models() -> string
static int l_models(lua_State* L) {
  std::string out;
  for (const auto& n : ModelAPI::names()) {
    if (!out.empty())
      out += "\n";
    out += n;
  }
  lua_pushstring(L, out.empty() ? "(no models loaded)" : out.c_str());
  return 1;
}

// entities() -> string
static int l_entities(lua_State* L) {
  std::string out;
  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    char line[256];
    snprintf(line, sizeof(line), "[%d] %-16s (%.1f, %.1f, %.1f)", i,
             e.model.valid() ? e.model.name : e._debug_name, e.position.x, e.position.y,
             e.position.z);
    std::string tr = TraitAPI::debug_entity(e);
    if (!out.empty())
      out += "\n";
    out += line;
    if (!tr.empty())
      out += "  traits: " + tr;
    i++;
  }
  lua_pushstring(L, out.empty() ? "(no entities)" : out.c_str());
  return 1;
}

// ---- groups ----

// resolve a group name string to its GroupId enum. add a line per enum group.
static int group_id_from_name(const char* name) {
  if (strcmp(name, "seed_deck") == 0)
    return group_seed_deck;
  return -1;
}

// resolve a positional entity index to a thing_ref (same scheme as set_flag/trait_add)
static thing_ref entity_ref_from_index(
    int idx) { // this does not use the suger of the array of thing TODO: dont use this function
  int i = 0;
  for (auto& e : GameCtxAPI::ctx.entities) {
    if (i == idx)
      return e.this_ref();
    i++;
  }
  return thing_ref::get_nil_ref();
}

// init_group(group_name, head_index) -- make entity[head_index] the head/anchor of the group
static int l_init_group(lua_State* L) {
  const char* gname = luaL_checkstring(L, 1);
  int head_idx = (int)luaL_checkinteger(L, 2);

  int gid = group_id_from_name(gname);
  if (gid < 0) {
    LuaAPI::log("lua: init_group: unknown group: " + std::string(gname));
    lua_pushboolean(L, false);
    return 1;
  }
  thing_ref head = entity_ref_from_index(head_idx);
  if (head == thing_ref::get_nil_ref()) {
    LuaAPI::log("lua: init_group: invalid head index");
    lua_pushboolean(L, false);
    return 1;
  }
  GameCtxAPI::group_set_head((GroupId)gid, head);
  lua_pushboolean(L, true);
  return 1;
}

// add_to_group(entity_index, group_name) -- link entity into the group's list
static int l_add_to_group(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  const char* gname = luaL_checkstring(L, 2);

  int gid = group_id_from_name(gname);
  if (gid < 0) {
    LuaAPI::log("lua: add_to_group: unknown group: " + std::string(gname));
    lua_pushboolean(L, false);
    return 1;
  }
  thing_ref ref = entity_ref_from_index(idx);
  if (ref == thing_ref::get_nil_ref()) {
    LuaAPI::log("lua: add_to_group: invalid entity index");
    lua_pushboolean(L, false);
    return 1;
  }
  GameCtxAPI::group_push_front((GroupId)gid, ref);
  lua_pushboolean(L, true);
  return 1;
}

// depth_view([on], [far]) -> on, far. Show linear depth instead of the color layers.
static int l_depth_view(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::depth_view = lua_toboolean(L, 1) && RenderAPI::depth_available();
  if (lua_gettop(L) >= 2)
    RenderAPI::depth_vis_far = (float)luaL_checknumber(L, 2);
  lua_pushboolean(L, RenderAPI::depth_view);
  lua_pushnumber(L, RenderAPI::depth_vis_far);
  return 2;
}

// dof([on], [focus], [strength], [max_radius]) -> on, focus, strength, max_radius.
// Depth-of-field blur: radius_px = |view_depth - focus| * strength, clamped to max_radius.
static int l_dof(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::dof_enabled = lua_toboolean(L, 1) && RenderAPI::dof_available();
  if (lua_gettop(L) >= 2)
    RenderAPI::dof_focus = (float)luaL_checknumber(L, 2);
  if (lua_gettop(L) >= 3)
    RenderAPI::dof_strength = (float)luaL_checknumber(L, 3);
  if (lua_gettop(L) >= 4)
    RenderAPI::dof_max_radius = (float)luaL_checknumber(L, 4);
  lua_pushboolean(L, RenderAPI::dof_enabled);
  lua_pushnumber(L, RenderAPI::dof_focus);
  lua_pushnumber(L, RenderAPI::dof_strength);
  lua_pushnumber(L, RenderAPI::dof_max_radius);
  return 4;
}

// dof_focus(index) -> focus. Put the focus distance on an entity (its view-axis depth).
static int l_dof_focus(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  thing_ref ref = entity_ref_from_index(idx);
  if (ref == thing_ref::get_nil_ref()) {
    LuaAPI::log("lua: dof_focus: invalid entity index");
    lua_pushnumber(L, -1);
    return 1;
  }
  RenderAPI::dof_focus = GameCtxAPI::view_depth_of(GameCtxAPI::ctx.entities[ref].position);
  lua_pushnumber(L, RenderAPI::dof_focus);
  return 1;
}

// dof_show_radius([on]) -> on. Debug: draw the blur radius (black = in focus) instead of the scene.
static int l_dof_show_radius(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::dof_show_radius = lua_toboolean(L, 1);
  lua_pushboolean(L, RenderAPI::dof_show_radius);
  return 1;
}

// fog([on], [start], [density], [max]) -> on, start, density, max. Depth-based tint pass.
static int l_fog(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::fog_enabled = lua_toboolean(L, 1) && RenderAPI::fog_available();
  if (lua_gettop(L) >= 2)
    RenderAPI::fog_start = (float)luaL_checknumber(L, 2);
  if (lua_gettop(L) >= 3)
    RenderAPI::fog_density = (float)luaL_checknumber(L, 3);
  if (lua_gettop(L) >= 4)
    RenderAPI::fog_max = (float)luaL_checknumber(L, 4);
  lua_pushboolean(L, RenderAPI::fog_enabled);
  lua_pushnumber(L, RenderAPI::fog_start);
  lua_pushnumber(L, RenderAPI::fog_density);
  lua_pushnumber(L, RenderAPI::fog_max);
  return 4;
}

// fog_color([r, g, b]) -> r, g, b (0-255). Get or set the fog tint.
static int l_fog_color(lua_State* L) {
  if (lua_gettop(L) >= 3)
    RenderAPI::fog_color = {(unsigned char)luaL_checkinteger(L, 1), (unsigned char)luaL_checkinteger(L, 2),
                            (unsigned char)luaL_checkinteger(L, 3), 255};
  lua_pushinteger(L, RenderAPI::fog_color.r);
  lua_pushinteger(L, RenderAPI::fog_color.g);
  lua_pushinteger(L, RenderAPI::fog_color.b);
  return 3;
}

// fog_sky([on]) -> on. Whether the empty background is tinted too.
static int l_fog_sky(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::fog_sky = lua_toboolean(L, 1);
  lua_pushboolean(L, RenderAPI::fog_sky);
  return 1;
}

// bloom([on], [intensity], [radius], [passes]) -> on, intensity, radius, passes
static int l_bloom(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::bloom_enabled = lua_toboolean(L, 1) && RenderAPI::bloom_available();
  if (lua_gettop(L) >= 2)
    RenderAPI::bloom_intensity = (float)luaL_checknumber(L, 2);
  if (lua_gettop(L) >= 3)
    RenderAPI::bloom_radius = (float)luaL_checknumber(L, 3);
  if (lua_gettop(L) >= 4)
    RenderAPI::bloom_passes = (int)luaL_checkinteger(L, 4);
  lua_pushboolean(L, RenderAPI::bloom_enabled);
  lua_pushnumber(L, RenderAPI::bloom_intensity);
  lua_pushnumber(L, RenderAPI::bloom_radius);
  lua_pushinteger(L, RenderAPI::bloom_passes);
  return 4;
}

// bloom_show_source([on]) -> on. Debug: show the depth-masked bloom source instead of the frame.
static int l_bloom_show_source(lua_State* L) {
  if (lua_gettop(L) >= 1)
    RenderAPI::bloom_show_source = lua_toboolean(L, 1);
  lua_pushboolean(L, RenderAPI::bloom_show_source);
  return 1;
}

// bloom_color(index, [r, g, b]) -> r, g, b. What a BLOOM entity emits (texture x this color).
static int l_bloom_color(lua_State* L) {
  int idx = (int)luaL_checkinteger(L, 1);
  thing_ref ref = entity_ref_from_index(idx);
  auto& e = GameCtxAPI::ctx.entities[ref];
  if (!e) {
    LuaAPI::log("lua: bloom_color: no entity at index " + std::to_string(idx));
    return 0;
  }
  if (lua_gettop(L) >= 4)
    e.bloom_color = {(unsigned char)luaL_checkinteger(L, 2), (unsigned char)luaL_checkinteger(L, 3),
                     (unsigned char)luaL_checkinteger(L, 4), 255};
  lua_pushinteger(L, e.bloom_color.r);
  lua_pushinteger(L, e.bloom_color.g);
  lua_pushinteger(L, e.bloom_color.b);
  return 3;
}

// sun([x, y, z]) -> x, y, z. Get or set the sun's world position (the sun glints mirror it).
static int l_sun(lua_State* L) {
  auto& sun = GameCtxAPI::ctx.sun;
  if (lua_gettop(L) >= 3)
    sun.pos = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2),
               (float)luaL_checknumber(L, 3)};
  lua_pushnumber(L, sun.pos.x);
  lua_pushnumber(L, sun.pos.y);
  lua_pushnumber(L, sun.pos.z);
  return 3;
}

// glints([mode]) -> visible, mode. mode is "gpu" or "cpu"; visible is last frame's glint count.
static int l_glints(lua_State* L) {
  auto& g = GameCtxAPI::ctx.sun_glints;
  if (lua_gettop(L) >= 1) {
    const char* mode = luaL_checkstring(L, 1);
    if (strcmp(mode, "gpu") == 0)
      g.use_gpu = true;
    else if (strcmp(mode, "cpu") == 0)
      g.use_gpu = false;
    else
      LuaAPI::log("lua: glints: mode must be \"gpu\" or \"cpu\"");
  }
  lua_pushinteger(L, g.visible);
  lua_pushstring(L, sun_glints_gpu_active(g) ? "gpu" : "cpu");
  return 2;
}

// glint_check() -> max_px_error, mismatches. Runs GPU and CPU on the same particles.
static int l_glint_check(lua_State* L) {
  int bad = 0;
  float err = sun_glints_check(GameCtxAPI::ctx, &bad);
  lua_pushnumber(L, err);
  lua_pushinteger(L, bad);
  return 2;
}

// cloud([on]) -> on, splats, quads, bakes, update_ms, sheet_frames. Switch the splat cloud. splats is the sphere
// count; quads, bakes and update_ms describe the probe mode's baked squares (see cloud_param("pixel_mode")).
static int splat_toggle(lua_State* L, SplatCloud::System& c) {
  if (lua_gettop(L) >= 1) {
    c.p.enabled = lua_toboolean(L, 1) && SplatCloud::System::available();
    if (lua_toboolean(L, 1) && !c.p.enabled)
      LuaAPI::log("lua: cloud/grass: needs GL 4.3 compute, not available in this build");
  }
  lua_pushboolean(L, c.p.enabled);
  lua_pushinteger(L, c.splat_count);
  lua_pushinteger(L, c.quad_count);
  lua_pushinteger(L, c.bake_count);
  lua_pushnumber(L, c.compute_ms);
  lua_pushinteger(L, c.sheet_valid ? c.sheet_baked : 0);
  return 6;
}

// cloud_box([x, y, z, [hx, hy, hz]]) -> x, y, z, hx, hy, hz. Centre and half extent of the cloud's box.
static int l_cloud(lua_State* L) { return splat_toggle(L, GameCtxAPI::ctx.cloud); }
// grass([on]) -> the same as cloud(), for the grass (a second splat system; see grass_param).
static int l_grass(lua_State* L) { return splat_toggle(L, GameCtxAPI::ctx.grass); }
// shimmer_donut([on]) -> the same as cloud(), for the first pixelated donut (non_entitys/shimmer_donut.c).
static int l_shimmer_donut(lua_State* L) { return splat_toggle(L, GameCtxAPI::ctx.shimmer_donut.cloud); }

static int splat_box(lua_State* L, SplatCloud::System& sys) {
  auto& p = sys.p;
  if (lua_gettop(L) >= 3) {
    p.center = {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3)};
    if (lua_gettop(L) >= 6)
      p.half_extent = {(float)luaL_checknumber(L, 4), (float)luaL_checknumber(L, 5),
                       (float)luaL_checknumber(L, 6)};
  }
  lua_pushnumber(L, p.center.x);
  lua_pushnumber(L, p.center.y);
  lua_pushnumber(L, p.center.z);
  lua_pushnumber(L, p.half_extent.x);
  lua_pushnumber(L, p.half_extent.y);
  lua_pushnumber(L, p.half_extent.z);
  return 6;
}

// cloud_param([name], [value]) -> value. No arguments: list the names. Booleans are 0/1 or true/false.
static int l_cloud_box(lua_State* L) { return splat_box(L, GameCtxAPI::ctx.cloud); }
static int l_grass_box(lua_State* L) { return splat_box(L, GameCtxAPI::ctx.grass); }

static int splat_param(lua_State* L, SplatCloud::System& c) {
  if (lua_gettop(L) == 0) {
    std::string names;
    c.each_field([&](SplatCloud::System::Field& f) { names += std::string(names.empty() ? "" : ", ") + f.name; });
    lua_pushstring(L, names.c_str());
    return 1;
  }
  const char* name = luaL_checkstring(L, 1);
  double v = 0.0;
  if (!c.get_param(name, v)) {
    LuaAPI::log(std::string("lua: cloud_param/grass_param: no setting named '") + name + "' (cloud_param() lists them)");
    lua_pushnil(L);
    return 1;
  }
  if (lua_gettop(L) >= 2) {
    v = lua_isboolean(L, 2) ? (double)lua_toboolean(L, 2) : luaL_checknumber(L, 2);
    c.set_param(name, v);
    c.get_param(name, v);
  }
  lua_pushnumber(L, v);
  return 1;
}

// cloud_ramp([r, g, b, ...]) -> steps. Set the pixelated cloud's colour ramp, dark to light (0-255 triples).
static int l_cloud_param(lua_State* L) { return splat_param(L, GameCtxAPI::ctx.cloud); }
// grass_param([name], [value]) -> value. The same settings as cloud_param, for the grass.
static int l_grass_param(lua_State* L) { return splat_param(L, GameCtxAPI::ctx.grass); }
// shimmer_donut_grass([on], [baked_path]) -> on. Put a patch of grass under the shimmer donut: a copy of the
// grass as it is set up now (grass_param ...), moved under it. Call it after the level's grass settings.
// baked_path is the patch's own quad file, which the web build draws.
static int l_shimmer_donut_grass(lua_State* L) {
  auto& d = GameCtxAPI::ctx.shimmer_donut;
  if (lua_gettop(L) >= 1)
    shimmer_donut_copy_grass(d, GameCtxAPI::ctx.grass.p, lua_toboolean(L, 1), luaL_optstring(L, 2, ""));
  lua_pushboolean(L, d.grass.p.enabled);
  return 1;
}
// is_web() -> bool. True in the browser build (no compute shaders; clouds and grass come from baked files).
static int l_is_web(lua_State* L) {
#if defined(__EMSCRIPTEN__)
  lua_pushboolean(L, 1);
#else
  lua_pushboolean(L, 0);
#endif
  return 1;
}
// shimmer_donut_baked([path]) -> path. Name the splat file the web build draws the shimmer donut from.
static int l_shimmer_donut_baked(lua_State* L) {
  auto& c = GameCtxAPI::ctx.shimmer_donut.cloud;
  if (lua_gettop(L) >= 1) {
    c.splats_path = luaL_checkstring(L, 1);
    c.splats_failed = false;
  }
  lua_pushstring(L, c.splats_path.c_str());
  return 1;
}
// shimmer_donut_bake_save() -> bytes. Desktop: write the shimmer donut's splat file and its grass patch's
// quad file (the ones named in the level). 0 = not written yet (the grass loop is still baking; see the log).
static int l_shimmer_donut_bake_save(lua_State* L) {
  lua_pushinteger(L, shimmer_donut_save(GameCtxAPI::ctx.shimmer_donut));
  return 1;
}
// shimmer_donut_param([name], [value]) -> value. The same settings as cloud_param, for the shimmer donut.
static int l_shimmer_donut_param(lua_State* L) { return splat_param(L, GameCtxAPI::ctx.shimmer_donut.cloud); }

static int splat_ramp(lua_State* L, SplatCloud::System& sys) {
  auto& p = sys.p;
  int n = lua_gettop(L) / 3;
  if (n > 0) {
    if (n > SplatCloud::MAX_RAMP) {
      LuaAPI::log("lua: cloud_ramp: at most 8 colours, the rest are ignored");
      n = SplatCloud::MAX_RAMP;
    }
    for (int i = 0; i < n; i++)
      for (int c = 0; c < 3; c++)
        p.ramp[i][c] = (float)luaL_checknumber(L, i * 3 + c + 1) / 255.0f;
    p.ramp_count = n;
  }
  lua_pushinteger(L, p.ramp_count);
  return 1;
}

static int l_cloud_ramp(lua_State* L) { return splat_ramp(L, GameCtxAPI::ctx.cloud); }
static int l_grass_ramp(lua_State* L) { return splat_ramp(L, GameCtxAPI::ctx.grass); }

// cloud_baked([path]) -> path, frames, quads. Name the baked quad file this cloud uses when it is drawn
// from a file: always on the web build, on desktop with cloud_param("use_baked", true).
static int splat_baked(lua_State* L, SplatCloud::System& c) {
  if (lua_gettop(L) >= 1) {
    c.baked_path = luaL_checkstring(L, 1);
    c.baked_failed = false;
  }
  lua_pushstring(L, c.baked_path.c_str());
  lua_pushinteger(L, c.baked_loaded_path.empty() ? 0 : c.baked_frames);
  lua_pushinteger(L, c.baked_loaded_path.empty() ? 0 : c.sheet_total);
  return 3;
}
static int l_cloud_baked(lua_State* L) { return splat_baked(L, GameCtxAPI::ctx.cloud); }
static int l_grass_baked(lua_State* L) { return splat_baked(L, GameCtxAPI::ctx.grass); }

// cloud_bake_save([path]) -> bytes. Desktop: write what is baked now (still, or the whole sprite sheet)
// to the file; default is the one named with cloud_baked. 0 = nothing written (see the log).
static int splat_bake_save(lua_State* L, SplatCloud::System& c) {
  const char* path = luaL_optstring(L, 1, c.baked_path.c_str());
  lua_pushinteger(L, path[0] ? c.save_baked(path) : 0);
  return 1;
}
static int l_cloud_bake_save(lua_State* L) { return splat_bake_save(L, GameCtxAPI::ctx.cloud); }
static int l_grass_bake_save(lua_State* L) { return splat_bake_save(L, GameCtxAPI::ctx.grass); }

// cloud_capture(). Pixelated cloud in pixel_mode 1 (capture camera): sample it again from where the camera is now.
static int l_cloud_capture(lua_State*) {
  GameCtxAPI::ctx.cloud.recapture();
  return 0;
}

// cloud_export([path]) -> ok. Save the pixelated cloud's low-resolution image as a PNG.
static int l_cloud_export(lua_State* L) {
  const char* path = luaL_optstring(L, 1, "cloud_sprite.png");
  lua_pushboolean(L, GameCtxAPI::ctx.cloud.export_pixels(path));
  return 1;
}

// volumetric_fog([on]) -> on. The ray-marched fog drawn over the scene.
static int l_volumetric_fog(lua_State* L) {
  if (lua_gettop(L) >= 1)
    GameCtxAPI::ctx.v_fog.enabled = lua_toboolean(L, 1);
  lua_pushboolean(L, GameCtxAPI::ctx.v_fog.enabled);
  return 1;
}

// particles([count]) -> count. Get or set how many tumbling triangles are drawn (0 hides them).
static int l_particles(lua_State* L) {
  auto& ps = GameCtxAPI::ctx.particles;
  if (lua_gettop(L) >= 1) {
    ps.count = (int)luaL_checkinteger(L, 1);
    if (ps.count < 0)
      ps.count = 0;
    ps.respawn();
  }
  lua_pushinteger(L, ps.count);
  return 1;
}

// ---- binding table ----
// Single source of truth for what this game exposes. help() prints it; register_lua_bindings()
// registers it with the VM. `help` and `print` are provided by LuaAPI itself.
inline const LuaAPI::Binding BINDINGS[] = {
    // --- discovery ---
    {"entities", l_entities, "entities()", "list live entities: index, model, position, traits"},
    {"traits", l_traits, "traits()", "list traits: name, doc, where declared"},
    {"models", l_models, "models()", "list loaded model names"},
    {"entity_count", l_entity_count, "entity_count()", "number of live entities"},
    {"model_count", l_model_count, "model_count()", "number of loaded models"},
    // --- models ---
    {"load_model", l_load_model, "load_model(path, [name])", "load a .glb/.obj; name defaults to the file stem"},
    {"load_primitive", l_load_primitive, "load_primitive(name, type, [a], [b], [c])",
     "type: cube sphere cylinder plane torus knot cone; a b c are dims/segments"},
    {"color", l_color, "color(model_name, r, g, b)", "tint a model's diffuse color (0-255)"},
    // --- entities ---
    {"spawn", l_spawn, "spawn(model_name, [x], [y], [z], [scale]) -> index",
     "spawn an entity; the returned index is what every other call takes"},
    {"spawn_child", l_spawn_child, "spawn_child(parent_index, model_name, [x], [y], [z], [scale])",
     "spawn attached to a parent entity"},
    {"clear", l_clear, "clear()", "remove all entities (indices reset)"},
    {"load_level", l_load_level, "load_level(file_name)",
     "wipe the scene and run assets/level_file/<file_name> at the start of the next frame"},
    {"point_light", l_point_light, "point_light([x], [y], [z]) -> index",
     "spawn a draggable point light (shadow cube, deferred shading, fog scattering)"},
    {"set_text", l_set_text, "set_text(index, text) -> bool",
     "set the entity's log_text (shown by hover_card and is_text)"},
    {"set_flag", l_set_flag, "set_flag(index, flag, bool)",
     "flags: is_draggable is_highlightable"},
    // --- traits ---
    {"trait_add", l_trait_add, "trait_add(index, trait_name) -> bool",
     "attach a trait; false if the index or the name is unknown (see traits())"},
    {"trait_rm", l_trait_rm, "trait_rm(index, trait_name) -> bool", "detach a trait"},
    // --- animation ---
    {"register_animation", l_register_animation, "register_animation(name, dir_path, frame_duration)",
     "register a frame-sequence animation from a directory of images"},
    {"spawn_animation", l_spawn_animation, "spawn_animation(anim_name, x, y, z, [scale], [looping])",
     "spawn a 2d animation entity at a position"},
    {"set_click_animation", l_set_click_animation, "set_click_animation(anim_name | nil)",
     "play this animation wherever the mouse clicks"},
    // --- groups ---
    {"init_group", l_init_group, "init_group(group_name, head_index)",
     "make an entity the head of a group (groups: seed_deck)"},
    {"add_to_group", l_add_to_group, "add_to_group(index, group_name)", "link an entity into a group"},
    // --- lighting (entities need the "three_point_lit" trait) ---
    {"light_scheme", l_light_scheme, "light_scheme([name]) -> name",
     "get/set the three-point scheme: Studio Neutral, Warm Key / Cool Fill, Cool Key / Warm Fill, Golden Hour, Moonlight, Overcast Soft, Forest"},
    {"light_intensity", l_light_intensity, "light_intensity([x]) | light_intensity(light, [x]) -> x",
     "get/set master intensity, or one light's: key fill rim ambient"},
    // --- particles ---
    // --- effects ---
    {"sun", l_sun, "sun([x, y, z]) -> x, y, z", "get/set the world-space sun the glints reflect"},
    {"glints", l_glints, "glints([\"gpu\"|\"cpu\"]) -> visible, mode",
     "glint count from the last frame; optionally switch the compute path"},
    {"glint_check", l_glint_check, "glint_check() -> max_px_error, mismatches",
     "run the compute shader and the CPU path on the same frame; -1 if no GPU"},
    {"particles", l_particles, "particles([count]) -> count",
     "how many tumbling triangle particles are drawn (one instanced call); 0 hides them"},
    {"shimmer_donut", l_shimmer_donut, "shimmer_donut([on]) -> on, splats, ...",
     "the first pixelated donut (screen-fixed grid, shimmers), drawn beside the current one for comparison"},
    {"shimmer_donut_grass", l_shimmer_donut_grass, "shimmer_donut_grass([on], [baked_path]) -> on",
     "grass under the shimmer donut: a copy of the grass as set up now (baked squares), moved under it"},
    {"is_web", l_is_web, "is_web() -> bool", "true in the browser build"},
    {"shimmer_donut_baked", l_shimmer_donut_baked, "shimmer_donut_baked([path]) -> path",
     "the splat file the web build draws the shimmer donut from"},
    {"shimmer_donut_bake_save", l_shimmer_donut_bake_save, "shimmer_donut_bake_save() -> bytes",
     "desktop: save the shimmer donut's splats and its grass quads for the web build"},
    {"shimmer_donut_param", l_shimmer_donut_param, "shimmer_donut_param([name], [value]) -> value",
     "get/set one of its settings; the names are cloud_param's (pixel_size, dither, ramp_per_fragment, ...)"},
    {"cloud", l_cloud, "cloud([on]) -> on, splats, quads, bakes, update_ms, sheet_frames",
     "splat cloud: compute-shader SDF placing instanced spheres (desktop only); splats is last frame's count"},
    {"cloud_box", l_cloud_box, "cloud_box([x, y, z, [hx, hy, hz]]) -> x, y, z, hx, hy, hz",
     "centre and half extent of the box the cloud fills"},
    {"cloud_param", l_cloud_param, "cloud_param([name], [value]) -> value",
     "get/set one cloud setting (seed, blobs, cell_size, noise_amount, ...); no arguments lists the names"},
    {"cloud_ramp", l_cloud_ramp, "cloud_ramp([r, g, b, ...]) -> steps",
     "colour ramp of the pixelated cloud, dark to light, up to 8 colours (see cloud_param(\"pixelate\", true))"},
    {"grass", l_grass, "grass([on]) -> on, splats, quads, bakes, update_ms, sheet_frames",
     "SDF grass tufts, splatted and pixelated the same way as the cloud (a second splat system, shape 2)"},
    {"grass_box", l_grass_box, "grass_box([x, y, z, [hx, hy, hz]]) -> x, y, z, hx, hy, hz",
     "centre and half extent of the grass box; tufts stand on its bottom face, inside a circle"},
    {"grass_param", l_grass_param, "grass_param([name], [value]) -> value",
     "get/set one grass setting: the cloud_param names (tuft_height, tuft_spacing, noise_amount = sway, ...)"},
    {"grass_ramp", l_grass_ramp, "grass_ramp([r, g, b, ...]) -> steps",
     "colour ramp of the pixelated grass, roots to tips, up to 8 colours"},
    {"cloud_baked", l_cloud_baked, "cloud_baked([path]) -> path, frames, quads",
     "the baked quad file the cloud is drawn from on the web (and on desktop with cloud_param(\"use_baked\", true))"},
    {"grass_baked", l_grass_baked, "grass_baked([path]) -> path, frames, quads", "the same for the grass"},
    {"cloud_bake_save", l_cloud_bake_save, "cloud_bake_save([path]) -> bytes",
     "desktop: save the cloud's baked quads (still or whole sprite sheet) to its baked file"},
    {"grass_bake_save", l_grass_bake_save, "grass_bake_save([path]) -> bytes", "the same for the grass"},
    {"cloud_capture", l_cloud_capture, "cloud_capture()",
     "pixelated cloud in pixel_mode 1 (capture camera): sample the grid again from the camera's position"},
    {"cloud_export", l_cloud_export, "cloud_export([path]) -> ok",
     "save the pixelated cloud's low-resolution image as a PNG (default cloud_sprite.png)"},
    // --- camera ---
    {"camera", l_camera, "camera([x, y, z, [tx, ty, tz]]) -> pos, target",
     "get or set the camera position and look-at target"},
    // --- output ---
    {"screenshot", l_screenshot, "screenshot([path]) -> path", "save a PNG of the next frame (default screenshot.png)"},
    {"depth_view", l_depth_view, "depth_view([on], [far]) -> on, far",
     "dev: draw linear scene depth (black near, white at `far` units) instead of the color layers"},
    {"dof", l_dof, "dof([on], [focus], [strength], [max_radius]) -> on, focus, strength, max_radius",
     "depth-of-field blur: radius_px = |depth - focus| * strength, clamped to max_radius"},
    {"dof_focus", l_dof_focus, "dof_focus(index) -> focus", "set the blur focus to an entity's view depth"},
    {"dof_show_radius", l_dof_show_radius, "dof_show_radius([on]) -> on",
     "dev: draw the blur radius as gray (black = in focus) instead of the blurred scene"},
    {"fog", l_fog, "fog([on], [start], [density], [max]) -> on, start, density, max",
     "atmospheric fog: alpha = 1 - exp(-(depth - start) * density), capped at max, tinted over the frame"},
    {"fog_color", l_fog_color, "fog_color([r, g, b]) -> r, g, b", "get/set the fog tint (0-255)"},
    {"volumetric_fog", l_volumetric_fog, "volumetric_fog([on]) -> on", "switch the ray-marched volumetric fog"},
    {"fog_sky", l_fog_sky, "fog_sky([on]) -> on", "also tint pixels where nothing was drawn"},
    {"bloom", l_bloom, "bloom([on], [intensity], [radius], [passes]) -> on, intensity, radius, passes",
     "glow around entities with the bloom trait (and the hovered one); radius in half-res texels"},
    {"bloom_show_source", l_bloom_show_source, "bloom_show_source([on]) -> on",
     "debug: show the depth-masked bloom source instead of the frame"},
    {"bloom_color", l_bloom_color, "bloom_color(index, [r, g, b]) -> r, g, b",
     "what a bloom entity emits: its texture times this color (0-255), default white"},
    {"console_print", l_console_print, "console_print(msg)", "print a single string to the game console"},
};

/// Call after LuaAPI::init(). Registers every binding and the help text around the list.
inline void register_lua_bindings() {
  LuaAPI::help_header = "Lua API (entity indices are 0-based spawn order; `entities()` shows them)";
  LuaAPI::help_footer =
      "Also: any registered console command (`help` alone lists them in-game), and plain Lua.\n"
      "Try: traits()  models()  entities()  help(\"spawn\")";
  for (const auto& b : BINDINGS)
    LuaAPI::register_fn(b.name, b.fn, b.sig, b.doc);
}

} // namespace EntityDemoLua
