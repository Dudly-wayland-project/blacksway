#ifndef _SWAY_NVIDIA_H
#define _SWAY_NVIDIA_H

#include <stdbool.h>

struct wlr_renderer;

/**
 * Returns true when the renderer uses the NVIDIA DRM driver.
 */
bool sway_renderer_is_nvidia(struct wlr_renderer *renderer);

#endif
