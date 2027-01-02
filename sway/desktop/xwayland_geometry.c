#include <math.h>
#include "sway/xwayland_scale.h"

static int scaled(double value) {
	return (int)lround(value);
}

int sway_xwayland_to_x_x(const struct sway_xwayland_region *region,
		double lx) {
	return region->x.x + scaled((lx - region->layout.x) * region->scale);
}

int sway_xwayland_to_x_y(const struct sway_xwayland_region *region,
		double ly) {
	return region->x.y + scaled((ly - region->layout.y) * region->scale);
}

int sway_xwayland_to_x_width(const struct sway_xwayland_region *region,
		double width) {
	if (region->layout.width > 0 &&
			width == region->layout.width) {
		return region->x.width;
	}
	return scaled(width * region->scale);
}

int sway_xwayland_to_x_height(const struct sway_xwayland_region *region,
		double height) {
	if (region->layout.height > 0 &&
			height == region->layout.height) {
		return region->x.height;
	}
	return scaled(height * region->scale);
}

double sway_xwayland_to_layout_x(const struct sway_xwayland_region *region,
		int x) {
	return region->layout.x + (x - region->x.x) / region->scale;
}

double sway_xwayland_to_layout_y(const struct sway_xwayland_region *region,
		int y) {
	return region->layout.y + (y - region->x.y) / region->scale;
}

int sway_xwayland_to_layout_width(const struct sway_xwayland_region *region,
		int width) {
	if (region->x.width > 0 && width == region->x.width) {
		return region->layout.width;
	}
	return scaled(width / region->scale);
}

int sway_xwayland_to_layout_height(const struct sway_xwayland_region *region,
		int height) {
	if (region->x.height > 0 && height == region->x.height) {
		return region->layout.height;
	}
	return scaled(height / region->scale);
}
