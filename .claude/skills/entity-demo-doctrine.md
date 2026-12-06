---
description: The organisation rules ("doctrine") for src/scratch/entity_demo - non-entities, trait systems, ctx concepts. Use before adding, moving or refactoring any code in src/scratch/entity_demo, or when asked to apply the doctrine or convert a unit from the doctrine queue.
user_invocable: true
---

# entity_demo doctrine

Before changing code under `src/scratch/entity_demo/`:

1. Read `src/scratch/entity_demo/DOCTRINE.md` in full. It is short and it is the rule set.
2. Read the two reference files it names: `non_entitys/sun_glints.c` (a non-entity that reacts
   to other things on the context) and `trait_systems/base_models.c` (a trait system).
3. If the task is a unit from `src/scratch/entity_demo/DOCTRINE_QUEUE.md`, follow the
   "Converting one unit" steps at the end of `DOCTRINE.md`.

## The gate

```bash
python3 tools/doctrine_check.py baseline   # before starting: record screenshots of the current build
python3 tools/doctrine_check.py check      # after: builds, lints, tests, runtime comparison
```

`check` must exit 0 before a unit is called done. `--no-web` and `--no-runtime` skip the slow
parts while iterating; the final run uses neither.

## Things that are easy to get wrong

- The function takes the game context and a concept; it does not reach for the global `ctx`, and
  the caller does not hand-fill a struct of inputs.
- Concepts use exact types: `std::same_as<decltype(T::member), Type>`.
- A move is a move: bodies unchanged, no behaviour change.
- The running game belongs to the user. Tests launch their own instance on port 7791
  (`GameEngine(port=7791)` in `src/scratch/entity_demo/lua_console.py`), never 7777.
- Run `mylibs_tests` with `-tce="*visual*"` or it hangs.
- Do not commit `imgui.ini` or `src/scratch/entity_demo/entity_demo.desktop`.
