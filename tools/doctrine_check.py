#!/usr/bin/env python3
"""
doctrine_check.py -- the pass/fail gate for src/scratch/entity_demo/DOCTRINE.md.

    python3 tools/doctrine_check.py baseline            # record screenshots of the current build
    python3 tools/doctrine_check.py check               # lints, builds, tests, runtime comparison
    python3 tools/doctrine_check.py check --no-web --no-runtime   # quick, while iterating
    python3 tools/doctrine_check.py lint                # only the structure lints

Exit code 0 = pass, 1 = fail. Every failure is printed as `file:line: error: ...` or `error: ...`.

What `check` does, in order:
  1. Structure lints (text scans of the source, same spirit as tools/gen_traits.py):
       - no loose `inline` variables in main.cpp outside the allowlist
       - no non-const `static` locals in main.cpp / update.c / member files outside the allowlist
       - an allowlist entry that no longer exists is an error too, so the lists only shrink
       - a function taking the game context has a concept on that parameter
       - trait_systems/ defines only system_<verb>_<what>(<What>Ctx auto& ctx)
       - a file in trait_systems/ selects entities with HAS_TRAIT (otherwise it is core, not a system)
       - nothing under non_entitys/ or trait_systems/ uses the global ctx
       - each member file is included exactly once, from its aggregate file only
       - each member file starts with a header comment
  2. Builds: desktop entity_demo, mylibs_tests, and (unless --no-web) the web entity_demo.
  3. mylibs_tests -tce="*visual*".
  4. Runtime (unless --no-runtime): launches the desktop build on test port 7791, runs a fixed
     scene and compares screenshots with the ones `baseline` recorded. Also checks that the GPU
     and CPU glint paths agree and that the log gained no warnings.

The allowlists are in tools/doctrine_allow.json. The baseline lives in build/doctrine_baseline/
(build/ is not in git): take it on the commit before a change, check after.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
GAME = os.path.join(ROOT, "src", "scratch", "entity_demo")
ALLOW_PATH = os.path.join(ROOT, "tools", "doctrine_allow.json")
BASELINE_DIR = os.path.join(ROOT, "build", "doctrine_baseline")
TEST_PORT = 7791  # never 7777: that is the user's own running game

# mean absolute difference per channel (0..255) a screenshot may have from the baseline.
# Run-to-run noise measured on an unchanged build: up to ~0.3 with the fog off, ~1.2 with it on
# (the fog drifts with time, and labels fade).
MAX_DIFF_FOG_OFF = 0.5
MAX_DIFF_FOG_ON = 2.0
BASELINE_RUNS = 2  # the check compares with the closest of these

AGGREGATES = {"non_entitys": "non_entitys.c", "trait_systems": "trait_systems.c"}

errors = []


def err(msg, path=None, line=None):
    where = ""
    if path:
        where = os.path.relpath(path, ROOT) + (f":{line}" if line else "") + ": "
    errors.append(f"{where}error: {msg}")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def strip_comments_and_strings(line):
    """Blank out string literals and a trailing // comment so regexes only see code."""
    out = re.sub(r'"(?:[^"\\]|\\.)*"', '""', line)
    return re.sub(r"//.*$", "", out)


def member_files():
    files = []
    for folder in AGGREGATES:
        d = os.path.join(GAME, folder)
        if os.path.isdir(d):
            for name in sorted(os.listdir(d)):
                if name.endswith(".c"):
                    files.append((folder, os.path.join(d, name)))
    return files


# ---------------------------------------------------------------------------------------------
# lints
# ---------------------------------------------------------------------------------------------

LOOSE_GLOBAL_RE = re.compile(r"^inline\s+(?!constexpr\b)(?!const\b)[\w:<>,\s\*&]+?\s+\**(\w+)\s*(\[[^\]]*\])?\s*(=|;|\{)")
STATIC_LOCAL_RE = re.compile(r"^\s+static\s+(?!const\b)(?!constexpr\b)(.+?)\s*(=|;)")
CTX_PARAM_RE = re.compile(r"([\w:]+)\s+(auto|[\w:]+)\s*&\s*ctx\b")
FUNC_DEF_RE = re.compile(r"^(?:inline\s+)?[\w:<>\*&\s]+?\s+\**(\w+)\s*\(")


def lint_loose_globals(allow):
    path = os.path.join(GAME, "main.cpp")
    found = {}
    for i, raw in enumerate(read(path).split("\n"), 1):
        line = strip_comments_and_strings(raw)
        if "(" in line.split("=")[0]:
            continue  # a function
        m = LOOSE_GLOBAL_RE.match(line)
        if m:
            found[m.group(1)] = i
    found.pop("ctx", None)  # the game context itself is the one global
    allowed = set(allow.get("main_globals", []))
    for name, line in found.items():
        if name not in allowed:
            err(f"loose global `{name}`: state belongs in a struct on State (doctrine rule 3)", path, line)
    for name in sorted(allowed - set(found)):
        err(f"allowlist entry main_globals `{name}` no longer exists in main.cpp: remove it from "
            f"tools/doctrine_allow.json")


def lint_static_locals(allow):
    files = [os.path.join(GAME, "main.cpp"), os.path.join(GAME, "update.c")]
    files += [p for _, p in member_files()]
    allowed = set(allow.get("static_locals", []))
    seen = set()
    for path in files:
        rel = os.path.relpath(path, GAME)
        for i, raw in enumerate(read(path).split("\n"), 1):
            m = STATIC_LOCAL_RE.match(strip_comments_and_strings(raw))
            if not m:
                continue
            key = f"{rel}: {' '.join(m.group(1).split())}"
            seen.add(key)
            if key not in allowed:
                err(f"static local `{m.group(1).strip()}`: state belongs in a struct on State "
                    f"(doctrine rule 3)", path, i)
    for key in sorted(allowed - seen):
        err(f"allowlist entry static_locals `{key}` no longer exists: remove it from "
            f"tools/doctrine_allow.json")


def lint_members():
    concepts = set()
    for _, path in member_files():
        concepts.update(re.findall(r"^concept\s+(\w+)\s*=", read(path), re.M))

    for folder, path in member_files():
        text = read(path)
        lines = text.split("\n")
        if not lines or not lines[0].startswith("//"):
            err("file must start with a header comment (doctrine rule 9)", path, 1)

        depth = 0
        for i, raw in enumerate(lines, 1):
            line = strip_comments_and_strings(raw)

            # the game context parameter must carry a concept
            for m in CTX_PARAM_RE.finditer(line):
                before, kind = m.group(1), m.group(2)
                if kind != "auto":
                    err(f"`{kind}& ctx`: take the context as `<Concept> auto& ctx`, not a concrete "
                        f"type (doctrine rules 4, 5)", path, i)
                elif before.split("::")[-1] not in concepts:
                    err(f"`{before} auto& ctx` has no concept: constrain it with one that lists "
                        f"the fields it reads (doctrine rule 5)", path, i)

            # nothing in here reaches for the global
            if re.search(r"\bGameCtxAPI::ctx\b", line):
                err("uses the global GameCtxAPI::ctx: take the context as a parameter "
                    "(doctrine rule 4)", path, i)

            # trait systems: only system_* functions, taking exactly the context
            if folder == "trait_systems" and depth == 0:
                m = FUNC_DEF_RE.match(line)
                if m and not line.lstrip().startswith(("template", "concept", "requires", "#", "*", "/*", "//")):
                    name = m.group(1)
                    if not name.startswith("system_"):
                        err(f"`{name}`: functions in trait_systems/ are named "
                            f"system_<verb>_<what> (doctrine rule 4)", path, i)
                    elif not re.search(r"\(\s*(const\s+)?[\w:]+\s+auto\s*&\s*ctx\s*\)", line):
                        err(f"`{name}` must take exactly one parameter, the game context "
                            f"(doctrine rule 4)", path, i)
            depth += line.count("{") - line.count("}")

        # a trait system is selected by a trait (rule 1): no HAS_TRAIT, not a trait system
        if folder == "trait_systems":
            code = "\n".join(strip_comments_and_strings(l) for l in lines)
            if not re.search(r"\bHAS_TRAIT\s*\(", code):
                err("selects no trait (no HAS_TRAIT): this is not a trait system. Core entity "
                    "mechanics stay in update() (doctrine rule 1)", path, 1)

        # a file whose functions use `ctx` without receiving it is using the global
        uses_ctx = re.search(r"\bctx\s*\.", "\n".join(strip_comments_and_strings(l) for l in lines))
        takes_ctx = re.search(r"auto\s*&\s*ctx\b", text)
        if uses_ctx and not takes_ctx:
            err("uses `ctx.` but no function takes the context as a parameter (doctrine rule 4)", path, 1)


def lint_includes():
    sources = []
    for dirpath, dirnames, filenames in os.walk(GAME):
        dirnames[:] = [d for d in dirnames if d not in ("gen", "__pycache__")]
        for name in filenames:
            if name.endswith((".cpp", ".hpp", ".c", ".inc")):
                sources.append(os.path.join(dirpath, name))
    includes = {}  # included path (as written) -> [(file, line)]
    for path in sources:
        for i, raw in enumerate(read(path).split("\n"), 1):
            m = re.match(r'\s*#include\s+"([^"]+)"', raw)
            if m:
                includes.setdefault(m.group(1), []).append((path, i))

    for folder, agg in AGGREGATES.items():
        agg_path = os.path.join(GAME, agg)
        if not os.path.exists(agg_path):
            err(f"{agg} is missing (doctrine rule 2)")
            continue
        sites = includes.get(agg, [])
        if len(sites) != 1 or os.path.basename(sites[0][0]) != "main.cpp":
            err(f"{agg} must be included exactly once, from main.cpp (found {len(sites)})", agg_path)
    for folder, path in member_files():
        written = f"{folder}/{os.path.basename(path)}"
        sites = includes.get(written, [])
        agg = AGGREGATES[folder]
        if len(sites) == 0:
            err(f"not included from {agg} (doctrine rule 2)", path)
        for site, line in sites:
            if os.path.basename(site) != agg or os.path.dirname(site) != GAME:
                err(f"includes {written} directly: only {agg} may (doctrine rule 2)", site, line)
        if len(sites) > 1:
            err(f"included {len(sites)} times; once is enough", path)


def run_lints():
    allow = json.loads(read(ALLOW_PATH)) if os.path.exists(ALLOW_PATH) else {}
    lint_loose_globals(allow)
    lint_static_locals(allow)
    lint_members()
    lint_includes()


# ---------------------------------------------------------------------------------------------
# builds and tests
# ---------------------------------------------------------------------------------------------


def sh(cmd, timeout=1800):
    p = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       timeout=timeout)
    return p.returncode, p.stdout


def build(build_dir, target):
    if not os.path.isdir(os.path.join(ROOT, build_dir)):
        err(f"{build_dir}/ does not exist: configure it first (see CLAUDE.md / the emscripten-build skill)")
        return False
    code, out = sh(["cmake", "--build", build_dir, "--target", target, "-j", str(os.cpu_count() or 4)])
    if code != 0:
        shown = [l for l in out.split("\n") if "error" in l or "Error" in l][:25]
        err(f"build failed: {build_dir} {target}\n    " + "\n    ".join(shown or out.split("\n")[-15:]))
        return False
    print(f"  built {build_dir}/{target}")
    return True


def run_tests():
    try:
        code, out = sh(["./build/mylibs_tests", '-tce=*visual*'], timeout=300)
    except subprocess.TimeoutExpired:
        err("mylibs_tests timed out")
        return
    tail = [l for l in out.strip().split("\n") if "[doctest]" in l][-3:]
    if code != 0:
        err("mylibs_tests failed\n    " + "\n    ".join(tail))
    else:
        print("  " + (tail[-1] if tail else "mylibs_tests passed"))


# ---------------------------------------------------------------------------------------------
# runtime
# ---------------------------------------------------------------------------------------------


def run_scene(out_dir, tag):
    """Launch the game on the test port, run the fixed scene, save two screenshots.
    Returns {"glint_mismatches": int, "warnings": int}."""
    sys.path.insert(0, GAME)
    from lua_console import GameEngine

    os.makedirs(out_dir, exist_ok=True)
    log = os.path.join(out_dir, f"{tag}.log")
    game = GameEngine(port=TEST_PORT)
    if game.is_listening():
        raise RuntimeError(f"something is already listening on test port {TEST_PORT}")
    game.launch(build_if_missing=False, log_path=log)
    info = {}
    try:
        time.sleep(1.0)
        game.run_lua('load_level("desktop_only/poker.lua")')
        time.sleep(1.0)
        game.run_lua("point_light(1, 1.5, 1)")
        game.run_lua("camera(6, 5, 6, 0, 0, 0)")
        game.run_lua("volumetric_fog(true)")  # the default level may have switched it off
        time.sleep(1.0)
        game.run_lua(f'screenshot("{out_dir}/{tag}_fog_on.png")')
        time.sleep(0.7)
        game.run_lua("volumetric_fog(false)")
        time.sleep(0.3)
        game.run_lua(f'screenshot("{out_dir}/{tag}_fog_off.png")')
        time.sleep(0.7)
        reply = game.run_lua("return glint_check()").split()
        info["glint_mismatches"] = int(float(reply[1])) if len(reply) >= 2 else -1
        info["entities"] = int(float(game.run_lua("return entity_count()").split()[0]))
    finally:
        game.quit()
    with open(log, encoding="utf-8", errors="replace") as f:
        info["warnings"] = sum(1 for l in f if l.startswith("WARNING"))
    return info


def image_diff(a, b):
    from PIL import Image, ImageChops, ImageStat

    ia, ib = Image.open(a).convert("RGB"), Image.open(b).convert("RGB")
    if ia.size != ib.size:
        return 255.0
    return sum(ImageStat.Stat(ImageChops.difference(ia, ib)).mean) / 3.0


def cmd_baseline():
    if not build("build", "entity_demo"):
        return
    infos = []
    for i in range(BASELINE_RUNS):
        infos.append(run_scene(BASELINE_DIR, f"base{i}"))
    with open(os.path.join(BASELINE_DIR, "info.json"), "w") as f:
        json.dump(infos, f)
    code, head = sh(["git", "rev-parse", "--short", "HEAD"])
    print(f"  baseline recorded in build/doctrine_baseline/ at {head.strip()}: {infos[0]}")


def run_runtime():
    info_path = os.path.join(BASELINE_DIR, "info.json")
    if not os.path.exists(info_path):
        err("no baseline: run `python3 tools/doctrine_check.py baseline` on the commit before the change")
        return
    base = json.loads(read(info_path))
    try:
        info = run_scene(os.path.join(BASELINE_DIR, "check"), "now")
    except Exception as e:  # launch failure, crash, timeout
        err(f"runtime scene failed: {e}")
        return
    check_dir = os.path.join(BASELINE_DIR, "check")
    for fog, limit in (("fog_off", MAX_DIFF_FOG_OFF), ("fog_on", MAX_DIFF_FOG_ON)):
        diffs = [image_diff(os.path.join(BASELINE_DIR, f"base{i}_{fog}.png"),
                            os.path.join(check_dir, f"now_{fog}.png")) for i in range(len(base))]
        best = min(diffs)
        print(f"  screenshot {fog}: differs from baseline by {best:.2f}/255 (limit {limit})")
        if best > limit:
            err(f"screenshot {fog} differs from the baseline by {best:.2f}/255, over the limit {limit}: "
                f"the change altered what is drawn (compare build/doctrine_baseline/base0_{fog}.png "
                f"with build/doctrine_baseline/check/now_{fog}.png)")
    if info.get("glint_mismatches", -1) != 0:
        err(f"glint_check() reports {info.get('glint_mismatches')} GPU/CPU mismatches (expected 0)")
    if info.get("entities") != base[0].get("entities"):
        err(f"scene has {info.get('entities')} entities, baseline had {base[0].get('entities')}")
    if info["warnings"] > max(b["warnings"] for b in base):
        err(f"log has {info['warnings']} WARNING lines, baseline had {max(b['warnings'] for b in base)} "
            f"(see build/doctrine_baseline/check/now.log)")


# ---------------------------------------------------------------------------------------------


def main():
    ap = argparse.ArgumentParser(description="Gate for src/scratch/entity_demo/DOCTRINE.md")
    ap.add_argument("command", choices=["check", "lint", "baseline"])
    ap.add_argument("--no-web", action="store_true", help="skip the web build")
    ap.add_argument("--no-runtime", action="store_true", help="skip launching the game")
    args = ap.parse_args()

    if args.command == "baseline":
        cmd_baseline()
    else:
        print("lints")
        run_lints()
        if args.command == "check" and not errors:
            print("builds")
            ok = build("build", "entity_demo") and build("build", "mylibs_tests")
            if ok and not args.no_web:
                ok = build("build_web", "entity_demo")
            if ok:
                print("tests")
                run_tests()
            if ok and not errors and not args.no_runtime:
                print("runtime")
                run_runtime()

    if errors:
        print()
        for e in errors:
            print(e)
        print(f"\nFAIL: {len(errors)} error(s)")
        return 1
    print("\nPASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
