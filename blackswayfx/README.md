# blackswayfx

In-tree effect scene graph and GLES2 renderer foundation for blacksway.

## Origin and license

This directory is a blacksway-maintained fork derived from
[SceneFX](https://github.com/wlrfx/scenefx) 0.5 (MIT) and the wlroots 0.20.3
scene helpers (MIT). See `LICENSE` for the upstream copyright and license text.

The project is maintained as part of blacksway rather than consumed as an
external dependency.

## Namespace and ABI

- Public scene APIs are exposed as `blacksway_scene_*`; public renderer entry
  points use `blacksway_fx_*`.
- The library is compiled against wlroots 0.20.x unstable/private layouts and is
  pinned to that minor series. Re-audit copied scene/renderer code when
  upgrading wlroots.
- Shaders are embedded into the binary at build time.

## Current features

- In-tree `blacksway_scene_*` scene graph and `blacksway_fx_*` GLES2 renderer
  with NVIDIA synchronization hook.
- Config-driven rounded corners, rounded-following borders, shadows and blur
  with optimized blur caching.
- Layer-shell effects (`blur`, shadows, corner radius).
- Custom window effect shaders with offscreen window capture, custom uniforms,
  renderer-local compile cache, GPU-reset-safe lazy recompilation and fallback
  to normal rendering on compile failure.
- Window animations for open/close, move/resize, workspace switching,
  scratchpad show/hide, and layer-shell map/unmap, with built-in
  popin/zoom/slide/fade styles, Umbriel-derived spring/easing curves, close
  snapshots, and custom animation shaders.
- XDG popup capture through window effect capture extras.
