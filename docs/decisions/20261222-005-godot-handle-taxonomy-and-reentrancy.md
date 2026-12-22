# ADR 20261222-005: Honest Godot Handle Taxonomy & Reentrancy Policy

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Blood's `.clone()` is structural and cannot hook Godot reference counts, while untyped `ObjectPtr` invites use-after-free and wrong-class method calls. Additionally, any Godot operation capable of invoking user/GDScript code (`emit_signal`, `add_child`, property setters) can synchronously re-enter a Blood instance while its `std.hot` box is `TAKEN`.

## Decision
1. **Distinct ownership handle types:**
   - `gd.<Node>` (`@derive(Copy)` weak handle `{ id, ptr }`): SceneTree owns the node; dev/test builds validate `object_get_instance_from_id(id)` and trap `dead_object` (firewalled).
   - `bloodot.Fresh<T>` (`linear struct`): newly constructed unparented node; must be consumed by `parent.add_child(move n) -> T` or `n.free()`.
   - `bloodot.Ref<T>` (`linear struct`): strong reference to `RefCounted` with explicit `r.share()` (+1) and `r.release()` (-1) or `move` into a setter.
   - `bloodot.Weak<T>`, `bloodot.Path<T>`, and `linear bloodot.Connection`.
2. **Reentrancy policy:**
   - Default simulation nodes to **`Step -> Commit -> Present`** (pure tick cannot call the engine; state commits via `box_put` before presentation/signals run).
   - On the direct effectful path (`Me<Base, OutSignals>`), buffer `me.emit(...)` in a per-call deferred outbox flushed after `box_put`.
   - If a synchronous engine call re-enters a busy instance: enqueue void/signal calls onto a bounded FIFO inbox (drained after commit); return a structured `bloodot_reentrant` error for value-returning synchronous calls.

## Alternatives Considered
- Single universal `ObjectPtr`: rejected as unsafe and dishonest about ownership.
- Holding a mutex across `emit_signal`: rejected because synchronous GDScript listeners calling back into the emitter would deadlock.

## Consequences
- Orphan node leaks and forgotten `RefCounted` releases become compile-time errors.
- Re-entrancy behavior is explicit, deadlock-free, and directly testable.
