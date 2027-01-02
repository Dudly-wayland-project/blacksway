#ifndef SWAY_XWAYLAND_SCALE_H
#define SWAY_XWAYLAND_SCALE_H

#include <stdbool.h>
#include <wayland-server-core.h>
#include <wlr/util/box.h>

/*
 * Per-output conversion between sway layout coordinates and the native pixel
 * coordinate space exposed to Xwayland. X clients draw in physical pixels;
 * scene trees are scaled back to layout units.
 */
struct sway_xwayland_region {
	struct wlr_box layout;
	struct wlr_box x;
	double scale;
};

struct sway_xwayland_region sway_xwayland_region_at_layout(
	double lx, double ly);
struct sway_xwayland_region sway_xwayland_region_at_x(int x, int y);

int sway_xwayland_to_x_x(const struct sway_xwayland_region *region,
	double lx);
int sway_xwayland_to_x_y(const struct sway_xwayland_region *region,
	double ly);
int sway_xwayland_to_x_width(const struct sway_xwayland_region *region,
	double width);
int sway_xwayland_to_x_height(const struct sway_xwayland_region *region,
	double height);
double sway_xwayland_to_layout_x(const struct sway_xwayland_region *region,
	int x);
double sway_xwayland_to_layout_y(const struct sway_xwayland_region *region,
	int y);
int sway_xwayland_to_layout_width(const struct sway_xwayland_region *region,
	int width);
int sway_xwayland_to_layout_height(const struct sway_xwayland_region *region,
	int height);

void sway_xwayland_outputs_init(struct wl_display *display);
void sway_xwayland_outputs_fini(void);
void sway_xwayland_outputs_update(void);
/* Returns 1 to admit, -1 to deny, 0 to continue the normal global policy. */
int sway_xwayland_filter_global(const struct wl_client *client,
	const struct wl_global *global);
void sway_xwayland_layout_changed(void);

void sway_xwayland_xsettings_init(void);
void sway_xwayland_xsettings_update(void);
void sway_xwayland_xsettings_fini(void);

#endif
