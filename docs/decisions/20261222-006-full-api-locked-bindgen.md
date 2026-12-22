# ADR 20261222-006: Full-API Locked Godot Bindgen (`gd` Package) with Phase 1 Benchmark Gate

- **Date:** 2026-12-22
- **Status:** Accepted (subject to Phase 1 benchmark gate)
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Selective bindgen schemes all introduce painful tradeoffs:
- Regex/token scanning for `gd.<Class>` hits false positives in comments/strings and misses indirect signature types.
- Manual `[bindings] profile + classes` lists create friction whenever an agent reaches for a new class (e.g., `RenderingServer`).
- `blood --json check` returns formatted diagnostic strings with at most one `unbound_name` per definition, making diagnostic-driven discovery slow and fragile.

Meanwhile, benchmarking Blood `0.0.19` on a synthetic 800-class × 20-method package (16,000 fns, 1.46 MB) measured **0.87s cold `blood check`**, **7 ms warm**, **42 ms incremental**, and **188 KB `--dev` binary** (unused thunks dead-code eliminated).

## Decision
Generate the full `extension_api_with_docs.json` surface into a cached external `gd` dependency package outside workspace members (so `blood map` and agent searches are not cluttered by 16k symbols), pinned in `bloodot.lock` by `(godot_version, api_sha256, generator_version)`. Use lazy per-thunk method-bind lookup and C-side interned `StringName` IDs so dead-code elimination and startup time stay fast.

## Alternatives Considered
- Source token scanning (`gd.<Class>`).
- Explicit `[bindings]` profiles + class lists in `bloodot.toml`.
- Multi-round `unbound_name` scraping from `blood --json check`.

## Consequences
- Zero allowlist friction for developers and AI agents; every Godot class and server is immediately available and typed.
- **Verification Gate (Phase 1):** Benchmark full bindgen with genuine ptrcall thunks. If cold `blood check` exceeds ~3s, supersede this ADR with opaque-handle stubs + declared profiles (`minimal`, `2d`, `3d`, `ui`, `full`).
