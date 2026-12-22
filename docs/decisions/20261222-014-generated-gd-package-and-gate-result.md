# ADR 20261222-014: Generated `gd` Package and the Phase 1 Gate Result

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [005](20261222-005-godot-handle-taxonomy-and-reentrancy.md), [006](20261222-006-full-api-locked-bindgen.md)

## Context
ADR-006 chose full-API bindings, subject to a benchmark with real ptrcall thunks: if a cold `blood check` takes more than about 3 s, use profiles instead. `bindgen/` now generates those thunks from Godot 4.8's own API dump, and they run in Godot.

## Gate result: passed, with little room on a small CPU
A cold check takes **1.9 s** on 32 threads and **2.7 s** on 4. It passes only because inherited methods are not flattened; with all of them flattened, it takes 7.7 s and **fails**. Profiles were not built or measured, because the gate passed.

Measured with Blood 0.0.19 on a Ryzen 9 7950X, on 5.6 MB of generated source. "Cold" is a new workspace with no store and an empty object cache; the precompiled standard library that ships with Blood is still used. Other work was running on the machine (load 4 to 9). Numbers are medians.

| `blood check` | 32 threads (7 runs) | 4 CPUs (5 runs) |
|---|---|---|
| cold | 1935 ms (1925 to 2061) | 2700 ms (2679 to 2717) |
| no change | 6 ms | 7 ms |
| one line of the game edited | 70 ms | 68 ms |
| one `gd` method edited | 47 ms | 46 ms |

| Variant, cold check, 32 threads (2 runs) | Time | Store |
|---|---|---|
| as generated | 1.9 s | 104 MB |
| without documentation | 1.9 s | 102 MB |
| all inherited methods flattened (+113,851 functions) | 7.7 s | 361 MB |

| `blood build` cdylib (3 runs) | First build | One line edited | Size |
|---|---|---|---|
| default, 1 method | 1523 ms | 293 ms | 198,808 bytes |
| default, 19 methods | 1604 ms | 322 ms | 207,000 bytes |
| `--dev`, 1 method | 1185 ms | 224 ms | 457,096 bytes |
| `--dev`, 19 methods | 1096 ms | 235 ms | 485,696 bytes |

"First build" follows a check and starts with an empty object cache. `--release` gives the same bytes as the default. Unused methods leave nothing in the library. ADR-006's synthetic package took 0.87 s, so real thunks cost a little over twice as much.

A slower 4-core laptop may go over 3 s. That happens once per lost store, not in daily work, but the methods still missing will add to it. Run `CORES=4 PART=check bindgen/bench.sh` again after each large addition.

## Coverage
14,231 of 15,756 callable methods (90.3%) across all 1,069 classes, plus 806 enums, 162 class constants and 42 singletons. `gd.Ref` replaces three `RefCounted` methods. The other **1,522 are not generated**. Each leaves a comment in its class file and an entry in `.bloodot/gd/coverage.json`.

| Type in the way | Methods affected | Blocked by this alone |
|---|---|---|
| typed `Array` | 336 | 302 |
| `Variant` | 269 | 230 |
| `Dictionary` | 153 | 125 |
| `PackedStringArray` | 147 | 136 |
| `Callable` | 134 | 103 |
| `PackedByteArray` | 118 | 112 |
| `Array` | 111 | 96 |
| other packed arrays | 360 | 291 |
| variable arguments | 15 | 8 |
| raw pointer, `Signal` | 4 | 4 |

"Other packed arrays" adds up seven types, so a method that uses two of them is counted twice in its first column.

Also not generated: 1,449 virtual methods (a game implements these rather than calling them), 518 signals, 114 utility functions, and the methods of built-in types. 786 generated methods have default arguments in Godot, which must be spelled out in Blood.

## Decision
1. **One sealed service.** Game code names `gd.Godot`. Its one operation takes a `gd.Call`, which only `gd` can build. `gd.LiveGodot` needs `bloodot.Ptrcall`, which only glue provides. Blood's `priv` stops other packages from *building* a value, not from *reading* a field, so handle constructors also check the class a token was issued for, and results carry the id of their call.
2. **One spec string per method**, such as `m Node2D set_position 743155724 1>v`. `csrc/bloodot_ptrcall.c` parses it and looks the method up on first use, then indexes a table by a dense id. Arguments travel as 64-bit words on the stack, with no `Variant`.
3. **Every handle is validated on every call.** It costs about 2 ns of a 17 to 30 ns call, so ADR-005's "dev/test builds only" is not worth the risk. `BLOODOT_TRUST_HANDLES` turns it off for measurement.
4. **Explicit upcasts, no flattening**: `sprite.as_node().set_name("x")`. `gd.cast` is the checked downcast. It uses `is_class`, because Godot 4.7 deprecated `object_cast_to`.
5. **Object arguments are `Option<T>`** unless Godot marks them `required`. `RefCounted` results are `Ref<T>`; other objects are weak handles.
6. **Open enums.** Each has an `Other { raw }` variant for values added later. Flags are a struct of bits.
7. **`gd` is a workspace member**, added to the workspace file after it is generated. See below.

## Evidence
`bindgen/verify.sh` generates and checks the package, then:
- makes 28 checks from Blood on float, int, uint64, bool, String, StringName, NodePath, Vector2, Vector2i, Color, Transform2D, Transform3D, enum, flags, object, `RefCounted`, static and singleton calls, and reads the same nodes back from GDScript;
- uses a freed handle, which traps without crashing Godot;
- confirms that Blood refuses 13 ways for a game to reach the raw layer or misuse a handle. A game may still *write* `needs { bloodot.Ptrcall }`; as in ADR-013, the glue then fails to compile.

About 45 distinct methods have been run in Godot. The rest are type-checked only.

## What the earlier ADRs got wrong
- **006, "external package outside workspace members".** An external package cannot depend on a workspace member, so `bloodot` must be a Git dependency as well, and local repositories need `BLOOD_PKG_ALLOW_LOCAL=1`. It works (2.2 s cold), but the game must then set `allow_ffi: true`, and its `main` and tests can provide `bloodot.Ptrcall`. As a workspace member, `gd` keeps even tests out. The cost is that `blood map` lists it.
- **Design section 6.3, "shallow inherited methods flattened".** See the gate result.
- **005, `parent.add_child(move n)` and `create()`.** Both names belong to generated methods (`Node.add_child`, `Image.create`). They are `n.add_to(parent)` and `Sprite2D.new()`.
- **006, interned `StringName` ids.** Class and method names are needed only on first use, so there is nothing to intern. A `StringName` argument is still built on each call.

## Integration
`scene.blood` and `object.blood` are unchanged. To replace them:
1. `bloodot gen` writes `gd` if its lock entry (Godot version, API hash, generator version) has changed, and adds it to the workspace file.
2. Glue provides `bloodot.Ptrcall` and `gd.LiveGodot`, and its game-facing functions hold `{ bloodot.Scene, gd.Godot }`.
3. `gd` depends on `bloodot`, so `Me` cannot make a `gd` handle itself. Glue passes one in: `Me.of(gd.handle<gd.Node2D>(object))`. The `_invoke` functions from `derive.blood` then take that handle instead of an `ObjectPtr`. `gd.handle` trusts its caller about the class, so `gen` must take it from the class's `base`.
4. `Scene` keeps `emit` and `print`. `Node2D`, `EngineClass` and the per-class C functions go.

## Consequences
- A game's tests cannot fake the engine yet: only `gd` can build a `Reply`. It needs a mock layer of its own for ADR-009's first tier.
- A method that returns a new, unowned node (`Node.duplicate`) gives a weak handle, so forgetting it leaks. The API dump does not mark these.
- Blood 0.0.19 fails with `invalid_bir (rule 33)` on a loop that indexes a view held in a struct field. The runtime works around it.
