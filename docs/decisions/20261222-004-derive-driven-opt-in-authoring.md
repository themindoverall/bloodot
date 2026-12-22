# ADR 20261222-004: Derive-Driven Opt-In Authoring (`Class`, `Signals`, `Msg`, `Method`)

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Experiments in Blood `0.0.19` established:
- Traits are strictly pure (`needs` on trait/impl methods is refused).
- User packages can define `@deriver(pkg.fn, attrs: ..., uses: [...])` on `struct`, `enum`, and `fn` (`DefShape.Fn` exposes typed `FnSig`, conventions, return type, `needs`, `fails`, and doc comments; `DerivePlan.Define` emits callable adapters).
- `blood --json map --sig` returns rendered signature strings rather than a typed AST.
- `AttrValue` has no list literal variant, and field-level `attr_fn` binds `Self` to the *field* type rather than the enclosing struct (rejecting `(mut Struct, Field)` setters; header-level `changed: fn(mut Self, str)` compiles).
- `DerivePlan.Define` on `fn T.m` emits `Method_for_m` (dropping receiver `T`), causing `duplicate_definition` if two classes in the same namespace define methods with the same name.

## Decision
1. Author classes with `@derive(bloodot.Class)` using explicit opt-in `@bloodot.Class(export, hint: "...")` on fields (`pub` does not implicitly expose fields to Godot).
2. Author outgoing signals with `@derive(bloodot.Signals)` and incoming signals with `@derive(bloodot.Msg)`.
3. Author exposed methods with `@derive(bloodot.Method)`, using `@bloodot.Method(get: "prop")` / `@bloodot.Method(set: "prop")` (`Str` attributes) for custom/computed properties (plus optional header `@bloodot.Class(changed: ...)` for invalidation).
4. `bloodot gen` discovers `Method_for_*` companion names only—never parsing formatted signature strings.
5. Enforce **one Bloodot class per namespace** in `bloodot check` until Blood upstream qualifies `DerivePlan.Define` names with the receiver type (or `DerivePlan.Items` emits receiver-prefixed names).

## Alternatives Considered
- Handwritten `bloodot.schema.Class` builders for every class: rejected due to redundant duplication of field names/types.
- Auto-binding every `pub fn` via `blood --json map --sig`: rejected because Blood visibility ≠ Godot scripting surface and string parsing is brittle.

## Consequences
- Cuts per-class boilerplate by ~80% with compiler-checked AST signatures and zero string signature parsing.
- One-class-per-namespace is a clean starter convention that avoids `DerivePlan.Define` name collisions today.
