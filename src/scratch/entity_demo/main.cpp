#if 0
cd "$(dirname "$0")/../../.."
cmake --build build --target entity_demo && ./build/entity_demo
exit
#endif

// ============================================================================
// TRAIT API
// ============================================================================

#include "traits_api.hpp"

// ============================================================================
// INCLUDES
// ============================================================================
#include "../../mylibs/animation_registry.hpp"
#include "../../mylibs/game_console_api.hpp"
#include "../../mylibs/ilist.hpp"     // I think I named this ilist for intrusive list
#include "../../mylibs/lua_api.hpp"   // VM core, game-agnostic
#include "../../mylibs/lua_imgui.hpp" // Lua history window
#include "../../mylibs/model_api.hpp"
#include "../../mylibs/normal_map_utils.hpp"
#include "../../mylibs/render_api.hpp"
#include "../../mylibs/splat_cloud.hpp"
#include "../../mylibs/triangle_particles.hpp"
#include "shaders.c" // GLSL strings for the point-light shadow capture
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <imgui.h>
#include <raylib.h>
#include <raymath.h>
#include <rlImGui.h>

// ============================================================================
// Unset Sentinel Helpers
// - used to detect unset values
// ============================================================================

template <typename T> constexpr T make_unset() {
  std::array<unsigned char, sizeof(T)> bytes{};
  for (auto& b : bytes)
    b = 0xAB;
  return std::bit_cast<T>(bytes);
}

template <typename T> constexpr bool is_unset(const T& val) {
  auto bytes = std::bit_cast<std::array<unsigned char, sizeof(T)>>(val);
  for (auto b : bytes)
    if (b != 0xAB)
      return false;
  return true;
}

// ============================================================================
// Enum for ordering draw calls
// ============================================================================
enum class RenderLayerEnum { RENDER_LAYER_0, RENDER_LAYER_1, RENDER_LAYER_2, RENDER_LAYER_3 };

// ============================================================================
// Trait Name Defines
// ============================================================================

// Traits are not listed here. They are declared with DECLARE_TRAIT(...) next to the code that
// first needed them and collected into gen/entity_traits.gen.hpp by tools/gen_traits.py.

// Model-name sentinel for entities that draw without a model (2d animations, labels).
inline constexpr const char* NO_MODEL_NAME = "no-model";

// ============================================================================
// Groups
// ============================================================================
enum GroupId { group_seed_deck, num_groups };

// debug names, indexed by GroupId. add a name per enum group.
inline const char* group_names[num_groups] = {"seed_deck"};

struct group_info {
  thing_ref parent = thing_ref::get_nil_ref();
  thing_ref next = thing_ref::get_nil_ref();
};

// ============================================================================
// Entity
// ============================================================================

/** @brief Build a fixed-size char buffer from a literal, for struct member defaults. */
template <size_t N> constexpr std::array<char, N> text_buf(const char* s) {
  std::array<char, N> a{};
  for (size_t i = 0; i + 1 < N && s[i]; i++)
    a[i] = s[i];
  return a;
}

struct Entity : thing_base {
  const char* _debug_name = "default_name";
  ModelInstance model;
  Vector3 position = make_unset<Vector3>();
  Vector3 parent_offset = make_unset<Vector3>();
  Vector3 rotation = make_unset<Vector3>();
  RenderLayerEnum render_layer = RenderLayerEnum::RENDER_LAYER_0;
  float scale = make_unset<float>();

  // action velocity
  float push_distance = make_unset<float>();

  // entity velocity
  Vector3 velocity = make_unset<Vector3>(); // when something hits something with an unset velocity
                                            // should stop and list the colission velocity

  struct {
    uint8_t is_collidable : 1;
    uint8_t is_highlightable : 1;
    uint8_t is_draggable : 1;
  } flags = {};

  RenderTraits render;
  Color bloom_color = WHITE; // what a BLOOM entity emits: its texture times this (see bloom())
  float life_time = make_unset<float>();

  thing_ref spawner = make_unset<thing_ref>();
  // free-form text on the entity. shown by IS_TEXT labels and HOVER_CARD. the default is
  // deliberately loud so a card that was never given text says exactly where it came from.
  std::array<char, 128> log_text = text_buf<128>("log_text: Entity struct default (nobody set me)");

  // animation
  int animation_id = -1;
  float animation_start_time = 0.0f;
  float animation_speed = 1.0f;

  // intrusive group membership, indexed by GroupId. groups[g] is this entity's
  // ring-node for group g. orthogonal to spawner/parent_offset.
  group_info groups[num_groups] = {};

  TraitBits traits; // generated, see gen/entity_traits.gen.hpp
  /** @brief Implicit conversion to ModelInstance reference. */
  operator ModelInstance&() { return model; }

  int gx = 0, gy = 0; // grid cell (seed-deck members)
};

constexpr size_t MAX_ENTITIES = 1000;
using EntityList = things_list<Entity, MAX_ENTITIES>;

#include <algorithm>
#include <unordered_set>

using Pair = std::pair<thing_ref, thing_ref>;

namespace std {
template <> struct hash<thing_ref> {
  /** @brief Hash a thing_ref by combining kind, index, and generation ID. */
  size_t operator()(const thing_ref& r) const {
    size_t h = std::hash<int>{}((int)r.kind);
    h ^= std::hash<int>{}(r.idx) << 1;
    h ^= std::hash<int>{}(r.gen_id) << 2;
    return h;
  }
};
template <> struct hash<Pair> {
  /** @brief Hash a pair of thing_refs for use in collision pair sets. */
  size_t operator()(const Pair& p) const {
    size_t h = std::hash<thing_ref>{}(p.first);
    h ^= std::hash<thing_ref>{}(p.second) << 1;
    return h;
  }
};
} // namespace std

// ============================================================================
// GameCtxAPI
// ============================================================================

#include "non_entitys.c" // every non-entity (three-point lighting, fog, sun, sun glints): the one include for them

namespace GameCtxAPI { // TODO: this namespace is annoying. now that I look at it with fresh eyes.
// I could not find the update via the outline. it was hidden

struct FrameCtx {
  Vector2 mouse = {};
  Ray mouse_ray = {};
  struct RayHit {
    thing_ref ref;
    float distance;
  };
  std::vector<RayHit> under_mouse;
  std::unordered_set<Pair> collision_pairs;
  std::vector<thing_ref> hovered;
  std::unordered_set<thing_ref> dragging;
};

struct FrameBuffer {
  FrameCtx current_frame;
  FrameCtx previous_frame;

  /** @brief Rotate frames: move current to previous and reset current. */
  void advance() {
    previous_frame = std::move(current_frame);
    current_frame = FrameCtx{};
  }

  /** @brief Get the current frame context. */
  FrameCtx& current() { return current_frame; }
  /** @brief Get the previous frame context (read-only). */
  const FrameCtx& previous() const { return previous_frame; }
};

/** @brief The view every level starts from. */
inline Camera3D default_camera() {
  return {
      .position = {5.0f, 5.0f, 5.0f},
      .target = {0.0f, 0.0f, 0.0f},
      .up = {0.0f, 1.0f, 0.0f},
      .fovy = 45.0f,
      .projection = CAMERA_PERSPECTIVE,
  };
}

// Level files: Lua scripts that build a scene. See load_pending_level().
inline constexpr const char* LEVEL_DIR = "assets/level_file"; // desktop_only/ in it is not in the web build
inline constexpr const char* DEFAULT_LEVEL = "donut.lua"; // on the web its cloud and grass come from assets/baked

/// Point lights: settings, per-frame status, and the shadow cubes and G-buffer textures other
/// passes read (the fog marches through the cubes). Lives in State as ctx.point_lights. The pass
/// that fills it is in update() (update.c); the lights themselves are POINT_LIGHT entities.
struct PointLights {
  // ---- settings ----
  bool shading = true;          // deferred shading: the point lights are added onto the frame
  Color color = {255, 236, 200, 255};
  float intensity = 1.5f;
  float spec_strength = 0.25f;
  float spec_power = 32.0f;
  float radius = 8.0f;          // effective radius: nothing farther from a light is lit or tinted
  bool marker = true;           // show each light's small sphere; while shown it can be dragged
  bool debug = false;           // debug: everything the focused light reaches is drawn solid red
  bool deferred = false;        // debug tint as one screen-space pass from the camera depth
  float debug_bias = 0.015f;    // world units of slack in the shadow-cube compare
  float tint = 1.0f;            // debug tint intensity: 0 = regular color, 1 = solid red
  int focus = 0;                // which light the cube preview and the debug tint show
  float shadow_preview_range = 10.0f; // world units mapped to white in the preview

  // ---- per-frame status ----
  int count = 0;              // lights whose cube was filled this frame
  bool shadow_ok = false;     // the cube + FBO were created
  bool shadow_drawn = false;  // the shadow pass ran this frame
  bool gbuffer_drawn = false; // the G-buffer was filled this frame

  // ---- GPU objects other passes read ----
  unsigned int cubes[MAX_POINT_LIGHTS] = {}; // one shadow cube per light, created when first needed
  Vector3 positions[MAX_POINT_LIGHTS] = {};  // where each cube was last filled from
  float shadow_far = 25.0f;                  // far plane the cubes are rendered with
  RenderTexture2D shadow_preview = {0};      // RGBA8 sheet of the six cube faces: +X -X +Y / -Y +Z -Z
  Texture2D gbuffer_normal_tex = {0};        // G-buffer targets, for the ImGui thumbnails
  Texture2D gbuffer_albedo_tex = {0};
};

struct State {
  EntityList entities;
  Camera3D camera = default_camera();
  thing_ref selected;
  Color highlight_color = YELLOW;
  Color selection_color = ORANGE;

  struct {
    float fade_time_sec = 5.0f;
  } log_layout;

  int click_2d_animation = -1; // animation id to spawn on click (-1 = none)
  float click_anim_speed = 1.0f;
  float click_anim_scale = 1.0f;

  FrameBuffer frame_buffer;

  // ---- intrusive groups: head/anchor entity per group (nil => group inactive) ----
  thing_ref group_heads[num_groups] = {};

  // ---- turn state ----
  int turn = 0;
  int seeds_per_turn = 1;

  // ---- volumetric fog settings and per-frame status ----
  VFog v_fog;

  // ---- point lights: settings, status, shadow cubes ----
  PointLights point_lights;

  // ---- three-point lighting: the scheme, light values and shaders lit geometry is drawn with ----
  ThreePointLight::three_point_lighting_data three_point;

  // ---- the sun: a world position other things react to ----
  sun_data sun;

  // ---- tumbling triangle particles, one instanced draw, lit by the three-point lighting ----
  TriangleParticles::System particles;

  // ---- sun glints: sprites on the particles that mirror the sun at the camera ----
  sun_glints_data sun_glints;

  // ---- levels ----
  std::string current_level; // file name in LEVEL_DIR of the level that is loaded
  std::string pending_level; // set to request a level; frame() applies it (load_pending_level)
};

inline State ctx; // Im not using a namspace becuse namespaces broke my reflection scripts
// when parsing they want structs

// ---- ground platform: one flat slab lit by the three-point shader, with a procedural
// noise normal map so the key/fill/rim colors read across the surface ----
inline Model ground = {0}; // TODO: should be put on entity_things
inline Texture2D ground_normal_map = {0};
inline constexpr float GROUND_SIZE = 60.0f;
inline constexpr float GROUND_THICKNESS = 0.4f;
inline constexpr float GROUND_TOP_Y = -0.1f; // same height the old tiles sat at

inline void init_ground() { // TODO: move things like this into procedural_assets.c
  Mesh slab = GenMeshCube(GROUND_SIZE, GROUND_THICKNESS, GROUND_SIZE);
  GenMeshTangents(&slab); // the normal map needs a tangent frame
  ground = LoadModelFromMesh(slab);
  ground_normal_map = NormalMapUtils::make_noise_normal_map(1024, 0.9f);
  ground.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = Color{76, 78, 86, 255};
  ground.materials[0].maps[MATERIAL_MAP_NORMAL].texture = ground_normal_map;
}

// TODO:: this should be in the state ctx so I dont have to chase down when reloading level.
// should be an arena.

inline SplatCloud::System cloud; // compute-shader SDF cloud drawn as instanced spheres; level state
inline SplatCloud::System grass; // the same system with shape 2 (grass tufts); set up by a level

inline void unload_ground() {
  ground.materials[0].maps[MATERIAL_MAP_NORMAL].texture = Texture2D{0}; // owned below
  UnloadTexture(ground_normal_map);
  UnloadModel(ground);
}

#include "entity_groups.hpp"

/**
 * @brief Get the first hovered entity ref from the current frame.
 * @return The hovered entity ref, or nil if nothing is hovered.
 */
inline thing_ref get_hovered() {
  auto& hovered = ctx.frame_buffer.current().hovered;
  return hovered.empty() ? thing_ref::get_nil_ref() : hovered.front();
}

/**
 * @brief Depth of a world point along the camera's view axis (what the depth buffer stores),
 * not the Euclidean distance. Used to put the depth-of-field focus on an entity.
 */
inline float view_depth_of(Vector3 p) {
  Vector3 fwd = Vector3Normalize(Vector3Subtract(ctx.camera.target, ctx.camera.position));
  return Vector3DotProduct(Vector3Subtract(p, ctx.camera.position), fwd);
}

/**
 * @brief Draw a small screen-space card next to the mouse: entity name + its log_text.
 * raylib only (no ImGui) so it renders identically in the web build.
 */
inline void draw_hover_card(const Entity& e, Vector2 mouse) {
  const int font = 18, pad = 6, gap = 4;
  const char* head = e.model.valid() ? e.model.name : e._debug_name;
  const char* body = e.log_text.data();
  int w = std::max(MeasureText(head, font), MeasureText(body, font)) + pad * 2;
  int h = font * 2 + gap + pad * 2;
  float x = mouse.x + 16, y = mouse.y + 16;
  if (x + w > GetScreenWidth())
    x = mouse.x - 16 - w;
  if (y + h > GetScreenHeight())
    y = mouse.y - 16 - h;
  Rectangle r = {x, y, (float)w, (float)h};
  DrawRectangleRec(r, Fade(BLACK, 0.75f));
  DrawRectangleLinesEx(r, 1.0f, ctx.highlight_color);
  DrawText(head, (int)x + pad, (int)y + pad, font, ctx.highlight_color);
  DrawText(body, (int)x + pad, (int)y + pad + font + gap, font, RAYWHITE);
}

/**
 * @brief Spawn a floating text label entity in the world.
 * @param text The text to display.
 * @param spawner Optional parent entity the label follows.
 */
inline void spawn_label(const char* text, thing_ref spawner = thing_ref::get_nil_ref()) {
  Entity ent = {};
  snprintf(ent.log_text.data(), ent.log_text.size(), "%s", text);
  ent.life_time = ctx.log_layout.fade_time_sec;
  ent._debug_name = "log_text";
  ent.spawner = spawner;
  // ent.parent_offset = {0, 1.5f, 0};
  thing_ref ref = ctx.entities.add(ent);
  ADD_TRAIT(ctx.entities[ref], IS_TEXT);
}

/**
 * @brief Compute the world-space bounding box for an entity.
 * @param e The entity to compute the bounding box for.
 * @return The axis-aligned bounding box in world space.
 */
inline BoundingBox compute_world_bbox(const Entity& e) {
  BoundingBox local = {{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
  if (e.model.valid()) {
    Model* m = ModelAPI::get(e.model.name);
    if (m)
      local = GetModelBoundingBox(*m);
  }
  BoundingBox world;
  world.min = Vector3Add(Vector3Scale(local.min, e.scale), e.position);
  world.max = Vector3Add(Vector3Scale(local.max, e.scale), e.position);
  return world;
}

/**
 * @brief Build the world transform matrix for an entity.
 * @param e The entity.
 * @param s Override scale; uses entity scale if <= 0.
 * @return Combined scale * rotation * translateon matrix.
 */
inline Matrix entity_transform(const Entity& e, float s = 0) {
  if (s <= 0)
    s = e.scale;
  return MatrixMultiply(MatrixMultiply(MatrixScale(s, s, s), MatrixRotateXYZ(e.rotation)),
                        MatrixTranslate(e.position.x, e.position.y, e.position.z));
}

/**
 * @brief Draw a model with all meshes overridden to a single color.
 * @param name Name of the model in ModelAPI.
 * @param transform World transform matrix.
 * @param color Color override for all mesh materials.
 */
inline void draw_model_colored(const char* name, Matrix transform, Color color) {
  Model* model = ModelAPI::get(name);
  if (!model)
    return;
  for (int i = 0; i < model->meshCount; i++) {
    Material mat = model->materials[model->meshMaterial[i]];
    Color original = mat.maps[MATERIAL_MAP_DIFFUSE].color;
    mat.maps[MATERIAL_MAP_DIFFUSE].color = color;
    DrawMesh(model->meshes[i], mat, transform);
    mat.maps[MATERIAL_MAP_DIFFUSE].color = original;
  }
}

/**
 * @brief DrawBillboard
 * @param name Name of the model in ModelAPI.
 * @param transform World transform matrix.
 * @param color Color override for all mesh materials.
 */

inline void draw_model_billboard(const char* name, Vector3 position, float size, Color tint) {
  Model* model = ModelAPI::get(name);
  if (!model)
    return;

  int mat_idx = model->meshMaterial[0];
  Texture2D tex = model->materials[mat_idx].maps[MATERIAL_MAP_DIFFUSE].texture;
  Rectangle source = {0, 0, (float)tex.width, (float)tex.height};
  Vector2 sz = {size, size};
  Vector2 origin = {size * 0.5f, size * 0.5f}; // center pivot

  // camera's right cross forward = true up relative to view
  Vector3 forward = Vector3Normalize(Vector3Subtract(ctx.camera.target, ctx.camera.position));
  Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, ctx.camera.up));
  Vector3 cam_up = Vector3CrossProduct(right, forward);

  DrawBillboardPro(ctx.camera, tex, source, position, cam_up, sz, origin, 0.0f, tint);
}

/**
 * @brief Draw a model using its original materials.
 * @param name Name of the model in ModelAPI.
 * @param transform World transform matrix.
 */
inline void draw_model_normal(const char* name, Matrix transform) {
  Model* model = ModelAPI::get(name);
  if (!model)
    return;
  for (int i = 0; i < model->meshCount; i++) {
    DrawMesh(model->meshes[i], model->materials[model->meshMaterial[i]], transform);
  }
}

/**
 * @brief Count the number of live entities.
 * @return The current entity count.
 */
inline size_t entity_count() {
  size_t count = 0;
  for (auto& e : ctx.entities) {
    (void)e;
    count++;
  }
  return count;
}

// ---- spawning ----
struct SpawnArgs {
  std::string model_name;
  Vector3 pos = {0, 0, 0};
  float scale = 1.0f;
  float life_time = INFINITY;
  thing_ref spawner = thing_ref::get_nil_ref();
  const char* debug_name = "default_name";
  float push_distance = make_unset<float>();
};

/**
 * @brief Spawn a new entity from the given arguments.
 * @param args Spawn configuration (model, position, scale, etc.).
 * @return Reference to the spawned entity, or nil on failure.
 */
inline thing_ref spawn(const SpawnArgs& args) {
  bool no_model = (args.model_name == NO_MODEL_NAME);
  ModelInstance inst = no_model ? ModelInstance{} : ModelAPI::instance(args.model_name);

  if (!no_model && !inst.valid())
    return {};
  Entity ent = {};
  ent.model = inst;
  ent.position = args.pos;
  ent.scale = args.scale;
  ent.life_time = args.life_time;
  ent.spawner = args.spawner;
  ent._debug_name = args.debug_name;

  if (args.push_distance != make_unset<float>()) {
    ent.push_distance = args.push_distance;
  }

  if (args.spawner != thing_ref::get_nil_ref()) {
    Entity& parent = ctx.entities[args.spawner];
    if (parent)
      ent.parent_offset = Vector3Subtract(args.pos, parent.position);
  }

  ent.flags.is_highlightable = 1;
  ent.flags.is_collidable = 1;

  thing_ref ref = ctx.entities.add(ent);

  return ref;
}

/**
 * @brief Remove all entities and clear the selection.
 */
inline void clear_entities() {
  // clear(), not remove() one by one: slots are handed out from 0 again, so a script that
  // addresses entities by spawn order (seeds.lua) still works after a wipe
  ctx.entities.clear();
  ctx.selected = thing_ref::get_nil_ref();
}

// ---- collision / pair handling ----
/**
 * @brief Test AABB collision between two entities.
 * @param a First entity.
 * @param b Second entity.
 * @return True if their world bounding boxes overlap.
 */
inline bool collides(const Entity& a, const Entity& b) {
  BoundingBox ba = compute_world_bbox(a);
  BoundingBox bb = compute_world_bbox(b);
  return CheckCollisionBoxes(ba, bb);
}

/**
 * @brief Update an entity's position, respecting grid alignment and parent offset.
 * @param ref Reference to the entity.
 * @param pos New desired world position.
 */
inline void entity_update_position(thing_ref ref, Vector3 pos) {
  auto& e = ctx.entities[ref];
  if (!e)
    return;

  DECLARE_TRAIT(IS_GRID_ALIGNED, "position snaps to integer x/z whenever it moves");
  if (HAS_TRAIT(e, IS_GRID_ALIGNED)) {
    pos.x = roundf(pos.x);
    pos.z = roundf(pos.z);
  }

  if (e.spawner != thing_ref::get_nil_ref()) {
    auto& parent = ctx.entities[e.spawner];
    if (parent)
      e.parent_offset = Vector3Subtract(pos, parent.position);
  }

  e.position = pos;
}

/**
 * @brief Handle a newly detected collision between two entities.
 *
 * Processes pickup collection and cross-slash hit reactions.
 * Ignores pairs where one entity spawned the other.
 *
 * @param a First colliding entity.
 * @param b Second colliding entity.
 */
inline void handle_pair(Entity& a, Entity& b) {

  // chidren can't collide with their parents
  if (a.spawner == b.this_ref() || b.spawner == a.this_ref()) {
    return;
  }

  DECLARE_TRAIT(CROSS_SLASH_HITBOX,
                "short-lived hitbox spawned by a cross slash; hits what it touches");
  if (HAS_TRAIT(a, CROSS_SLASH_HITBOX) && HAS_TRAIT(b, CROSS_SLASH_HITBOX)) {
    return;
  }

  // if a has push distance and b is pushable, set b's velocity from the action
  DECLARE_TRAIT(IS_PUSHABLE, "takes velocity from pushes and from moving entities that hit it");
  if (!is_unset(a.push_distance) && HAS_TRAIT(b, IS_PUSHABLE)) {
    Vector3 dir = Vector3Subtract(b.position, a.position);
    dir.y = 0;
    float len = Vector3Length(dir);
    if (len > 0.001f) {
      dir = Vector3Scale(dir, 1.0f / len);
      b.velocity = Vector3Scale(dir, a.push_distance);
    }
  }

  DECLARE_TRAIT(WSAD, "player: moves with WASD, can pick things up and cross slash");
  DECLARE_TRAIT(PICKUP, "collected (removed) when a WSAD entity touches it");
  if (HAS_TRAIT(a, WSAD) && HAS_TRAIT(b, PICKUP)) {
    GameConsoleAPI::print(std::string("Picked up ") + (b.model.valid() ? b.model.name : "???"));
    spawn_label(TextFormat("Picked up %s", b.model.valid() ? b.model.name : "???"));
    ctx.entities.remove(b.this_ref());
  }

  if (HAS_TRAIT(a, CROSS_SLASH_HITBOX)) {
    GameConsoleAPI::print(std::string("cross slash hit ") +
                          (b.model.valid() ? b.model.name : "???"));
    spawn_label(TextFormat("cross slash hit %s", b.model.valid() ? b.model.name : "???"),
                a.this_ref());
    TraceLog(LOG_INFO, "cross slash hit %s", b._debug_name);
  }

  // moving entity hits a stationary entity
  if (!is_unset(a.velocity) && is_unset(b.velocity)) {
    float speed = Vector3Length(a.velocity);
    spawn_label(TextFormat("hit %s (%.1f)", b.model.valid() ? b.model.name : "???", speed),
                a.this_ref());

    if (HAS_TRAIT(b, IS_PUSHABLE)) {
      // transfer velocity to b
      b.velocity = a.velocity;
    }
    // a stops
    a.velocity = make_unset<Vector3>();
  }
}

/** @brief Make `anchor` the head of group `gid` as an empty ring (next -> self). */
inline void group_set_head(GroupId gid, thing_ref anchor) {
  auto& a = ctx.entities[anchor];
  if (!a)
    return;
  ctx.group_heads[gid] = anchor;
  a.groups[gid].parent = anchor; // head owns itself
  a.groups[gid].next = anchor;   // empty ring points at the head
}

/** @brief Insert `child` just after the head of group `gid`. */
inline void group_push_front(GroupId gid, thing_ref child) {
  thing_ref head = ctx.group_heads[gid];
  auto& h = ctx.entities[head];
  auto& c = ctx.entities[child];
  if (!h || !c)
    return;
  c.groups[gid].parent = head;
  c.groups[gid].next = h.groups[gid].next; // old first
  h.groups[gid].next = child;              // child is new first
}

/** @brief Remove and return the first member of group `gid`, or nil if empty. */
inline thing_ref group_pop_front(GroupId gid) {
  thing_ref head = ctx.group_heads[gid];
  auto& h = ctx.entities[head];
  if (!h)
    return thing_ref::get_nil_ref();
  thing_ref first = h.groups[gid].next;
  if (first == head)
    return thing_ref::get_nil_ref(); // empty ring
  auto& f = ctx.entities[first];
  if (!f)
    return thing_ref::get_nil_ref();
  h.groups[gid].next = f.groups[gid].next; // unlink
  f.groups[gid].next = thing_ref::get_nil_ref();
  f.groups[gid].parent = thing_ref::get_nil_ref();
  return first;
}

/** @brief Comma-joined list of groups `e` belongs to, for the debug UI ("-" if none). */
inline std::string debug_entity_groups(Entity& e) {
  std::string out;
  for (int g = 0; g < num_groups; g++) {
    if (e.groups[g].parent == thing_ref::get_nil_ref())
      continue; // not in this group
    if (!out.empty())
      out += ",";
    out += group_names[g];
    if (ctx.group_heads[g] == e.this_ref())
      out += "(head)";
  }
  return out.empty() ? "-" : out;
}

// point-light shadow capture: the state is ctx.point_lights (struct PointLights)
inline constexpr int SHADOW_SIZE = 1024;        // cube face size in px
inline constexpr int SHADOW_PREVIEW_TILE = 128; // preview sheet is 3x2 tiles


/// A point light entity: small draggable marker sphere, POINT_LIGHT + BLOOM (drawn unlit in the
/// light color; a light is not shaded by the point lights).
inline thing_ref spawn_point_light(Vector3 pos) {
  ModelAPI::load("point_light", GenMeshSphere(0.12f, 12, 12));
  thing_ref light = spawn({.model_name = "point_light", .pos = pos, .debug_name = "point_light"});
  if (auto& e = ctx.entities[light]) {
    e.flags.is_collidable = 0;
    e.bloom_color = ctx.point_lights.color;
    ADD_TRAIT(e, POINT_LIGHT);
    ADD_TRAIT(e, BLOOM);
  }
  return light;
}

// Game logic is not engine code, so the web build leaves it out: there the three entry points
// the engine calls are empty. The game's traits still exist (they are generated from the source
// files, not from what is compiled), they just have no rules behind them.
#if defined(__EMSCRIPTEN__)
inline void game_reset() {}
inline void game_update() {}
inline void game_control_panel() {}
#else
#include "game.c" // game_update(), unity-build style: part of this translation unit
#endif

// ============================================================================
// Levels
// ============================================================================

/** @brief Ask for a level (a file name in LEVEL_DIR). It is loaded at the start of the next frame. */
inline void request_level(const std::string& name) { ctx.pending_level = name; }

/**
 * @brief Throw away everything a level built, so the next one starts from nothing.
 *
 * Only call this from load_pending_level(): it restarts the Lua VM and removes every entity, so
 * it must not run inside a Lua call or while a panel holds a reference to an entity.
 * Engine and view settings (fog, bloom, depth of field, particles, light scheme) are not level
 * state and are left alone.
 */
inline void reset_level() {
  clear_entities(); // also clears the selection. refs are generational, so stale ones resolve to nil
  ctx.frame_buffer = FrameBuffer{}; // hover, drag and collision pairs of the old scene
  for (auto& head : ctx.group_heads)
    head = thing_ref::get_nil_ref();
  ctx.turn = 0;
  ctx.seeds_per_turn = 1;
  ctx.click_2d_animation = -1;
  ctx.click_anim_speed = 1.0f;
  ctx.click_anim_scale = 1.0f;
  ctx.camera = default_camera();
  grass.reset();
  cloud.reset(); // a level turns the cloud on if it wants one

  game_reset();

  // a fresh VM: the old level's globals and functions are gone. The binding list survives
  // shutdown(), so init() registers every function again.
  LuaAPI::shutdown();
  LuaAPI::init();

  // after the entities, which held instances of these. load_primitive() is a no-op for a name
  // that exists, so keeping them would hand one level's meshes and tints to the next.
  ModelAPI::unload_all();
}

/**
 * @brief Apply a requested level: reset, then run its Lua file. frame() calls this once per
 *        frame before update(), the one point where nothing is in the middle of using the scene.
 */
inline void load_pending_level() {
  if (ctx.pending_level.empty())
    return;
  std::string name = std::move(ctx.pending_level);
  ctx.pending_level.clear();

  reset_level();
  ctx.current_level = name;
  bool ok = LuaAPI::run_file(std::string(LEVEL_DIR) + "/" + name);
  GameConsoleAPI::print((ok ? "level loaded: " : "level failed, scene is partial: ") + name);
  TraceLog(ok ? LOG_INFO : LOG_WARNING, "level: %s %s", name.c_str(), ok ? "loaded" : "FAILED");
}

/**
 * @brief The *.lua files under LEVEL_DIR, sorted, as paths relative to it (what request_level()
 *        takes). Subfolders are included: LEVEL_DIR/desktop_only holds the levels the web build
 *        leaves out (see game_embed_files in CMakeLists.txt), so there they are simply not listed.
 */
inline std::vector<std::string> list_levels() {
  std::vector<std::string> names;
  FilePathList files = LoadDirectoryFilesEx(LEVEL_DIR, ".lua", true);
  const size_t prefix = std::string(LEVEL_DIR).size() + 1;
  for (unsigned int i = 0; i < files.count; i++) {
    std::string path = files.paths[i];
    std::replace(path.begin(), path.end(), '\\', '/');
    names.push_back(path.size() > prefix ? path.substr(prefix) : path);
  }
  UnloadDirectoryFiles(files);
  std::sort(names.begin(), names.end());
  return names;
}

#include "trait_systems.c" // every trait system (loops over entities by trait): the one include for them

#include "update.c" // update(), unity-build style: part of this translation unit

/**
 * @brief Draw the ImGui debug panels: scene inspector, entity list,
 *        selected entity properties, trait registry, and game console.
 */
inline bool show_lua_history = false; // toggled from the Scene panel's dev tools

inline void draw_imgui() {
  rlImGuiBegin();
  if (ImGui::Begin("Scene")) {

    //
    // scene counts header
    //

    ImGui::Text("Entities: %zu", entity_count());
    ImGui::Text("Models: %zu", ModelAPI::count());
    ImGui::Separator();

    //
    // level: pick a file from LEVEL_DIR and load it. Load only files a request; the wipe and the
    // load happen at the start of the next frame (load_pending_level), not in the middle of
    // this panel.
    //

    if (ImGui::CollapsingHeader("Level", ImGuiTreeNodeFlags_DefaultOpen)) {
      static std::vector<std::string> levels = list_levels();
      static std::string picked = ctx.current_level;
      ImGui::Text("Loaded: %s", ctx.current_level.empty() ? "(none)" : ctx.current_level.c_str());
      ImGui::SetNextItemWidth(200);
      if (ImGui::BeginCombo("##level", picked.empty() ? "(pick a level)" : picked.c_str())) {
        levels = list_levels(); // rescan each time the list opens, so new files show up
        for (const auto& name : levels) {
          if (ImGui::Selectable(name.c_str(), name == picked))
            picked = name;
        }
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      ImGui::BeginDisabled(picked.empty());
      if (ImGui::Button(picked == ctx.current_level ? "Reload" : "Load"))
        request_level(picked);
      ImGui::EndDisabled();
      if (levels.empty())
        ImGui::TextDisabled("no .lua files in %s", LEVEL_DIR);
    }

    //
    // dev tools
    //

    if (ImGui::Button(show_lua_history ? "Hide Lua history" : "Show Lua history"))
      show_lua_history = !show_lua_history;
    ImGui::SameLine();
    if (ImGui::Button(GameConsoleAPI::visible() ? "Hide console" : "Show console (~)"))
      GameConsoleAPI::toggle_visible();
    if (RenderAPI::depth_available()) {
      ImGui::Checkbox("Depth view", &RenderAPI::depth_view);
      if (RenderAPI::depth_view) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160);
        ImGui::SliderFloat("far (white)", &RenderAPI::depth_vis_far, 2.0f, 200.0f, "%.0f");
      }
    } else {
      ImGui::TextDisabled("Depth view: not available (needs desktop depth textures)");
    }
    if (RenderAPI::dof_available()) {
      ImGui::Checkbox("Depth blur", &RenderAPI::dof_enabled);
      if (RenderAPI::dof_enabled) {
        ImGui::SameLine();
        ImGui::Checkbox("show radius", &RenderAPI::dof_show_radius);
        ImGui::SameLine();
        if (ImGui::Button("Focus selected")) {
          if (auto& sel = ctx.entities[ctx.selected])
            RenderAPI::dof_focus = view_depth_of(sel.position);
        }
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("focus (units)", &RenderAPI::dof_focus, 0.5f, 100.0f, "%.1f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("strength (px/unit)", &RenderAPI::dof_strength, 0.0f, 20.0f, "%.1f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("max radius (px)", &RenderAPI::dof_max_radius, 1.0f, 32.0f, "%.0f");
      }
    }
    if (RenderAPI::fog_available()) {
      ImGui::Checkbox("Fog", &RenderAPI::fog_enabled);
      if (RenderAPI::fog_enabled) {
        ImGui::SameLine();
        ImGui::Checkbox("tint sky", &RenderAPI::fog_sky);
        float fc[3] = {RenderAPI::fog_color.r / 255.0f, RenderAPI::fog_color.g / 255.0f,
                       RenderAPI::fog_color.b / 255.0f};
        ImGui::SetNextItemWidth(200);
        if (ImGui::ColorEdit3("fog color", fc))
          RenderAPI::fog_color = {(unsigned char)(fc[0] * 255.0f), (unsigned char)(fc[1] * 255.0f),
                                  (unsigned char)(fc[2] * 255.0f), 255};
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("fog start (units)", &RenderAPI::fog_start, 0.0f, 100.0f, "%.1f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("fog density", &RenderAPI::fog_density, 0.0f, 0.5f, "%.3f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("fog max", &RenderAPI::fog_max, 0.0f, 1.0f, "%.2f");
      }
    }
    if (RenderAPI::bloom_available()) {
      ImGui::Checkbox("Bloom", &RenderAPI::bloom_enabled);
      if (RenderAPI::bloom_enabled) {
        ImGui::SameLine();
        ImGui::Checkbox("show source", &RenderAPI::bloom_show_source);
        ImGui::SameLine();
        ImGui::TextDisabled("(hovered item + entities with the bloom trait)");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("bloom intensity", &RenderAPI::bloom_intensity, 0.0f, 4.0f, "%.2f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("bloom radius", &RenderAPI::bloom_radius, 0.5f, 4.0f, "%.1f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderInt("blur passes", &RenderAPI::bloom_passes, 1, 6);
      }
    }
    ImGui::Separator();

    //
    // point light: deferred shading from the first POINT_LIGHT entity, plus the debug tint
    //

    if (ImGui::CollapsingHeader("Point Light", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (!ctx.point_lights.shadow_ok) {
        ImGui::TextDisabled("unavailable");
      } else if (!ctx.point_lights.shadow_drawn) {
        ImGui::TextDisabled("no point light (add the point_light trait to an entity)");
      } else {
        int light_i = 0;
        for (auto& e :
             ctx.entities) { // the first MAX_POINT_LIGHTS point lights are the ones in use
          if (!HAS_TRAIT(e, POINT_LIGHT))
            continue;
          ImGui::PushID(light_i);
          ImGui::SetNextItemWidth(200);
          ImGui::DragFloat3(TextFormat("light %d position%s", light_i,
                                       light_i >= MAX_POINT_LIGHTS ? " (unused)" : ""),
                            &e.position.x, 0.05f);
          ImGui::PopID();
          light_i++;
        }
        if (light_i < MAX_POINT_LIGHTS) {
          if (ImGui::Button(TextFormat("add point light (%d / %d)", light_i, MAX_POINT_LIGHTS))) {
            float ang = (float)light_i * 2.4f; // spread new lights around the middle
            spawn_point_light({cosf(ang) * 3.0f, 2.0f, sinf(ang) * 3.0f});
          }
        } else {
          ImGui::TextDisabled("%d / %d point lights", light_i, MAX_POINT_LIGHTS);
        }
        if (ctx.point_lights.count > 1) {
          ImGui::SetNextItemWidth(200);
          ImGui::SliderInt("light shown in cube preview / debug tint", &ctx.point_lights.focus, 0,
                           ctx.point_lights.count - 1);
        }
        ImGui::Checkbox("show light marker (viewable + draggable)", &ctx.point_lights.marker);
        ImGui::Checkbox("shading (deferred)", &ctx.point_lights.shading);
        float lc[3] = {ctx.point_lights.color.r / 255.0f, ctx.point_lights.color.g / 255.0f,
                       ctx.point_lights.color.b / 255.0f};
        ImGui::SetNextItemWidth(200);
        if (ImGui::ColorEdit3("light color", lc))
          ctx.point_lights.color = {(unsigned char)(lc[0] * 255.0f), (unsigned char)(lc[1] * 255.0f),
                               (unsigned char)(lc[2] * 255.0f), 255};
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("light intensity", &ctx.point_lights.intensity, 0.0f, 6.0f, "%.2f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("effective radius (units)", &ctx.point_lights.radius, 0.5f, 25.0f, "%.1f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("shadow bias (units)", &ctx.point_lights.debug_bias, 0.0f, 0.2f, "%.3f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("highlight strength", &ctx.point_lights.spec_strength, 0.0f, 2.0f, "%.2f");
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("highlight tightness", &ctx.point_lights.spec_power, 2.0f, 128.0f, "%.0f");
        ImGui::Checkbox("debug: tint point-lit red", &ctx.point_lights.debug);
        if (ctx.point_lights.debug) {
          ImGui::SameLine();
          ImGui::Checkbox("deferred (from camera depth)", &ctx.point_lights.deferred);
          ImGui::SetNextItemWidth(200);
          ImGui::SliderFloat("tint intensity", &ctx.point_lights.tint, 0.0f, 1.0f, "%.2f");
        }
      }
    }

    //
    // volumetric fog: marched fBm noise, lit by the point lights through their shadow cubes
    //

    vfog_imgui(ctx.v_fog, ctx); // non_entitys/vfog.c

    //
    // render buffers: every off-screen target, and whether the last frame drew into it
    //

    if (ImGui::CollapsingHeader("Render Buffers", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (!ctx.point_lights.shadow_ok) {
        ImGui::TextDisabled("point_shadow cube: unavailable");
      } else if (!ctx.point_lights.shadow_drawn) {
        ImGui::TextDisabled(
            "point_shadow cube: no point light (add the point_light trait to an entity)");
      } else {
        ImGui::TextUnformatted("point_shadow cube (dark = near the light, white = nothing)");
        rlImGuiImageRenderTexture(&ctx.point_lights.shadow_preview);
        ImGui::SetNextItemWidth(200);
        ImGui::SliderFloat("preview range (units)", &ctx.point_lights.shadow_preview_range, 1.0f, 25.0f, "%.0f");
        if (ctx.point_lights.gbuffer_drawn) {
          ImGui::TextUnformatted("G-buffer: normal (normal map applied) | surface color");
          int tw = 300, th = tw * ctx.point_lights.gbuffer_normal_tex.height / ctx.point_lights.gbuffer_normal_tex.width;
          Rectangle flip = {0, 0, (float)ctx.point_lights.gbuffer_normal_tex.width,
                            (float)-ctx.point_lights.gbuffer_normal_tex.height};
          rlImGuiImageRect(&ctx.point_lights.gbuffer_normal_tex, tw, th, flip);
          ImGui::SameLine();
          rlImGuiImageRect(&ctx.point_lights.gbuffer_albedo_tex, tw, th, flip);
        }
      }
      auto buffers = RenderAPI::buffer_list();
      buffers.push_back(
          {TextFormat("point_shadow x%d", ctx.point_lights.count > 0 ? ctx.point_lights.count : 1),
           "one cube map (6 faces) per point light: distance from the light to the shadow casters",
           ctx.point_lights.shadow_ok ? 1u : 0u, SHADOW_SIZE, SHADOW_SIZE, "R32F cube x6", false, ctx.point_lights.shadow_drawn});
      buffers.push_back(
          {"gbuffer_normal", "deferred point light: world normal (normal map applied) + depth",
           ctx.point_lights.shadow_ok ? 1u : 0u, GetScreenWidth(), GetScreenHeight(), "RGBA8", true, ctx.point_lights.gbuffer_drawn});
      buffers.push_back({"gbuffer_albedo", "deferred point light: surface color",
                         ctx.point_lights.shadow_ok ? 1u : 0u, GetScreenWidth(), GetScreenHeight(), "RGBA8", false,
                         ctx.point_lights.gbuffer_drawn});
      int drawn_count = 0;
      for (auto& b : buffers)
        drawn_count += b.drawn ? 1 : 0;
      ImGui::Text("Drawn this frame: %d / %zu", drawn_count, buffers.size());
      if (ImGui::BeginTable("render_buffers", 5,
                            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("#");
        ImGui::TableSetupColumn("buffer");
        ImGui::TableSetupColumn("drawn");
        ImGui::TableSetupColumn("size");
        ImGui::TableSetupColumn("format");
        ImGui::TableHeadersRow();
        for (int i = 0; i < (int)buffers.size(); i++) {
          auto& b = buffers[i];
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::Text("%d", i);
          ImGui::TableNextColumn();
          if (b.drawn)
            ImGui::TextUnformatted(b.name);
          else
            ImGui::TextDisabled("%s", b.name);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s (fbo %u)", b.role, b.fbo);
          ImGui::TableNextColumn();
          if (b.fbo == 0)
            ImGui::TextDisabled("n/a");
          else if (b.drawn)
            ImGui::TextColored({0.4f, 1.0f, 0.4f, 1.0f}, "yes");
          else
            ImGui::TextDisabled("-");
          ImGui::TableNextColumn();
          if (b.fbo)
            ImGui::Text("%dx%d", b.width, b.height);
          ImGui::TableNextColumn();
          if (b.fbo)
            ImGui::Text("%s%s", b.format, b.depth_tex ? " + depth" : "");
        }
        ImGui::EndTable();
      }
    }

    //
    // model spawn list
    //

    if (ImGui::CollapsingHeader("Models", ImGuiTreeNodeFlags_DefaultOpen)) {
      for (const auto& name : ModelAPI::names()) {
        if (ImGui::Button(name.c_str()))
          spawn(SpawnArgs{.model_name = name});
        ImGui::SameLine();
        ImGui::Text("(click to spawn)");
      }
    }

    //
    // entity selectable list
    //

    if (ImGui::CollapsingHeader("Entities", ImGuiTreeNodeFlags_DefaultOpen)) {
      int idx = 0;
      for (auto& e : ctx.entities) {
        ImGui::PushID(idx);
        std::string traits_str = TraitAPI::debug_entity(e);
        std::string groups_str = debug_entity_groups(e);
        bool is_selected = (e.this_ref() == ctx.selected);
        if (ImGui::Selectable(TextFormat("%d: %s [%s] {%s}", idx,
                                         e.model.valid() ? e.model.name : "---", traits_str.c_str(),
                                         groups_str.c_str()),
                              is_selected)) {
          ctx.selected = e.this_ref();
        }
        ImGui::PopID();
        idx++;
      }
    }

    //
    // selected entity properties
    //

    if (auto& sel = ctx.entities[ctx.selected]) {
      ImGui::Separator();
      ImGui::Text("Selected: %s", sel.model.valid() ? sel.model.name : "---");
      ImGui::Text("Traits: %s", TraitAPI::debug_entity(sel).c_str());
      ImGui::Text("Groups: %s", debug_entity_groups(sel).c_str());
      ImGui::DragFloat3("Position", &sel.position.x, 0.1f);
      ImGui::DragFloat3("Rotation", &sel.rotation.x, 0.01f);
      ImGui::DragFloat("Scale", &sel.scale, 0.1f, 0.1f, 10.0f);
      ImGui::Separator();
      bool visible = sel.render.visible;
      if (ImGui::Checkbox("Visible", &visible))
        sel.render.visible = visible;
      ImGui::InputText("log_text", sel.log_text.data(), sel.log_text.size());
      if (HAS_TRAIT(sel, BLOOM)) {
        float bc[3] = {sel.bloom_color.r / 255.0f, sel.bloom_color.g / 255.0f,
                       sel.bloom_color.b / 255.0f};
        ImGui::SetNextItemWidth(200);
        if (ImGui::ColorEdit3("bloom color", bc))
          sel.bloom_color = {(unsigned char)(bc[0] * 255.0f), (unsigned char)(bc[1] * 255.0f),
                             (unsigned char)(bc[2] * 255.0f), 255};
      }
      if (ImGui::TreeNodeEx("Traits", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& t : TRAIT_INFO) {
          bool on = TraitAPI::has(sel, t.id);
          if (ImGui::Checkbox(t.name, &on)) {
            if (on)
              TraitAPI::apply(sel, t.id);
            else
              TraitAPI::remove(sel, t.id);
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\n%s:%d", t.doc, t.file, t.line);
        }
        ImGui::TreePop();
      }
      ImGui::Separator();
      if (ImGui::Button("Delete")) {
        ctx.entities.remove(ctx.selected);
        ctx.selected = thing_ref::get_nil_ref();
      }
    }

    //
    // three-point lighting (global scheme shared by every entity with the trait)
    //

    if (ImGui::CollapsingHeader("Particles")) {
      ctx.particles.draw_imgui();
    }

    if (ImGui::CollapsingHeader("Sun Glints", ImGuiTreeNodeFlags_DefaultOpen)) {
      sun_imgui(ctx);         // non_entitys/sun.c
      sun_glints_imgui(ctx);  // non_entitys/sun_glints.c
    }

    if (ImGui::CollapsingHeader("Splat Cloud")) {
      cloud.draw_imgui();
    }

    if (ImGui::CollapsingHeader("Splat Grass")) {
      ImGui::PushID("splat_grass");
      grass.draw_imgui();
      ImGui::PopID();
    }

    if (ImGui::CollapsingHeader("Three-Point Lighting", ImGuiTreeNodeFlags_DefaultOpen)) {
      ThreePointLight::draw_imgui(ctx.three_point);
      int lit_count = 0;
      for (auto& e : ctx.entities)
        if (HAS_TRAIT(e, THREE_POINT_LIT))
          lit_count++;
      ImGui::Text("Lit entities: %d / %zu", lit_count, entity_count());
      if (ImGui::Button("Apply to all")) {
        for (auto& e : ctx.entities)
          ADD_TRAIT(e, THREE_POINT_LIT);
      }
      ImGui::SameLine();
      if (ImGui::Button("Remove from all")) {
        for (auto& e : ctx.entities)
          RM_TRAIT(e, THREE_POINT_LIT);
      }
      int light_count = 0;
      for (auto& e : ctx.entities)
        if (HAS_TRAIT(e, POINT_LIGHT))
          light_count++;
      ImGui::Text("Point lights: %d (up to 6 are used)", light_count);
      int caster_count = 0;
      for (auto& e : ctx.entities)
        if (HAS_TRAIT(e, CASTS_SHADOW))
          caster_count++;
      ImGui::Text("Shadow casters: %d / %zu", caster_count, entity_count());
      if (ImGui::Button("All cast shadows")) {
        for (auto& e : ctx.entities)
          ADD_TRAIT(e, CASTS_SHADOW);
      }
      ImGui::SameLine();
      if (ImGui::Button("None cast shadows")) {
        for (auto& e : ctx.entities)
          RM_TRAIT(e, CASTS_SHADOW);
      }
    }

    //
    // trait registry view
    //

    if (ImGui::CollapsingHeader("Trait Registry")) {
      ImGui::TextUnformatted(TraitAPI::debug_registered().c_str());
    }

    //
    // click animation picker
    // NOTE: generated coments here are wrong, there is only one animation

    if (ImGui::CollapsingHeader("Click Animation", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ctx.click_2d_animation >= 0) {
        const auto* def = AnimationRegistry::get(ctx.click_2d_animation);
        ImGui::Text("Active: %s", def ? def->name.c_str() : "???");
        if (ImGui::Button("Disable"))
          ctx.click_2d_animation = -1;
      } else {
        ImGui::Text("Active: none");
        // list registered animations to pick from
        for (int i = 0; i < (int)AnimationRegistry::animations.size(); i++) {
          if (ImGui::Button(AnimationRegistry::animations[i].name.c_str()))
            ctx.click_2d_animation = i;
          ImGui::SameLine();
          ImGui::Text("(%d frames)", (int)AnimationRegistry::animations[i].frames.size());
        }
      }
      ImGui::DragFloat("Speed", &ctx.click_anim_speed, 0.1f, 0.1f, 10.0f);
      ImGui::DragFloat("Size", &ctx.click_anim_scale, 0.1f, 0.1f, 10.0f);
    }
  }
  ImGui::End();

  //
  // game panel (game.c)
  //

  game_control_panel();

  //
  // game console + frame end
  //

  GameConsoleAPI::draw_imgui();
  LuaImGui::draw_history(&show_lua_history);
  rlImGuiEnd();
}

// ============================================================================
// CRPG camera -- WASD pans along the ground, right-drag orbits the target
// (Baldur's Gate-style). Drop-in replacement for UpdateCamera(.., CAMERA_FREE).
// ============================================================================
inline void update_crpg_camera(Camera3D& cam) {
  float dt = GetFrameTime();

  // tweakables
  const float pan_speed = 10.0f;   // world units / second
  const float orbit_sens = 0.005f; // radians / pixel of mouse drag

  //
  // WASD pan: slide camera + target together across the ground plane
  //
  Vector3 forward = Vector3Subtract(cam.target, cam.position);
  forward.y = 0.0f;
  forward = Vector3Normalize(forward);
  Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, {0.0f, 1.0f, 0.0f}));

  Vector3 move = {0.0f, 0.0f, 0.0f};
  if (IsKeyDown(KEY_W))
    move = Vector3Add(move, forward);
  if (IsKeyDown(KEY_S))
    move = Vector3Subtract(move, forward);
  if (IsKeyDown(KEY_D))
    move = Vector3Add(move, right);
  if (IsKeyDown(KEY_A))
    move = Vector3Subtract(move, right);
  if (Vector3Length(move) > 0.0f) {
    move = Vector3Scale(Vector3Normalize(move), pan_speed * dt);
    cam.position = Vector3Add(cam.position, move);
    cam.target = Vector3Add(cam.target, move);
  }

  //
  // right-drag orbit: rotate camera around the target (yaw + clamped pitch)
  //
  if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && !ImGui::GetIO().WantCaptureMouse) {
    Vector2 d = GetMouseDelta();
    Vector3 offset = Vector3Subtract(cam.position, cam.target);
    float radius = Vector3Length(offset);

    float yaw = atan2f(offset.x, offset.z) - d.x * orbit_sens;
    float pitch = asinf(offset.y / radius) - d.y * orbit_sens;

    // clamp pitch: stay above ground, below straight-down (no pole flip)
    const float pitch_min = 0.05f; // ~3 deg above horizon
    const float pitch_max = 1.45f; // ~83 deg, near top-down
    if (pitch < pitch_min)
      pitch = pitch_min;
    if (pitch > pitch_max)
      pitch = pitch_max;

    offset.x = radius * cosf(pitch) * sinf(yaw);
    offset.y = radius * sinf(pitch);
    offset.z = radius * cosf(pitch) * cosf(yaw);
    cam.position = Vector3Add(cam.target, offset);
  }
}

} // namespace GameCtxAPI

#include "traits.inc"

#include "my_gltf_utils.hpp"

// ============================================================================
// Lua bindings (game-specific; the VM core and viewer are included at the top)
// ============================================================================
#include "../../mylibs/lua_remote_api.hpp"
#include "lua_bindings.inc"
#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif
#include <cstdlib>

#include "cmds.inc"

// ============================================================================
// Main
// ============================================================================
/**
 * @brief Application entry point. Initializes window, ImGui, rendering, Lua,
 *        registers traits, runs the main loop, and cleans up on exit.
 */
/// One iteration of the game loop. Desktop calls it from a while loop; the web build
/// hands it to the browser via emscripten_set_main_loop.
static void frame() {
  LuaRemote::poll(); // run any Lua sent from an external console, on the main thread
  GameCtxAPI::load_pending_level(); // a level requested last frame (button, load_level()) is applied here

  if (IsKeyPressed(KEY_GRAVE))
    GameConsoleAPI::toggle_visible();

  if (!GameConsoleAPI::visible())
    GameCtxAPI::update_crpg_camera(GameCtxAPI::ctx.camera);

  BeginDrawing();
  ClearBackground(DARKGRAY);
  GameCtxAPI::update();
  GameCtxAPI::draw_imgui();
  DrawFPS(10, 10);
  EntityDemoLua::take_pending_screenshot();
  EndDrawing();
}

int main() {
  InitWindow(1280, 720, "Entity Spawner");
  SetTargetFPS(60);
  rlImGuiSetup(true);
  RenderAPI::init();
  ThreePointLight::init(GameCtxAPI::ctx.three_point);
  GameCtxAPI::init_ground();
  GameCtxAPI::ctx.particles.init();
  sun_glints_init(GameCtxAPI::ctx.sun_glints);

  LuaAPI::set_log([](const std::string& m) { GameConsoleAPI::print(m); });
  LuaAPI::init();
  EntityDemoLua::register_lua_bindings();

  // in-game console: anything that is not a registered command is evaluated as Lua,
  // and "lua <code>" forces Lua evaluation explicitly
  GameConsoleAPI::fallback() = [](const std::string& code) { return LuaAPI::eval(code); };

  // remote Lua console on localhost (override port with ENTITY_DEMO_LUA_PORT, 0 disables)
  {
    int port = LuaRemote::DEFAULT_PORT;
    if (const char* env = std::getenv("ENTITY_DEMO_LUA_PORT"))
      port = std::atoi(env);
    if (port > 0)
      LuaRemote::start([](const std::string& code) { return LuaAPI::eval(code); },
                       [](const std::string& msg) { GameConsoleAPI::print(msg); }, port);
  }

  // Traits themselves are generated (gen/entity_traits.gen.hpp); only behaviour hooks are wired
  // here.
  TraitAPI::set_hooks(TraitId::WSAD, wsad_init, wsad_update);
  TraitAPI::set_hooks(TraitId::PICKUP, pickup_init, pickup_update);
  TraitAPI::set_hooks(TraitId::CROSS_SLASH_HITBOX, pickup_init, pickup_update);
  TraitAPI::set_hooks(TraitId::IS_ANIMATION, animation_init, animation_update);

  GameConsoleAPI::print("Press ~ for console.");

  // this should become an arg the to main loop,
  // then in each lua file I could just run the lua file

  GameCtxAPI::request_level(GameCtxAPI::DEFAULT_LEVEL); // loaded by the first frame()

#if defined(__EMSCRIPTEN__)
  // the browser owns the loop: it calls frame() once per animation frame and never
  // returns here, so the teardown below only runs on desktop
  emscripten_set_main_loop(frame, 0, 1);
#else
  while (!WindowShouldClose())
    frame();
#endif

  LuaRemote::stop();
  LuaAPI::shutdown();
  GameCtxAPI::clear_entities();
  AnimationRegistry::unload_all();
  sun_glints_unload(GameCtxAPI::ctx.sun_glints);
  GameCtxAPI::cloud.unload();
  GameCtxAPI::grass.unload();
  GameCtxAPI::ctx.particles.unload();
  GameCtxAPI::unload_ground();
  ThreePointLight::shutdown(GameCtxAPI::ctx.three_point);
  RenderAPI::shutdown();
  ModelAPI::unload_all();
  rlImGuiShutdown();
  CloseWindow();
  return 0;
}
