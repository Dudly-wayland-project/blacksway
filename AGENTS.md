# AGENTS.md

Guidance for AI agents and contributors working on **blacksway**.

blacksway is an independent fork of sway 1.12, written in C11 and built with
Meson/Ninja against wlroots 0.20.x. It keeps sway/i3 command and protocol
compatibility while adding NVIDIA-specific fixes:
`blackswayfx/`, `sway/nvidia.c`, `sway/desktop/dmabuf_implicit_barrier.c`, and
`sway/drm_policy.c`.

## Core Requirements

Every change must preserve or improve:

1. **Security** — Wayland clients, environment variables, and device nodes are
   untrusted input. Never introduce memory-safety bugs, fd leaks, privilege
   leaks, or unsafe parsing.
2. **Performance** — the compositor main loop is single-threaded and latency
   sensitive. Avoid blocking calls, stalls, or unnecessary work on hot paths.
3. **Readability** — keep code small, explicit, consistent with surrounding
   style, and documented where behavior is subtle.

## Security Rules

- Treat all client-supplied buffers, state, sizes, counts, and protocol values
  as untrusted. Validate bounds before arithmetic, indexing, or allocation.
- Do not use unbounded stack buffers or VLAs (`-Wvla` is enabled). Prefer
  `snprintf`, explicit length checks, and checked allocations.
- Never pass client-controlled strings to shells, `system()`, `popen()`, or
  format strings.
- Own resources explicitly:
  - check `malloc`/`calloc`/`strdup` failures;
  - close fds you opened and never close fds you do not own;
  - remove every `wl_listener` before its target is destroyed;
  - remove every `wl_event_source` before freeing its callback data;
  - free and unlink list entries on destroy/error paths.
- Respect Wayland object lifetimes. Do not keep pointers to surfaces, buffers,
  renderers, outputs, or config data across their destroy signals.
- Do not weaken the global filter or expose privileged globals to sandboxed
  clients. Do not bypass `filter_global()` restrictions.
- Environment variables are configuration, not trusted paths: validate them,
  fail closed when a safety policy cannot be applied, and document behavior.
- Never commit secrets, credentials, private keys, or local machine paths.

## Performance Rules

- The event loop is single-threaded. Avoid `sleep()`, busy loops, blocking I/O,
  or synchronous GPU waits in normal rendering paths.
- Keep `glFinish()` limited to `blackswayfx/render/fx_renderer/fx_pass.c` for
  NVIDIA GLES2 passes that lack an explicit `signal_timeline` and only while
  `nvidia_sync_workaround` is enabled. Do not add global GPU flushes.
- Keep the DRM exclusion path fail-closed without opening excluded devices
  during policy evaluation; device enumeration may use libdrm metadata, but
  open only allowed KMS nodes.
- Preserve damage tracking, direct scan-out, and timeline synchronization. Avoid
  full-output redraws, unnecessary format conversions, or per-frame allocations
  where existing code has a reusable path.
- Avoid O(n²) work over surfaces, outputs, containers, or DRM devices on every
  commit/frame; cache or index where practical.
- When touching hot paths, reason about per-frame cost and mention verification
  in the change description.

## Readability and Style Rules

- Follow the existing sway style: C11 + POSIX, tabs for indentation, braces on
  the same line, braces required for all `if`/`for`/`while` bodies, no GNU
  extensions. See `CONTRIBUTING.md` for details.
- Use descriptive names and a single clear responsibility per function.
- Explain *why* for driver workarounds, lifetime tricks, and non-obvious error
  handling. Do not comment obvious code.
- Use existing helpers (`sway_log`, `list_t`, `wl_list`, `parse_boolean`) rather
  than adding parallel utilities.
- Prefix new public sway helpers with `sway_`. Keep internal helpers `static`.
- Match the surrounding include/order/error-logging conventions.
- Update user-facing documentation when behavior or configuration changes:
  - `sway/sway.1.scd` for options, environment, and startup behavior;
  - `sway/sway.5.scd` for config commands;
  - `README*.md` / man pages for project naming and fork notices.

## Project-Specific Invariants

- **In-tree FX scene/renderer** (`blackswayfx/`)
  - Scene APIs are explicitly namespaced `blacksway_scene_*`; do not call or
    include wlroots `wlr_scene_*` APIs from sway or blackswayfx.
  - `blackswayfx` is compiled against wlroots 0.20.x private struct layouts
    (`-DWLR_PRIVATE=`). Re-audit copied scene/renderer code on wlroots bumps.
  - Public renderer entry points use `blacksway_fx_*`. Keep effect/slot APIs
    prefixed and documented before exposing them to sway.
  - NVIDIA `glFinish()` lives in the FX renderer pass submit path and is
    controlled by `blacksway_fx_renderer_set_nvidia_sync_workaround()`; it must
    apply only to NVIDIA with no `signal_timeline`.
  - Preserve the prefix-compatible layout of scene structs and keep scene
    ownership/damage/visibility invariants intact when extending nodes.
- **Animation and effect capture** (`sway/animation.c`,
  `blackswayfx/types/scene/blacksway_scene.c`, `blackswayfx/render/fx_renderer/`)
  - Animations are driven from the output repaint tick; avoid blocking work or
    per-frame heap allocations in the animation/effect render paths.
  - Effect framebuffers are cached per renderer with a bounded LRU
    (16 buffers / 128 MiB); keep cache eviction bounded and reset caches with
    renderer recreation.
  - Closing animations use cloned scene buffers that hold buffer references;
    release all listeners, snapshot nodes, shader references, and popup extras
    on finish/cancel/destroy paths.
  - Popup capture extras use `skip_render` on popup nodes; ensure extra
    listeners are removed before either the popup or effect tree is destroyed.
- **Workspace layout modes** (`include/sway/tree/layout.h`,
  `sway/tree/layout.c`)
  - Workspace layout mode and parameters live in `workspace->layout_state`;
    keep the matching snapshot field in `sway_workspace_state` updated so
    transactions and rendering use the same state.
  - Geometry shared by arrangement and transactions belongs in
    `sway/tree/layout.c`; avoid duplicating layout algorithms in
    `arrange.c` and `transaction.c`.
  - Mode conversion must preserve tile order and focus, never flatten a
    fullscreen container, and must restore the saved classic layout when
    returning to classic mode.
  - Master layout uses `workspace->tiling` order: the first
    `master_count` tiles are in the master area and the rest form the stack.
    Reset stale row fractions when tiles cross areas or change position, and
    keep transaction scene arrangement aligned with the pending boxes.
  - Scrolling layout also uses `workspace->tiling` order for columns/lanes;
    each column carries `scrolling_extent`, `scrolling_axis` selects horizontal
    strips or vertical lanes, and `workspace->layout_state.scrolling_offset` is
    kept clamped. Reveal the focused column on focus changes, keep offscreen
    columns disabled in both axes in the transaction scene arrangement, and
    avoid per-frame allocations in scrolling geometry. Multi-window columns
    use the axis inner layout (vertical rows for horizontal strips, horizontal
    rows for vertical lanes) or `L_TABBED` for tab groups.
- **Mouse tiling operations** (`sway/input/seatop_move_tiling.c`,
  `sway/input/seatop_resize_tiling.c`, `sway/input/seatop_pan_scrolling.c`)
  - Master/scrolling drop targets are computed from pending tile boxes rather
    than scene hit-testing so edge auto-scroll stays consistent while the strip
    moves. Keep drag edge-scroll timers in `wl_event_source` and remove them in
    the seatop `end` path; never busy-wait or allocate per timer tick.
  - Resize seatops must route master/scrolling width/row changes through
    `container_resize_tiled()` so layout-specific fraction/extent logic runs.
- **Pre-placement window rules** (`sway/commands/window_rule.c`,
  `sway/criteria.c`, `sway/tree/view.c`)
  - `window_rule` properties are evaluated before initial placement, in config
    order with later rules overriding earlier ones; they must not rely on the
    container already being tiled/floating.
  - `default_floating yes` must add directly to the floating list rather than
    splitting a tiling tree first. Floating toggle restores the saved tiling
    slot/extent for master, dwindle, and scrolling workspaces.
- **NVIDIA DRM detection** (`sway/nvidia.c`)
  - `sway_renderer_is_nvidia()` checks the renderer DRM fd driver name; keep it
    free of rendering-side effects.
- **Implicit DMA-BUF barrier** (`sway/desktop/dmabuf_implicit_barrier.c`)
  - Only active for NVIDIA renderers and controlled by
    `nvidia_sync_workaround`.
  - Skip surfaces using explicit sync (`wp_linux_drm_syncobj_v1`).
  - Lock pending surface state only when an unsignaled DMA-BUF plane fence is
    actually found; always remove fd event sources and unlock in all paths.
- **DRM device policy** (`sway/drm_policy.c`)
  - Only applies to native DRM sessions (`WLR_BACKENDS` unset or `drm` with
    optional `libinput`).
  - Never silently fall back to automatic discovery when exclusions are
    configured and unsafe; fail startup with a clear error.
  - `SWAY_DRM_IGNORED_PCI_ADDRESSES` and `SWAY_DRM_IGNORED_DEVICES` are read at
    startup only. `WLR_DRM_DEVICES` is ignored while policy is active.
  - `sway_backend_start()` must mark the monitor as started after success.
- **Compatibility naming**
  - The project name is `blacksway`, but command names, config paths, IPC names,
    `SWAYSOCK`, and `swaymsg`/`swaybar`/`swaynag` remain unchanged for
    compatibility unless explicitly requested otherwise.

## Build and Verification

Always build your changes with the project's warning-as-error settings:

```sh
meson setup build
ninja -C build
```

If Meson is already configured:

```sh
ninja -C build
```

Lightweight checks that work without NVIDIA hardware or a real seat:

```sh
# Config validation (headless + software renderer)
WLR_BACKENDS=headless WLR_RENDERER=pixman sway -C -c /path/to/config

# Runtime smoke test: start sway with headless/pixman, then use swaymsg
```

Before handing off a change:

- run `ninja -C build`;
- run `meson test -C build` if tests exist;
- run a headless config/runtime smoke test when touching startup, config, or
  IPC;
- check `git diff --check` for whitespace errors;
- update docs/tests when behavior, environment variables, or diagnostics change;
- report anything not tested (especially real NVIDIA/hybrid-GPU behavior).

Known environment limits: this workspace may not have NVIDIA hardware. Do not
claim NVIDIA-specific runtime validation unless it was actually performed on
NVIDIA hardware. Use `WLR_RENDER_NO_EXPLICIT_SYNC=1` to exercise the fallback
path on a real NVIDIA machine.
