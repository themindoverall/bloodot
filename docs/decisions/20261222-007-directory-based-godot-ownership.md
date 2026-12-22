# ADR 20261222-007: Directory-Based Godot Project Ownership (`godot/` Committed, `godot/_gen/` Generated)

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Generating the entire Godot project inside a disposable `.bloodot/godot/` directory breaks real game assets: Godot stores user import settings (`.import`—filter, mipmaps, loop points) and resource identities (`.uid`) next to source files, and the Godot Editor writes in place. Conversely, per-file `mode = "generated" | "native"` configuration mixes generated and hand-edited files in the same tree.

## Decision
Enforce ownership strictly by directory location:
- `godot/` is **committed and human/artist/editor-owned**: `project.godot` (managed sections updated cleanly by `bloodot sync`), `assets/`, `scenes/`, `shaders/`, `.import`, and `.uid` sidecars.
- `godot/_gen/` is **gitignored and Bloodot-owned**: `.gdextension`, `bin/`, Blood-compiled `.tscn` scenes, and procedural assets.
- `godot/.godot/` is **gitignored** replaceable engine cache.
- Assign **deterministic UIDs** (hashed from `project_id` + logical path) to all generated scenes and assets in `godot/_gen/` so committed artist scenes can reference them without UID churn across machines or clean checkouts.
- Provide `bloodot eject <scene>` to copy a generated scene into committed `godot/scenes/` when an artist takes over ownership.

## Alternatives Considered
- Disposable `.bloodot/godot/` build directory: rejected because it breaks `.import`/`.uid` sidecars and artist workflows.
- Unrestricted bidirectional `.tscn` sync: rejected as brittle and lossy.

## Consequences
- Code-first agent workflows and artist-driven Godot Editor workflows coexist cleanly with zero silent overwrites.
- Clean-checkout CI tests must verify that regenerating `godot/_gen/` + running `--import` resolves all UIDs referenced by committed scenes.
