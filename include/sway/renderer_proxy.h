#ifndef _SWAY_RENDERER_PROXY_H
#define _SWAY_RENDERER_PROXY_H

#include <stdbool.h>

struct wlr_renderer;

/**
 * Wraps the renderer to work around GPU driver synchronization issues.
 *
 * On NVIDIA GLES2 renderers, render passes without an explicit signal timeline
 * complete with glFinish() instead of glFlush(). This works around the
 * proprietary driver ignoring implicit fences for composed frames.
 *
 * Returns the original renderer unchanged when no workaround is needed.
 */
struct wlr_renderer *sway_renderer_proxy_create(struct wlr_renderer *renderer);

/**
 * Returns true when the renderer uses the NVIDIA DRM driver.
 */
bool sway_renderer_is_nvidia(struct wlr_renderer *renderer);

#endif
