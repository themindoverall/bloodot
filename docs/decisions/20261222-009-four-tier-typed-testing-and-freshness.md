# ADR 20261222-009: Four-Tier Test Pyramid with Typed Blood Integration Tests, 3-Way Build Hash & Verdict-Cache Bypass

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Plain `blood test` does not rebuild the GDExtension `cdylib` or track changes to `.tscn`, `.png`, or Godot binaries, and Blood caches passing test verdicts (`BLOOD_NO_VERDICT_CACHE=1` bypasses the cache). Meanwhile, declarative JSON scenario DSLs quickly accumulate conditionals, waits, and assertions without a type checker.

## Decision
1. **Tier 0** (pure `sim` + `verify` + `@budget(max_heap_allocs: 0)` wrappers) and **Tier 1** (`provide { gd.Mock }`) run directly via `blood test`.
2. **Tier 2** (`--tag godot`, headless) and **Tier 3** (`--tag rendered`, visual) are authored as **typed Blood tests** (using generated `Path<T>` constants) orchestrated by `bloodot test`:
   - Runs `sync -> build cdylib -> BLOOD_NO_VERDICT_CACHE=1 blood test --tag ...`.
   - Enforces a **3-way build-hash handshake** (`runner_expected == embedded_glue_const == loaded_extension_hello_hash` + session nonce) so an old `.so` can never spoof freshness.
   - Runs a per-test **leak check** confirming hot-box live count and Godot orphan-node count return to baseline between tests in a shared Godot process (with `--isolate` for process-per-test).
3. Invoking Tier 2/3 tests directly via `blood test` without a valid `bloodot test` session fails fast with an actionable error (never silently passing or substituting a mock).
4. Reserve JSON strictly for portable **data**: per-physics-tick `InputFrame` replay tapes (usable in Tier 0 `sim`, `bloodot run --tape`, `shot`, `movie`, and Tier 2/3), goldens, and visual failure **evidence bundles** (`actual.png`, `expected.png`, `diff.png`, `contact-sheet.png`, `scene-tree.json`, `properties.json`, `events.jsonl`, `performance.json`, `replay.json`).

## Alternatives Considered
- Declarative JSON scenario language: rejected as an untyped mini-language.
- Running Godot directly inside plain `blood test`: rejected due to stale `.so` and cached-verdict hazards.

## Consequences
- Eliminates stale-binary test passes while preserving compile-time type safety for assertions and scene paths.
- Visual and engine failures yield immediately inspectable evidence bundles for AI agents.
