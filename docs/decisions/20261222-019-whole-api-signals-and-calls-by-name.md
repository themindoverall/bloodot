# ADR 20261222-019: The Whole API, Signals, and Calls by Name

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [005](20261222-005-godot-handle-taxonomy-and-reentrancy.md), [006](20261222-006-full-api-locked-bindgen.md), [013](20261222-013-spine-contract-as-built.md), [014](20261222-014-generated-gd-package-and-gate-result.md), [018](20261222-018-input-drawing-peers-and-the-demo.md)

## Context
`gd` left out 1,522 methods, because their arguments or results are not a few plain words: arrays, dictionaries, callables, any `Variant`. It had no signals and no default values. Blood could not call GDScript. Derived methods and signals took only seven types, none of them an object. And a node refused every call that arrived while it was running another, also from a signal it had caused itself.

## Decision

### Values
1. **One byte format carries every value that is not plain words or text.** `csrc/bloodot_value.c` and `src/codec.blood` are its two ends. It serves engine calls, a derived method's arguments and result, and signals. It replaces 30 C functions that each knew one type.
2. **`bloodot.Variant` holds any Godot value**, and `bloodot.GodotType` converts to and from it. Strings, names and paths are all `str`. A lambda cannot be held; a Callable is an object and a method name.
3. **C looks up every object in the format by its id.** The bytes can therefore be wrong, but never point to a wrong address.
4. **An object becomes a typed handle only after C has checked its class.** For a derived method, C compares each argument with the declared class before Blood runs. Everything else goes through `gd.object` and `gd.cast`. `ObjectRef.checked`, which vouches for a class, needs `Raw`.
5. **C keeps each `RefCounted` object it hands over alive until the Blood call ends**, because the value that held it is gone before Blood can take a reference.

### The generated package
6. **15,750 of 15,756 methods.** Three take raw pointers, and three count references, which `gd.Ref` does.
7. **All 1,734 default values** are Blood default values. Blood has no named arguments, so to give the last one you give those before it.
8. **`timer.signal_timeout()` is a `gd.Signal<()>`**, for all 518 signals. `@derive(bloodot.Method)` also emits `on_timeout_slot()`, a `bloodot.Slot` of the method's argument types, and `connect` takes only a slot of the signal's types.
9. **`object.call("hit", [..])`** and the other 14 methods with any number of arguments take a list of `Variant`s. A wrong name or argument traps, as a freed object does.

### Calls to a busy node
10. **A call that returns nothing waits**, and runs after the current call has committed its state, in order with the signals that call sent. `enter_tree`, `ready` and `exit_tree` wait too. A trap in the current call drops them.
11. **A call that returns a value is still refused** and reported. The queue has no limit, unlike in ADR-005: it lives only as long as the call.

## Measured
Both versions on the same machine, minutes apart.

| | before | now |
|---|---|---|
| cold check, 4 threads | 3.3 s | 3.7 s |
| cold check, 32 threads | 2.4 s | 2.7 s |
| `set_position` | 35 ns | 39 ns |
| `get_position` | 21 ns | 27 ns |
| GDScript calls a Blood getter | 159 ns | 183 ns |
| GDScript calls a method that sends two signals | 0.21 µs | 0.31 µs |

ADR-014 measured 2.7 s for the first row and set the limit at 3 s. The version it measured takes 3.3 s here today, so by its own measure the new one is at about 3.0 s: **at the limit**, with nothing left for more. A check after an edit takes under 0.1 s, as before.

Deriving `Eq` for `Variant`, a type that contains itself, cost 0.4 s of every cold check. It is written by hand.

## Consequences
- Glue from before this change does not load, which also kept `bloodot sync` from reading the game and replacing it. Renaming a class did the same. `sync` now empties such glue and reads the game again.
- An exported object field works from code but shows no picker in the inspector.
- A list of objects leaves out the nulls in it.
- `emit_signal` answers `ErrUnavailable` when nothing is connected. That is Godot's answer.

## Not covered
1,449 virtual methods other than the hooks, 114 utility functions (Blood has most of them), callables with bound arguments, and `await`.

## Alternatives considered
- **One C function for each type:** rejected. Nested values need a tree walk in any case, and a call for each element would be slower.
- **Handles to Godot's own arrays and dictionaries:** rejected. Every read would be a call, and each would need releasing.
- **Checking a slot against the class of the target node:** not possible at compile time, since `me.node()` is only a `gd.Node2D`. Godot reports a missing method.
