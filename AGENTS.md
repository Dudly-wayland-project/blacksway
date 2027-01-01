# AGENTS.md

Guidance for AI agents and contributors working on **blacksway**.

blacksway is an independent fork of sway 1.12, written in C11 and built with
Meson/Ninja against wlroots 0.20.x. It keeps sway/i3 command and protocol
compatibility while adding NVIDIA-specific fixes:
`sway/renderer_proxy.c`, `sway/desktop/dmabuf_implicit_barrier.c`, and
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
- Keep `glFinish()` limited to `renderer_proxy.c` for NVIDIA GLES2 passes that
  lack an explicit `signal_timeline`. Do not add global GPU flushes.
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

- **NVIDIA renderer proxy** (`sway/renderer_proxy.c`)
  - Only wraps NVIDIA DRM + GLES2 renderers.
  - Must forward all `wlr_renderer_impl` methods and `events.lost`.
  - Calls `glFinish()` before real pass submission only when the pass has no
    `signal_timeline` and `nvidia_sync_workaround` is enabled.
  - This relies on wlroots 0.20.x GLES2 keeping the EGL context current for the
    pass lifetime; recheck on any wlroots version bump.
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
