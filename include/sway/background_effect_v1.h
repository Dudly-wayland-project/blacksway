#ifndef SWAY_BACKGROUND_EFFECT_V1_H
#define SWAY_BACKGROUND_EFFECT_V1_H

#include <stdbool.h>
#include <pixman.h>

struct wl_display;
struct wlr_surface;

void sway_background_effect_manager_create(struct wl_display *display);
void sway_background_effect_manager_fini(void);

/*
 * Returns true when the client created a background effect object and has
 * committed its blur region. An empty region is still an explicit request for
 * no blur and must not fall back to the compositor rule's full rectangle.
 */
bool sway_background_effect_get_blur_region(struct wlr_surface *surface,
	const pixman_region32_t **region);

#endif
