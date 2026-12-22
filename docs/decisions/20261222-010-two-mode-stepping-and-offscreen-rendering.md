# ADR 20261222-010: Two-Mode Honest Stepping & Auto-Selected Offscreen Rendering Backends

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Live experiments against Godot `4.8.stable` established:
- `godot --headless --write-movie` segfaults (`texture_2d_get` null) because `--headless` forces the dummy renderer.
- Platform event loops pump `DisplayServer.process_events()` outside main-loop iterations; blocking `_process` on a socket wait starves OS window events and risks physics catch-up bursts.
- Granting one idle frame to a paused `SceneTree` (60 Hz physics) at `--fixed-fps 30 / 60 / 120` runs **2 / 1 / 0** gameplay physics callbacks per idle frame, and `Engine.get_physics_frames()` keeps advancing while paused.

## Decision
1. **Two honest stepping modes** (never block `_process` in an interactive window):
   - **Deterministic Mode** (`test`, `shot`, `movie`, `replay`): launch with `--fixed-fps N` matching physics tick rate; park cleanly at the `SceneTree.process_frame` boundary with a **lease timeout** (`bridge_orphaned` nonzero exit if client dies); call `force_draw` explicitly for `shot` under `--disable-render-loop`; return structured `no_renderer` if `shot` is requested under `--headless`; run `--write-movie` continuously over a finite frame count / `InputFrame` tape. Expose explicit `step_ticks(n)` (pure simulation), `step_frames(n)` (reports actual `physics_ticks` + `process_frames`), `step_until(predicate, max_ticks)`, and `replay(tape)`.
   - **Interactive `bloodot dev` Mode**: nonblocking poll each frame from a `PROCESS_MODE_ALWAYS` bridge node; `pause`/`step` uses `SceneTree.paused` + tick credits and explicitly reports `"exact": false`.
2. **Rendering backend selection**: `bloodot doctor` / `shot` / `movie` auto-selects GPU or `xvfb-run` + Lavapipe/llvmpipe, stamps `backend` into every shot's JSON metadata, prefers structural/invariant visual assertions (non-blank, region color, screen rects from `scene.bounds`), and keys golden PNGs per backend.

## Alternatives Considered
- Blocking socket poll inside `_process` across all modes: rejected because it freezes desktop windows, breaks `--write-movie`, and leaves orphan Godot processes on client crashes.
- Claiming exact lockstep determinism for arbitrary native Godot scenes: rejected as technically false.

## Consequences
- Reliable screenshots, contact sheets, and movies on both developer desktops and headless Linux CI without hanging windows or zombie processes.
