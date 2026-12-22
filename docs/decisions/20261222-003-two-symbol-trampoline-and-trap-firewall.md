# ADR 20261222-003: Two-Symbol Single-Trampoline FFI Boundary & C Trap Firewall

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
The baseline `demo_ext` requires 33 `@export` functions for two classes, resolved by string symbol names via `dladdr`/`dlsym`. Experiments against Blood `0.0.19` established:
- `@export` and `@c_fn` are roots (Blood code cannot call them or take their addresses).
- `fn(A) -> B` values cannot live in `const` tables or `std.hot` boxes (`Storable` refuses them).
- A trapping `@export` in a `cdylib` does **not** unwind into C/Godot; it returns a zero sentinel, sets `blood_cdylib_last_trap()` / `blood_last_trap_code()` / `blood_last_trap_msg()`, and subsequent calls still work. (Traps skip `defer`.)

## Decision
1. Reduce every extension library to **two fixed C-ABI exports** (`bloodot_init` and `bloodot_dispatch`, linked directly as weak externs with zero `dlsym`), routing `(class_id, slot_id)` through a generated `match` in `glue/`.
2. Wrap every C→Blood callback invocation in a **C trap firewall** that immediately checks `blood_cdylib_last_trap()`, copies trap code/message, emits a structured Godot error + dev-bridge `trap` event, discards uncommitted outbox commands, and marks the affected instance `poisoned` (further callbacks no-op).

## Alternatives Considered
- Per-method `@export` + `dlsym`: rejected due to O(methods) boilerplate and runtime symbol-lookup fragility.
- Continuing execution after a trap on the same instance: rejected because traps skip `defer` and may leave state half-mutated.

## Consequences
- Eliminates all `dlsym` plumbing and string symbol names.
- Blood traps (bounds check, integer overflow, `@budget` violations, `requires`/`ensures` contracts) become structured, reproducible engine diagnostics instead of crashes or silent corruption.
