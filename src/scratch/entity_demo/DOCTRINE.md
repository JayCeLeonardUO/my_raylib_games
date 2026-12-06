# entity_demo doctrine

How code in `src/scratch/entity_demo/` is organised. Each rule names the code that set it, so
the example can be read next to the rule. `tools/doctrine_check.py` enforces what can be checked
mechanically; `DOCTRINE_QUEUE.md` lists what has not been converted yet.

## 1. Three levels

- **Core** is how entities exist at all: the lifetime sweep, the position update, collision,
  picking, dragging, walking a group. It acts on every entity, or on the one under the mouse, and
  no trait selects what it acts on. It is nearer the thing-ref library than any feature. **Core
  stays in `update()`**; it is not moved anywhere.
- A **trait system** is an add-on on top of the core: it acts on the entities a trait selects.
  Examples: drawing `BLOOM` entities into the bloom layer, capturing shadows for `POINT_LIGHT` and
  `CASTS_SHADOW` entities, `system_draw_base_models(ctx)`.
- A **non-entity** is something there is exactly one of. It is a data struct on the game context
  (`State`, the global `ctx`) that other code reacts to. Examples: `ctx.v_fog`, `ctx.three_point`,
  `ctx.sun`, `ctx.sun_glints`.

The tests, applied literally:

- Trait system: the code decides which entities to act on with `HAS_TRAIT`. If no trait picks
  the entities, it is not a trait system, however much it looks like "a loop over entities".
- Non-entity: it exists once and runs once per frame regardless of entities. Three-point lighting
  is a non-entity even though entities are drawn with it: it is data, and the ground, the
  particles and the entity draw all react to it.
- Anything else in `update()` is core, or input handling, and stays.

**When code does not fit a level, the classification is wrong, not the rule.** Do not widen a
rule to make a piece fit; leave the piece where it is and say so.

## 2. Where they live

- `non_entitys/<name>.c`, all included from `non_entitys.c` (file scope, above `namespace GameCtxAPI`).
- `trait_systems/<what>.c`, all included from `trait_systems.c` (inside `namespace GameCtxAPI`,
  just above `update.c`).
- `main.cpp` includes only the two aggregate files, never a member file. A new piece is one
  `#include` line in the aggregate.
- These are unity-build files: C++ despite the `.c` extension, never compiled on their own.

## 3. Data lives on `ctx`

- No loose `inline` globals in `main.cpp` and no `static` locals in `update()` for state.
  It goes in a struct that is a member of `State`.
- Data structs are data only: fields with defaults, no methods. New ones are named `<name>_data`
  (`sun_data`, `sun_glints_data`, `three_point_lighting_data`).
- A type that already lives in `src/mylibs/` (particles, splat cloud) stays there; only its
  instance moves onto `ctx`.

## 4. Signatures

- A non-entity's functions are `<name>_<verb>`: `vfog_draw`, `sun_glints_update`, `sun_imgui`.
  - One that touches only its own struct takes that struct: `sun_glints_init(sun_glints_data& d)`.
  - One that reads anything else takes the game context: `sun_glints_update(SunGlintsCtx auto& ctx)`.
- A trait system is `system_<verb>_<what>(ctx)` and takes only the game context. The `system_`
  prefix comes first so all of them sort and grep together.
- Nothing reaches for the global `ctx` from inside `non_entitys/` or `trait_systems/`. The caller
  (`update()`, `draw_imgui()`, `main()`, a Lua binding) passes it in.
- That includes the helpers a piece calls. A helper in `main.cpp` that reads the global `ctx`
  (as `draw_model_billboard` read `ctx.camera`) is a hidden dependency: the concept would not
  show it. Give the helper the thing as an explicit parameter, pass it from every caller, and
  list the field in the concept. This signature change is the one edit allowed alongside a move
  (rule 8); the helper's body otherwise stays as it is.

## 5. Concepts state the dependencies

Every function that takes the game context is constrained by a concept that lists each field it
reads, with exact types:

```cpp
template <typename T>
concept SunGlintsCtx =
    std::same_as<decltype(T::sun_glints), sun_glints_data> &&
    HasSun<T> &&                                                       // what is mirrored
    std::same_as<decltype(T::particles), TriangleParticles::System> && // what mirrors it
    std::same_as<decltype(T::camera), Camera3D>;                       // who sees it
```

- A concept for one member is `Has<Thing>` (`HasSun`, `HasThreePoint`); one for a function's whole
  need is `<What>Ctx` (`SunGlintsCtx`, `BaseModelsCtx`). Compose them with `&&`.
- Use `std::same_as<decltype(T::member), Type>`, not `convertible_to`: the member must be exactly
  that type.
- Each line of the concept gets a comment saying what the field is used for.
- Do not hand-fill an inputs struct at the call site. The context is the input.

## 6. A piece does its own gating

`update()` does not check a piece's `enabled` flag, and does not fetch the screen size or camera
for it. The function returns early itself and reads what it needs from the context.
(`sun_draw_marker(ctx)` checks `show_marker`; `sun_glints_update(ctx)` checks `enabled`.)

Layer set-up (`RenderAPI::layer_start`, `ThreePointLight::begin_frame`) stays in `update()`: it
decides the order, the pieces draw into whatever layer is current.

## 7. Traits are declared where they are first used

`DECLARE_TRAIT` moves with the code that uses the trait. The generated table in
`gen/entity_traits.gen.hpp` (from `tools/gen_traits.py`) is the index of who uses what.

## 8. Moves are moves

- A function body moves unchanged. No behaviour change rides along with a reorganisation; if
  something looks wrong, note it in the queue file instead.
- The one exception is rule 4's: a helper that reached for the global `ctx` gains a parameter.
- When a whole file moves, use `git mv`.
- Update every comment that names the old location.

## 9. File header

Each file under `non_entitys/` and `trait_systems/` starts with a comment saying what it is, what
it reads and writes, how it is called, and the unity-build note. See `non_entitys/sun_glints.c`
and `trait_systems/base_models.c`.

## 10. Game logic is not engine code

- `game.c` is compiled out of the web build; its three entry points are empty there.
- Levels that only make sense on desktop live in `assets/level_file/desktop_only/`, which the web
  build does not embed.
- `src/mylibs/lua_api.hpp` stays game-agnostic; bindings live in `lua_bindings.inc`.

## Converting one unit

1. Read the queue entry and the code it points at. Classify it with the rule 1 tests **before
   editing anything**. If it is core, or does not fit the level the queue gave it, stop: change
   nothing, mark the entry `[!]` and write the reason under it.
2. List every field of `ctx`, loose global and `static` the code reads or writes. Those become
   the concept. Anything not on `ctx` yet moves onto it first (rule 3).
3. Create the file with its header, the data struct if it is a non-entity, the concept and the
   function(s). Move the bodies unchanged (rule 8).
4. Add the `#include` to the aggregate file. Replace the old code with the call.
5. Update callers elsewhere: `draw_imgui()`, `main()`, `lua_bindings.inc`.
6. Shrink the allowlists in `tools/doctrine_allow.json` for every global or static removed.
7. Run `python3 tools/doctrine_check.py check`. It must pass.
8. Tick the entry in `DOCTRINE_QUEUE.md`.
