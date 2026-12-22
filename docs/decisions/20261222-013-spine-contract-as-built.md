# ADR 20261222-013: Spine Contract as Built

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [002](20261222-002-std-hot-instance-state.md), [003](20261222-003-two-symbol-trampoline-and-trap-firewall.md), [004](20261222-004-derive-driven-opt-in-authoring.md), [005](20261222-005-godot-handle-taxonomy-and-reentrancy.md)

## Context
Building the first part of Phase 1 (state, dispatch, derives, glue) showed that some details in the ADRs do not work as written in Blood `0.0.19`, and left some open. Later work depends on this contract.

## Decision
1. **Property attributes go on the state parameter.** Blood refuses any attribute on a function header except `@derive` (`not_built_yet: construct: malformed`), so ADR-004's `@bloodot.Method(get: "target")` above a function cannot be written. Write `fn Spring.get_target(@bloodot.Method(get: "target") s: Spring)`.
2. **A derived method emits two functions**, `T.name_spec()` and `T.name_invoke(mut s, obj, args)`, through `DerivePlan.Items`. `bloodot gen` finds these names. The one-class-per-namespace rule stays: the loader reserves `Method_for_<name>` before the deriver runs, whatever the deriver emits.
3. **Glue runs game code in functions that hold only `bloodot.Scene`.** A game package cannot `provide` `bloodot.Raw`, but it can declare `needs { bloodot.Raw }`, and glue that held `Raw` at the call would satisfy it. With the split, that is a compile error in the glue.
4. **`bloodot_dispatch` returns 1 on completion.** A trap yields Blood's zero sentinel. `blood_cdylib_last_trap()` stays set on the thread, so it cannot tell a call's own trap from a nested one.
5. **The outbox lives in C**, one per call in progress. It is sent after commit and dropped on a trap.
6. **The instance header** is `{ godot_obj, state_box, class_id, flags }`. The object id is read when a signal is queued, and checked again before it is sent.
7. **Glue in this repository is committed**, because the CLI is a member of the same workspace and Blood will not load a workspace with a missing member. `gen --check` reports stale glue.

## Consequences
- A trap while the state is checked out loses that state and its `std.hot` slot until the process exits.
- A re-entrant call is refused with `bloodot_reentrant`. The FIFO inbox for void calls is Phase 2 work.
- `bloodot.Scene` and `bloodot.Node2D` are written by hand for the demo. The generated `gd` package replaces them, and adds the dead-object checks from ADR-005.
- Blood treats a folder named `tests/` as test-only code, so a package under it exports nothing. The fixtures live in `testbed/`. The `tests/` package in the design's project layout needs checking against this.
