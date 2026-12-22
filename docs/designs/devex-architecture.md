# Bloodot DevEx & Full-Stack Architecture Design

**Status:** Proposed / Accepted Baseline  
**Date:** 2026-12-22  
**Target Toolchain:** Blood `0.0.19` (`#5e13f0cd`) · Godot `4.8.stable` (`6b1d9928d`)  
**Decision Log:** [docs/decisions/README.md](../decisions/README.md)

---

## 1. Vision & Core Thesis

**Bloodot is a Blood-native game development toolchain with Godot 4.8 as its runtime engine—not merely a GDExtension C wrapper.**

The Godot Editor becomes an optional visual authoring and inspection tool. A human developer or AI agent should be able to scaffold a project, write pure-Blood simulation and Godot-bound nodes, author declarative scenes and procedural assets, run fast unit/mock/headless/rendered verification suites, inspect live game state, capture screenshots and movies, profile frame and allocation budgets, and export distributable builds **entirely through `blood` and `bloodot`**.

### Blood Principles Translated to Game Development
1. **Three-Ring Capability Isolation (Compiler-Enforced)**
   - **Ring 0 — `sim` (Pure Blood):** Simulation structs, rules, math, ECS/`SoA` worlds. **Zero `needs`**, zero FFI. Tested in milliseconds with `blood test`, `verify.property`, and `bt1_` replay tokens.
   - **Ring 1 — `game` (Effectful Blood):** Godot classes, declarative scenes, presentation, input routing. Declares explicit engine and stdlib effects (`needs { bloodot.Scene, bloodot.Input, bloodot.Physics, std.sys.Clock, std.sys.Random, std.Log }`). **No `ffi` field in `game/package.blood`**—the Blood compiler proves gameplay code cannot touch raw C pointers or `std.Unsafe`.
   - **Ring 2 — `glue` (Generated `cdylib` Root):** Thin, reproducible generated package holding the **only** two `@export` symbols (`bloodot_init`, `bloodot_dispatch`), `provide { gd.Live }`, and the C ABI boundary. Never hand-edited.
2. **Honest Ownership (Zero Hidden Reference Counting, Zero Lifetime Syntax)**
   - No universal untyped `ObjectPtr`. Distinct handle types tell the truth about who owns what.
   - Blood `linear` types make orphan nodes, leaked `RefCounted` references, and unconsumed signal emissions compile-time errors.
3. **Machine-First & AI-Agent Native**
   - Every `bloodot` CLI verb supports `--json` (single JSON document on stdout; raw compiler/engine logs isolated) and `--jsonl` (streaming events for long-running sessions).
   - Every test or dev session enforces a **3-way verified build hash** so an agent can never inspect or test a stale binary.
   - Every visual or engine failure produces a self-contained **evidence bundle** (`actual.png`, `expected.png`, `diff.png`, `contact-sheet.png`, `scene-tree.json`, `properties.json`, `events.jsonl`, `performance.json`, `replay.json`).

---

## 2. Background: Current Baseline & Pain Points

The initial prototype (`bloodot/`, `demo_ext/`, `demo/`, `build.sh`) proved end-to-end Blood → GDExtension compilation and headless Godot 4.8 execution, and established the valuable separation between pure simulation structs (`OrbiterState.step`, `SpringState.step`) and engine callbacks. However, it exposes major ergonomic and architectural limits at the boundary:

| Baseline Limitation | Observed Consequence |
|---|---|
| 33 handwritten `@export` functions for 2 demo classes (`orbiter.blood`: 382 lines, 14 `@export`s; `spring_mover.blood`: 346 lines, 13 `@export`s) | Registration boilerplate dominates gameplay code; scales poorly. |
| Callback symbol names passed as strings and resolved via `dladdr` + `dlsym` | Typos and mismatched signatures survive compilation; every game package requires `ffi: Ffi { symbols: [...] }`. |
| `Instance.read_state<T: std.Copy>` / `write_state` copying inline C bytes | Forces `@repr(C) @derive(Copy)` and manual `_pad0.._pad5` bytes; forbids `str`, `Vec`, `Map`, `Option`, and owned Blood data in custom nodes. |
| Repeated `provide { bloodot.Raw } { provide { std.Unsafe } { ... } }` in every callback | Every node author becomes an FFI programmer. |
| Untyped `ObjectPtr { raw: u64 }` and positional `CallCtx.arg_f64(0u32)` | Any engine method is callable on any object; zero compile-time coupling to `ClassHandle.method` signatures. |
| 19 hardcoded Godot 4.8 method binds in `bloodot_c.c` + fixed caps (`128` classes, `512` methods, `8` args) | Engine upgrades require hand-maintained ABI hashes; static C tables cap games; `ptrcall` converts through Variants; signal emitter `calloc`s per emit. |
| Unchecked `blood_cdylib_last_trap()` in C shim | Blood runtime traps are neither surfaced cleanly to Godot nor isolated per instance. |
| Hand-maintained `demo/project.godot`, `.gdextension`, `scenes/main.tscn`, `scripts/main.gd`, `build.sh` | No project CLI, no scene/asset tooling, no mock layer for Tier 1 testing, and GDScript still required for input/HUD/drawing. |

---

## 3. Empirical Toolchain Ground Truth (Blood `0.0.19` & Godot `4.8.stable`)

Every mechanism in this design was verified directly against the installed Blood `0.0.19` compiler/stdlib and Godot `4.8.stable` binary. Preserving these measurements prevents regressions and dead-end implementations.

### 3.1 Verified Blood `0.0.19` Capabilities & Constraints

| Capability / Constraint | Verified Behavior | Architectural Implication |
|---|---|---|
| **Traits are strictly pure** | Declaring `needs` on a trait or `impl` method is refused (`old_syntax: traits are strictly pure — use a service and layer`). | Traits carry metadata, pure marker bounds (`gd.IsNode`), and pure data codecs; effectful engine calls use `service`/`layer` and plain functions wired from generated glue. |
| **`@export` & `@c_fn` are roots** | Blood code cannot call them or take their addresses (`service_wiring`). `fn(A) -> B` values cannot live in `const` tables or `std.hot` boxes (`Storable` refuses them). | Eliminate per-method `dlsym` and static vtables. Link **two fixed symbols** (`bloodot_init`, `bloodot_dispatch` as weak externs) and dispatch via a generated `(class_id, slot_id)` `match`. |
| **User-package `@deriver(...)` on `struct`/`enum`/`fn`** | `@deriver(pkg.fn, attrs: ..., uses: [...])` works in user packages. `DefShape.Fn` exposes typed `FnSig` (params, conventions, return type, `needs`, `fails`, doc comment). `DerivePlan.Define` emits callable forwarding adapters (including effectful ones). `Item.Fn` has no attribute slot (`@export`), and `DefShape.Struct` sees fields only, not methods. | Use `@derive(bloodot.Class)`, `@derive(bloodot.Signals)`, `@derive(bloodot.Msg)`, and `@derive(bloodot.Method)`. Never parse rendered signature strings from `blood --json map --sig`. |
| **`DerivePlan.Define` naming collision** | `@derive(bloodot.Method)` on `Player.reset` and `Enemy.reset` in the same namespace both emit `Method_for_reset` → `duplicate_definition`. Separate namespaces pass. | Enforce **one Bloodot class per namespace** in `bloodot check` until Blood upstream prefixes the receiver type (or emits custom-named `Item.Fn` via `DerivePlan.Items`). |
| **Attribute value & `attr_fn` rules** | `AttrValue` is `Bool \| Int \| Str \| Fn \| Variant` (no list literals). Field-level `attr_fn` binds `Self` to the *field* type, rejecting `(mut Struct, Field)` setters; header-level `changed: fn(mut Self, str)` compiles. | Use `@bloodot.Class(export, hint: "...")` for direct field properties, `@bloodot.Method(get: "name")` / `@bloodot.Method(set: "name")` (`Str` attrs) for custom/computed properties, and optional header `changed:` hooks. |
| **`std.hot` typed boxes** | `std.hot.try_box_new<T: std.Storable>(move v) -> Result<u64, T>` + `box_take`/`box_put`/`try_box_lease`/`box_restore`/`box_drop` work in tests and C-driven `cdylib`s. Generation-tagged, type-checked, thread-pinned (or shared via `box_new_shared`). Native table has **65,536 slots**. Note: a closure calling a trait method inside generic `with_box_mut` hits `block_expand`; `box_take`/`box_put` works cleanly. | Replaces `@repr(C) @derive(Copy)` POD state completely. Custom nodes hold arbitrary owned Blood types (`str`, `Vec`, `Map`, `Option`, `@derive(std.SoA)`). Keep bulk populations in one `SoA` box rather than 10k nodes. |
| **`cdylib` trap firewall** | Compiled `libbloodot_demo.so` exports `blood_thread_enter`, `blood_thread_leave`, `blood_last_trap_code`, `blood_last_trap_msg`, `blood_cdylib_last_trap`. A trapping `@export` returns a zero sentinel, sets `blood_last_trap_code()` (e.g. `4` for bounds check), does **not** unwind into C/Godot, and subsequent calls still run. Note: traps skip `defer`. | C trampoline checks `blood_cdylib_last_trap()` immediately after every Blood call, captures code/message, emits Godot error + bridge `trap` event, discards uncommitted outbox commands, and marks the instance `poisoned`. |
| **Stateful mock layers + `@budget`** | User `service` + stateful mock `layer` (state in a `std.hot` box) works under `provide`, and `@budget(max_heap_allocs: 0)` on a private wrapper passes over it. | Both Tier 1 mocks (`provide { gd.Mock }`) and zero-allocation `_physics_process` enforcement are verified real. |
| **Full-API bindgen compile speed** | Measured on a synthetic package of **800 classes × 20 methods (16,000 fns, 1.46 MB)**: Cold `blood check` **0.87s**, warm no-change **7 ms**, incremental after editing `main` **42 ms**, editing one binding file **53 ms**, `blood build --dev` using 1 method **0.3s** (**188 KB** binary—dead-code eliminated). | Full `extension_api.json` generation into a cached external `gd` package with lazy per-thunk binds is practical, eliminating manual class allowlists and fragile source scanning. *(Gate: re-benchmark with real ptrcall thunks in Phase 1.)* |
| **Diagnostics & test verdict cache** | `blood --json check` returns `diagnostics` as formatted strings (not structured symbol fields) and reports at most one `unbound_name` per definition. `blood test` caches passing verdicts (`BLOOD_NO_VERDICT_CACHE=1` bypasses) and supports `--tag` / `--skip-tag`. | Do not rely on `unbound_name` string scraping for bindgen discovery. `bloodot test` must set `BLOOD_NO_VERDICT_CACHE=1` for Tier 2/3 tests whose results depend on external `.so`, `.tscn`, `.png`, or Godot state. |
| **Hot-code `--emit dylib`** | Guide documents `--emit dylib --state-type` with a `--export-rt` host, while `blood build -h` lists `--emit dylib` + `--state-type` but not `--export-rt`. `std.hot` warns values may reference constants from their originating image. | Start with reliable **warm restart-and-restore** (`cdylib` + JSON snapshot/restore); treat in-process dynamic swap as a Phase 3 research track. |

### 3.2 Verified Godot `4.8.stable` Capabilities & Constraints

- **Available CLI flags (`godot --help`)**: `--headless`, `--import`, `--export-release`, `--export-debug`, `--export-pack`, `--export-patch`, `--dump-extension-api`, `--dump-extension-api-with-docs`, `--dump-gdextension-interface`, `--dump-gdextension-interface-json`, `--validate-extension-api`, `--write-movie`, `--fixed-fps`, `--quit-after`, `--disable-render-loop`, `--script`, `--main-loop`, `--remote-debug`, `--debug-collisions`, `--debug-paths`, `--debug-navigation`, `--gpu-profile`, `--gpu-validation`, `--benchmark-file`, `--single-threaded-scene` (editor build only).
- **Headless rendering trap (verified crash)**: `--headless` forces `--display-driver headless` (dummy renderer). Running `godot --headless --write-movie out.png` crashes with `SIGSEGV` (`texture_2d_get` null). Rendered screenshots and movies without a physical monitor require a real display/software backend: e.g. `xvfb-run` + `--rendering-driver opengl3` (`LIBGL_ALWAYS_SOFTWARE=1`, llvmpipe) or `--rendering-driver vulkan` (`VK_ICD_FILENAMES=.../lvp_icd.json`, Lavapipe), or a real GPU.
- **Stepping & main loop behavior (verified in Godot `4.8.stable`)**:
  - Platform event loops pump `DisplayServer.process_events()` outside main-loop iterations; blocking inside `_process` stalls window events, causes OS "Not Responding" freezes, and risks physics catch-up bursts.
  - With a nonblocking `PROCESS_MODE_ALWAYS` bridge and a paused `SceneTree` (60 Hz physics), granting one idle frame at fixed FPS yields:
    - `--fixed-fps 30` → **2** gameplay physics callbacks, **1** process callback
    - `--fixed-fps 60` → **1** gameplay physics callback, **1** process callback
    - `--fixed-fps 120` → **0** gameplay physics callbacks, **1** process callback
  - Engine `Engine.get_physics_frames()` continues advancing while the scene tree is paused.
- **Reloading**: GDExtension `reloadable = true` only operates inside the Godot Editor, not in standalone game runs. Bloodot must own reload for `bloodot dev`.

---

## 4. Full-Stack Architecture

```mermaid
flowchart TB
    subgraph Workspace["User Workspace (Git-Committed)"]
        TOML["bloodot.toml + bloodot.lock"]
        SIM["sim/ (Ring 0: Pure Blood, no needs, no FFI)"]
        GAME["game/ (Ring 1: @derive Class/Signals/Method/Msg, Scenes, needs { bloodot.* })"]
        GODOT["godot/ (Editor-owned: project.godot, assets/, scenes/, shaders/, .import, .uid)"]
    end

    subgraph Generated["Generated Artifacts (Reproducible)"]
        GD["gd/ (Full Godot 4.8 API package, cached outside workspace members)"]
        GLUE["glue/ (Ring 2: 2 @export symbols, match dispatch, provide { gd.Live })"]
        GEN["godot/_gen/ (.gdextension, bin/*.so, compiled scenes, procedural assets + deterministic .uid)"]
    end

    subgraph Runtime["Godot 4.8 Runtime Process"]
        CSHIM["Thin C Shim (Trap Firewall + Hot-Box Header + Lazy Ptrcall)"]
        BRIDGE["BloodotBridge Autoload (Dev/Test only, Unix Socket / Loopback JSON-RPC)"]
    end

    CLI["bloodot CLI (Written in Blood: cli, toml, watch, image, jsonrpc)"]

    TOML --> CLI
    SIM --> GAME
    GAME --> CLI
    CLI -->|"sync / gen"| GD
    CLI -->|"sync / gen"| GLUE
    CLI -->|"scene build / assets"| GEN
    GD --> GAME
    GLUE --> CSHIM
    CSHIM --> Runtime
    CLI <-->|"JSON-RPC + 3-Way Build Hash"| BRIDGE
```

### Workspace & Directory Ownership
Ownership is determined strictly by **directory location**—no fragile per-file sync flags and no two-way sync:

```text
my-game/
├── bloodot.toml          # Single hand-edited project manifest (comment-preserving TOML)
├── bloodot.lock          # Pinned blood/godot versions, API sha256, generator version
├── workspace.blood       # Members: ["sim", "game", "glue", "tests"]
├── sim/                  # Ring 0: pure Blood simulation + Tier 0 tests (no FFI)
├── game/                 # Ring 1: Bloodot classes, scenes, Tier 1 mock tests (no FFI)
├── glue/                 # Ring 2: generated cdylib root (reproducible, gitignored or hash-checked)
├── tests/                # Tier 2 (headless) & Tier 3 (rendered) typed Blood tests + tapes/ + baselines/
├── godot/                # COMMITTED: Human/artist/editor-owned Godot project
│   ├── project.godot     # Managed sections updated cleanly by bloodot sync
│   ├── assets/           # Committed art (.glb, .png, .ogg) + their .import & .uid sidecars
│   ├── scenes/           # Committed artist/editor-authored .tscn files
│   ├── shaders/          # Committed .gdshader files
│   ├── _gen/             # GITIGNORED & BLOODOT-OWNED:
│   │   ├── game.gdextension
│   │   ├── bin/          # Built libgame.{so,dylib,dll}
│   │   ├── scenes/       # Blood-compiled .tscn files (with deterministic UIDs)
│   │   └── assets/       # Procedural Blood-generated assets + .import + deterministic .uid
│   └── .godot/           # GITIGNORED: replaceable Godot import cache
└── .bloodot/             # GITIGNORED: cached gd/ API pkg, run artifacts, evidence bundles, sockets
```

- **Deterministic UIDs in `godot/_gen/`**: Every generated scene or procedural asset receives a deterministic `uid://` hashed from `(project_id, logical_path)`. Committed artist scenes can reference generated scenes/assets without UID churn across machines or clean checkouts.
- **Graduating to editor ownership**: `bloodot eject <scene>` copies a generated scene from `godot/_gen/scenes/` into committed `godot/scenes/` and hands ownership to artists/the Godot Editor (`bloodot editor`).

---

## 5. Ownership, State, Effects & Reentrancy

### 5.1 Instance State via `std.hot`
Each custom Godot instance stores only a 24-byte C header:
```c
typedef struct {
    uint64_t state_box;   // std.hot generation-tagged, type-checked handle
    uint64_t object_id;   // Godot Object instance_id
    uint32_t class_id;
    uint32_t flags;       // bit 0: poisoned, bit 1: busy/taken
} BloodotInstance;
```
- **Create**: construct `T` in Blood → `std.hot.try_box_new(move state)` → store handle in `state_box`.
- **Call**: `box_take` (or `try_box_lease` on hot paths after benchmarking) → invoke handler → `box_put` / restore lease → flush deferred outbox.
- **Free**: `std.hot.try_box_into_inner` / `box_drop` runs ordinary Blood destruction once (consuming linear fields cleanly if present).

### 5.2 Honest Godot Object Handle Taxonomy

| Type | Kind | Semantics & Safety |
|---|---|---|
| `gd.Node2D` (etc.) | `@derive(Copy)` weak handle `{ id, ptr }` | SceneTree owns the node; you borrow identity. Dev/test builds validate `object_get_instance_from_id(id)` → traps `dead_object` (firewalled) instead of UAF. |
| `bloodot.Fresh<T>` | `linear struct` | Newly constructed, unparented node (`gd.Sprite2D.create()`). Must be consumed by `parent.add_child(move n) -> T` or `n.free()`. Orphan node leaks become compile errors. |
| `bloodot.Ref<T>` | `linear struct` | Strong reference to a `RefCounted` (`Resource`, `Texture2D`, `PackedScene`). Explicit `r.share()` (+1) and `r.release()` (-1) or `move` into an engine setter. Blood `.clone()` is structural and cannot hook refcounts, so `linear` is the only honest encoding. |
| `bloodot.Weak<T>` | `@derive(Copy)` | Explicitly nullable weak reference (`w.get() -> Option<T>`). |
| `bloodot.Path<T>` | `@derive(Copy)` | Typed scene-node path generated from scene definitions (`scenes.Main.hud_label: Path<gd.Label>`). |
| `bloodot.Connection` | `linear struct` | Explicit signal subscription handle (or auto-managed via `Me` + `Msg`). |

### 5.3 Effects & Error Boundaries
- **Bloodot services**: `bloodot.Scene`, `bloodot.Input`, `bloodot.Physics`, `bloodot.Resources`, `bloodot.Audio`, `bloodot.Rendering`.
- **Reused Blood stdlib services**: `std.sys.Clock` (frame × fixed delta), `std.sys.Random` (seeded per scenario/run), `std.Log` (Godot console + dev bridge). Existing Blood libraries work deterministically inside a game with zero changes.
- **Recoverable failures (`fails`) vs Traps**:
  - Expected misses use `fails`: `NoNode`, `WrongClass`, `LoadFailed`, `InvalidProperty`.
  - Bugs (`dead_object`, `integer_overflow`, `bounds_check`, `heap_budget_exceeded`) trap and are caught by the C firewall.

### 5.4 Reentrancy Policy & Deferred Outbox
Any Godot call capable of synchronously invoking user/GDScript code (`emit_signal`, `add_child`, setting a property with a setter) can re-enter the same Blood instance while its `std.hot` box is `TAKEN`.
- **Default pure path (`Step -> Commit -> Present`)**: `step(mut state, input, dt) -> Frame` has no engine `needs`, so re-entrancy is impossible by construction. Generated glue commits state (`box_put`) first, then runs `present(me, frame)` and flushes outgoing signals.
- **Direct effectful path (`Me<Base, OutSignals>`)**:
  - `me.emit(...)` buffers outgoing signals in a per-call outbox flushed after `box_put`.
  - If a synchronous engine call *does* re-enter a busy instance: void/signal calls enqueue onto a bounded FIFO inbox (drained immediately after commit); value-returning synchronous calls return a structured `bloodot_reentrant` error.
  - A Blood trap invalidates and discards uncommitted outbox commands and marks the instance `poisoned`.

---

## 6. Natural Blood API Design

### 6.1 Class, Property, Method & Signal Authoring
Compare the baseline 382-line `demo_ext/src/orbiter.blood` (14 `@export`s, 28 `provide`s, `std.Unsafe`, `_pad0.._pad2`, manual `CallCtx`) with the target Bloodot class model (**one Bloodot class per namespace**):

```blood
// game/src/spring.blood
namespace game.spring

/// Ring 0: pure simulation, unit-tested in ms via `blood test` + `verify`.
pub struct SpringMotion {
    pub pos: gd.Vector2 = gd.Vector2.zero()
    pub vel: gd.Vector2 = gd.Vector2.zero()
    pub phase: Phase = .Settled
}

@derive(Copy, Eq)
pub enum Phase { Moving, Settled }

@derive(Copy)
pub struct SpringStep {
    pub pos: gd.Vector2
    pub rotation: f64
    pub just_settled: bool
}

pub fn SpringMotion.step(mut m: SpringMotion, target: gd.Vector2, stiffness: f32, damping: f32, dt: f64) -> SpringStep {
    // Pure symplectic Euler simulation — zero engine deps
    ...
}

/// Outgoing signals: exhaustive, typed, compile-time checked.
@derive(bloodot.Signals)
pub enum Signals {
    Settled { final_position: gd.Vector2 }
}

/// Incoming signals: Elm-style routing honoring Blood's second-class closures.
@derive(bloodot.Msg)
pub enum Msg {
    ResetPressed
}

/// Ring 1: Godot class. Inspector exposure is explicit opt-in (`export`), never implicit `pub`.
@derive(bloodot.Class, std.Json)
@bloodot.Class(name: "BloodSpring", base: "Node2D", physics_allocs: 0)
pub struct Spring {
    @bloodot.Class(export, hint: "range:1,600,1")
    pub stiffness: f32 = 120.0

    @bloodot.Class(export, hint: "range:0.1,80,0.1")
    pub damping: f32 = 10.0

    priv target: gd.Vector2 = gd.Vector2.new(576.0, 324.0)
    priv target_set: bool = false
    priv motion: SpringMotion = SpringMotion {}
    priv trail: Vec<gd.Vector2> = []   // Ordinary owned non-Copy Blood Vec!
}

/// Custom/computed properties via Str attributes on `@derive(bloodot.Method)`.
@derive(bloodot.Method)
@bloodot.Method(get: "target")
pub fn Spring.get_target(s: Spring) -> gd.Vector2 { s.target }

@derive(bloodot.Method)
@bloodot.Method(set: "target")
pub fn Spring.set_target(mut s: Spring, target: gd.Vector2) {
    s.target = target
    s.target_set = true
    if s.motion.pos.distance_to(target) > 0.5f32 {
        s.motion.phase = .Moving
    }
}

/// Explicitly exposed Godot methods (`pub fn` without `@derive(bloodot.Method)` stays Blood-only).
@derive(bloodot.Method)
pub fn Spring.apply_impulse(mut s: Spring, impulse: gd.Vector2) {
    s.motion.vel = s.motion.vel.add(impulse)
    s.motion.phase = .Moving
}

@derive(bloodot.Method)
pub fn Spring.is_settled(s: Spring) -> bool { s.motion.phase == .Settled }

/// Lifecycle hooks (typed by compiler, wired by generated glue).
pub fn Spring.ready(mut s: Spring, me: bloodot.Me<gd.Node2D, Signals>) needs { bloodot.Scene } {
    let cur = me.node().position()
    s.motion.pos = cur
    if !s.target_set {
        s.target = cur
        s.target_set = true
    }
}

/// Pure tick -> Frame + Present split (or direct `Me` for simple UI/trigger nodes).
pub fn Spring.physics_process(mut s: Spring, dt: f64) -> SpringStep {
    s.motion.step(s.target, s.stiffness, s.damping, dt)
}

pub fn Spring.present_physics(me: bloodot.Me<gd.Node2D, Signals>, step: SpringStep) needs { bloodot.Scene } {
    let n = me.node()
    n.set_position(step.pos)
    n.set_rotation(step.rotation)
    if step.just_settled {
        me.emit(.Settled { final_position: step.pos })
    }
}
```

- **How `glue/` eliminates boilerplate**:
  - `@derive(bloodot.Class)` emits pure property metadata and `get_prop`/`set_prop` dispatchers.
  - `@derive(bloodot.Method)` inspects the typed `DefShape.Fn` AST and emits `Method_for_<fn>` adapters that both describe metadata and invoke the function.
  - `bloodot gen` discovers `Method_for_*` companion names (never parsing formatted signature strings!) and writes `glue/` with **two fixed exports** (`bloodot_init`, `bloodot_dispatch`), routing `(class_id, slot_id)` via a generated `match`.
  - `physics_allocs: 0` wraps the generated tick call in a private `@budget(max_heap_allocs: 0)` function in dev/test builds (matching Blood's perf guide rule that budgets belong on private wrappers, not hot leaves).

### 6.2 One Contract for Multi-Node & Thin-Shell (`SoA`) Worlds
Both classic multi-node Godot games and high-density data-oriented worlds use the same `(State, InputFrame, dt) -> Frame` + `present` pattern at two granularities:
- **Multi-node**: many small classes, each driving its own node.
- **Thin Godot shell**: one root Bloodot node owns a pure-Blood `@derive(std.SoA)` world (10,000+ entities, **1 hot box**), supported by three first-party library primitives:
  1. Tick-boundary `InputFrame` snapshot (replayable in Tier 0 pure tests without Godot).
  2. Single-copy bulk `[f32]` → `PackedFloat32Array` bridge.
  3. SoA-to-AoS interleaving writer pushing batches via `RenderingServer.multimesh_set_buffer`.

### 6.3 Full-API Godot 4.8 Bindings (`gd` Package)
- Generated from `godot --headless --dump-extension-api-with-docs` into a cached external `gd` dependency package (outside workspace members so `blood map` and agent searches stay clean), locked in `bloodot.lock` by `(godot_version, api_sha256, generator_version)`.
- **Lazy per-thunk method-bind lookup** + C-side interned `StringName` IDs keep dead-code elimination effective and startup instant.
- **Inheritance without subtyping**: shallow inherited methods flattened for ergonomics + explicit zero-cost upcasts (`sprite.as_node2d()`, `sprite.as_node()`) + checked downcasts (`bloodot.cast<gd.Sprite2D>(obj) -> Option<gd.Sprite2D>`) + pure marker traits (`gd.IsNode`, `gd.IsResource`).
- **Eager, matchable `Variant` enum** at dynamic boundaries only; typed ptrcalls never allocate or box Variants.
- **Phase 1 Benchmark Gate**: Benchmark full bindgen with real ptrcall thunks; if cold `blood check` exceeds ~3s, fall back to opaque-handle stubs + declared profiles (`minimal`, `2d`, `3d`, `ui`, `full`).

### 6.4 Code-First Declarative Scenes & Optional Procedural Assets
Scenes are pure Blood functions using Blood's trailing-block DSL convention (`ui.kit` style):

```blood
namespace game.scenes

pub fn main(mut s: bloodot.scene.Builder) {
    gd.Node2D.scene(mut s, "Main") { s =>
        game.orbiter.Orbiter.scene(mut s, "Orbiter") { n =>
            n.orbit_radius(165.0)
            n.center(gd.Vector2.new(576.0, 324.0))
        }
        game.spring.Spring.scene(mut s, "SpringFollower") { n =>
            n.position(gd.Vector2.new(576.0, 324.0))
            n.stiffness(140.0)
            n.damping(11.0)
        }
        gd.Label.scene(mut s, "HudLabel") { n =>
            n.text("laps: 0")
            n.position(gd.Vector2.new(16.0, 16.0))
        }
    }
}
```
- Compiles deterministically to `godot/_gen/scenes/main.tscn` with no Godot process required.
- Instantiates directly into `gd.Mock` for Tier 1 pure-Blood tests.
- Generates typed `Path<T>` constants (`scenes.Main.spring_follower`, `scenes.Main.hud_label`) for both generated and committed native `.tscn` scenes (`bloodot scene check` validates committed `.tscn` files against the pinned API JSON).
- **Procedural Assets (Optional, Build-Time)**: Optional Blood asset generators (using Blood's first-party `image`, `svg`, `noise`, `audio.sfx` packages—kept outside core `bloodot` runtime) output content-hash-cached files + `.import` sidecars + deterministic `.uid`s into `godot/_gen/assets/`.

---

## 7. The `bloodot` CLI Binary

Written in **pure Blood** using first-party packages: `cli` (`@derive(cli.Command)`), `toml`, `watch`, `walk`, `image`, `jsonrpc`, `diff`, `std.json`, `std.sys.Process`. Shells out to `blood --json` for compilation and symbol metadata—never re-implements a Blood parser.

### 7.1 Manifest (`bloodot.toml`)
TOML (not `.blood`) so `bloodot` can inspect/edit configuration before compiling broken code and preserve comments via Blood's `toml` package:
- Sections: `[project]`, `[toolchain]`, `[display]`, `[simulation]`, `[input.actions]`, `[autoload]`, `[render]`, `[assets]`, `[development]`, `[export.<preset>]`.

### 7.2 Verb Taxonomy

| Category | Verbs | Responsibilities |
|---|---|---|
| **Setup & Discovery** | `new`, `init`, `add`, `doctor`, `guide`, `editor` | Scaffold project/node/resource/scene; probe Blood, Godot, Clang, GPU/Xvfb/Lavapipe, export templates; print version-matched topic docs (`bloodot guide testing`); sync & open Godot Editor. |
| **Build & Iteration** | `sync`, `check`, `build`, `run`, `dev`, `clean` | Idempotent `sync` (API lock, glue, scenes, procedural assets, managed `project.godot`/`.gdextension`); `check` (`sync` + `blood check` + Bloodot lints); `build` (`cdylib`); `run` (`--scene`, `--tape`, `--fixed-fps`, `--record`); `dev` (watch + rebuild + warm restart-and-restore). |
| **Content & API** | `api`, `scene`, `assets` | `api show/search/diff` (offline agent lookup into pinned `extension_api_with_docs.json`); `scene build/tree/show/check/eject/import`; `assets list/gen/import/validate/unused/why`. |
| **Verification** | `test`, `replay`, `shot`, `movie` | Orchestrate 4-tier test pyramid (`--tier`, `-k`, `--isolate`); replay JSON `InputFrame` tapes; deterministic frame capture (`shot`, `--contact-sheet`) and `--write-movie` with auto-selected render backend. |
| **Runtime & Ship** | `inspect`, `input`, `step`, `debug`, `profile`, `export` | Query live bridge (`tree`, `node`, `state`, `bounds`, `signals`, `logs`); inject actions/pointer; advance simulation/frames; launch with `--debug-collisions`/`--remote-debug`; correlate Blood allocs/CPU with Godot frame/GPU metrics; generate `export_presets.cfg`, cross-build native libs, run `--export-release`/`--export-pack`. |

### 7.3 Machine-First Output, Exit Codes & MCP Posture
- **Global flags**: `--json` (single JSON object on stdout; child logs captured cleanly), `--jsonl` (streaming NDJSON for `dev`/`watch`), `--expect-build <hash>` (rejects stale sessions).
- **Diagnostics**: Sorted `diagnostics[]` with stable `code`, `severity`, `source { path, line, col }`, `message`, and machine-applicable `fix`.
- **Exit codes**: `0` OK · `1` build/lint/test/assertion failure · `2` usage/manifest/config refusal · `3` missing toolchain or capability unavailable (e.g., `no_renderer`) · `4` engine crash, timeout, or orphaned bridge · `101` Blood trap in isolated process.
- **MCP**: CLI `--json` is the primary product so humans, agents, and CI run identical commands. An optional thin `bloodot mcp` stdio adapter over the same JSON-RPC bridge is deferred to Phase 3 (enforcing build-hash checks on every call and adding zero privileged capabilities).

---

## 8. Testing Pyramid, Live Bridge & Deterministic Stepping

### 8.1 Four-Tier Verification Pyramid

| Tier | Command | Speed | Backend | Proves |
|---|---|---|---|---|
| **Tier 0** | `blood test` (`--tier 0`) | ms | Pure Blood | Simulation math, invariants, `verify.property` + `bt1_` replay, `@budget(max_heap_allocs: 0)` wrappers, JSON `InputFrame` tape replay on `sim`. |
| **Tier 1** | `blood test` (`--tier 1`) | ms | `provide { gd.Mock }` | Node lifecycle, property round-trips, scene-tree ops, emitted signals, failure injection (missing node, dead handle, busy re-entry). *(Explicitly does not simulate Godot physics.)* |
| **Tier 2** | `bloodot test --tier 2` (`--tag godot`) | ~1 s | `godot --headless --fixed-fps 60` | Real GDExtension registration, C ABI, `ptrcall`, Godot physics/SceneTree, typed Blood assertions via bridge, **per-test leak check** (hot-box live count + orphan-node count return to baseline). |
| **Tier 3** | `bloodot test --tier 3` (`--tag rendered`) | sec | GPU or `xvfb-run` + Lavapipe/llvmpipe | Pixels, `shot`, `--contact-sheet`, `--write-movie`, invariant assertions (non-blank, region color, screen rects from `scene.bounds`), backend-keyed golden diffs. |

### 8.2 Freshness & Evidence Guarantees
1. **3-Way Build-Hash Handshake**: `bloodot test` computes `build_hash` (sources, generated glue, schema, compiler flags, Godot API digest), embeds it as a `const` in `glue/`, passes it to the test runner, and verifies `runner_expected == embedded_const == extension_hello_hash` (+ per-session nonce).
2. **Verdict Cache Bypass**: `bloodot test` sets `BLOOD_NO_VERDICT_CACHE=1` for Tier 2/3 runs.
3. **Plain `blood test` Guard**: Running Tier 2/3 tests without the `bloodot test` harness fails fast with an actionable message—never silently tests a stale `.so` or substitutes a mock.
4. **Typed Blood Tests + JSON Data**: Integration assertions are written in typed Blood (using generated `Path<T>` constants). JSON is strictly for portable data: frame-indexed `InputFrame` tapes (shared across Tier 0 `sim`, `run --tape`, `shot`, `movie`, and Tier 2/3 tests), goldens, and **failure evidence bundles** (`actual.png`, `expected.png`, `diff.png`, `contact-sheet.png`, `scene-tree.json`, `properties.json`, `events.jsonl`, `performance.json`, `replay.json`).

### 8.3 Live Runtime Bridge (`BloodotBridge`)
Registered as an autoload **only** in dev/test glue (excluded from release builds). Polls a local Unix socket (or authenticated loopback TCP) on the main thread via line-delimited JSON-RPC 2.0:
- **RPC Methods**: `session.hello`, `scene.tree`, `scene.node`, `scene.properties`, `scene.bounds`, `scene.set`, `scene.call`, `state.get` (serializes Blood struct internals via `std.Json`), `input.action`, `input.pointer`, `time.step_ticks`, `time.step_frames`, `time.step_until` (server-side predicate loop avoiding per-tick RPC round trips), `capture.frame`, `profile.frames`, `state.snapshot`, `state.restore`, `events.read`, `session.quit`.
- **Events**: `log`, `trap`, `signal`, `frame`.

### 8.4 Two-Mode Honest Stepping
- **Deterministic Mode** (`test`, `shot`, `movie`, `replay`):
  - Launches with `--fixed-fps N` matching physics tick rate (1 iteration = 1 physics tick).
  - Parks cleanly at the `SceneTree.process_frame` boundary with a **lease timeout** (`bridge_orphaned` nonzero exit if the controller dies).
  - Under `--disable-render-loop`, `shot` calls `force_draw` explicitly; under `--headless`, `shot` returns structured `no_renderer`.
  - `--write-movie` runs continuously over a fixed frame count / `InputFrame` tape on a real rendering backend.
  - Exposes `step_ticks(n)` (pure simulation), `step_frames(n)` (reports actual `physics_ticks` + `process_frames`), and `replay(tape)`.
- **Interactive `bloodot dev` Mode** (human watching a real window):
  - Never blocks the main loop; nonblocking poll each frame from a `PROCESS_MODE_ALWAYS` node.
  - `pause` / `step` uses `SceneTree.paused` + tick credits and explicitly reports `"exact": false`.

### 8.5 Reload Strategy
- **Phase 1–2 (Warm Restart-and-Restore)**: `bloodot dev` watches sources → rebuilds `cdylib` → requests `state.snapshot` (versioned `std.Json` state, never raw pointers/handles) → starts replacement Godot process → `state.restore` → verifies `session.hello` build hash → retires old process (~1–2s; keeps last good build alive on compile failure).
- **Phase 3 (Experimental In-Process Swap)**: Stable host shim `dlopen`ing versioned game libraries (or Blood `--emit dylib --state-type` once `--export-rt` is available) for body-only edits, falling back to warm restart on schema/class changes.

---

## 9. Phased Implementation Roadmap

### Phase 1 — Trustworthy Vertical Slice (MVP)
- `std.hot` instance state + C trap firewall (`blood_cdylib_last_trap`, poison flag) + 2-symbol `bloodot_dispatch` trampoline (zero `dlsym`).
- `@derive(bloodot.Class, Signals, Method)` + `glue/` codegen (enforcing 1 class per namespace).
- Full `extension_api.json` bindgen prototype **with real ptrcall compile-time benchmark** (fallback: opaque-handle stubs + profiles if cold check > ~3s).
- `bloodot` CLI in Blood (`new`, `doctor`, `sync`, `check`, `build`, `run`, `test`, `guide`) with `--json`, `bloodot.toml`, committed `godot/` + `godot/_gen/`.
- Tier 0 (`blood test`) and Tier 2 (`bloodot test --headless` + 3-way build-hash handshake + `BLOOD_NO_VERDICT_CACHE=1` + leak check).
- `BloodotBridge` (`tree`, `get`, `set`, `call`, `state`, `step_frames`, `snapshot`/`restore`) + warm restart `bloodot dev`.
- **Acceptance Gate:** `demo_ext` rewritten with **0 `@export`**, **0 `std.Unsafe`**, **0 `CallCtx`**, and at least one owned non-`Copy` field (`Vec`/`str`), reproducing the full interactive demo and headless test suite.

### Phase 2 — Agent-Native Superpowers
- Complete locked `gd` API package + offline `bloodot api show/search/diff`.
- Capability services + `provide { gd.Mock }` (Tier 1).
- Declarative Blood scene DSL + typed `Path<T>` constants + deterministic UIDs + `bloodot scene check/eject`.
- `@derive(bloodot.Msg)` incoming signal routing + reentrancy inbox/error tests.
- Tier 3 rendered capture (`shot`, `--contact-sheet`, `movie`, auto GPU / `xvfb-run` + Lavapipe/llvmpipe, visual failure evidence bundles).
- Portable `InputFrame` tapes (`--record`/`--replay`, `step_until`).
- Thin-shell `SoA` + `MultiMesh` packed-buffer primitives + `bloodot profile` correlating Blood allocs & Godot frame metrics.

### Phase 3 — Production Scale & Ecosystem
- Cross-platform `bloodot export` matrix (`export_presets.cfg` + cross-builds + smoke tests, starting from verified Linux desktop).
- Optional build-time procedural Blood asset generators (`image`, `svg`, `noise`, `audio.sfx`).
- `bloodot scene import` (`.tscn` → Blood DSL).
- Full `Ref<T>` / `Fresh<T>` coverage across generated engine API.
- Multithreaded `std.Portable` state (`box_new_shared` + lazy `blood_thread_enter`).
- Experimental in-process hot swap + optional thin `bloodot mcp` stdio proxy over the JSON-RPC bridge.

---

## 10. Upstream Blood Toolchain Wishlist

Small improvements in the Blood compiler that would further simplify Bloodot:
1. **Receiver-qualified `DerivePlan.Define` names** (e.g., `Method_for_Spring_reset` instead of `Method_for_reset`) → lifts the one-class-per-namespace constraint.
2. **Optional `@export` / attribute slot on `std.meta.Item.Fn`** → lets derives eventually replace even the thin glue generator.
3. **Structured diagnostic fields in `blood --json check`** (error code, symbol name, span) → eliminates string parsing for CLI/IDE tooling.
4. **Confirmed `--export-rt` support for `--emit dylib --state-type`** → enables safe in-process hot code swap in Phase 3.
