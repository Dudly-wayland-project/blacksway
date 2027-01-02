#include <assert.h>
#include <math.h>
#include "sway/xwayland_scale.h"

static void test_integer_scale(void) {
	struct sway_xwayland_region region = {
		.layout = { .x = 0, .y = 0, .width = 1920, .height = 1080 },
		.x = { .x = 0, .y = 0, .width = 3840, .height = 2160 },
		.scale = 2.0,
	};
	assert(sway_xwayland_to_x_x(&region, 100) == 200);
	assert(sway_xwayland_to_x_y(&region, 50) == 100);
	assert(sway_xwayland_to_x_width(&region, 640) == 1280);
	assert(sway_xwayland_to_x_height(&region, 360) == 720);
	assert(sway_xwayland_to_x_width(&region, 1920) == 3840);
	assert(sway_xwayland_to_layout_x(&region, 200) == 100.0);
	assert(sway_xwayland_to_layout_y(&region, 100) == 50.0);
	assert(sway_xwayland_to_layout_width(&region, 1280) == 640);
	assert(sway_xwayland_to_layout_height(&region, 720) == 360);
	assert(sway_xwayland_to_layout_width(&region, 3840) == 1920);
}

static void test_fractional_scale_negative_origin(void) {
	struct sway_xwayland_region region = {
		.layout = { .x = -1920, .y = -1080, .width = 1280, .height = 720 },
		.x = { .x = 3840, .y = 0, .width = 1920, .height = 1080 },
		.scale = 1.5,
	};
	assert(sway_xwayland_to_x_x(&region, -1920) == 3840);
	assert(sway_xwayland_to_x_width(&region, 400) == 600);
	assert(sway_xwayland_to_x_height(&region, 200) == 300);
	assert(sway_xwayland_to_layout_width(&region, 600) == 400);
	assert(sway_xwayland_to_layout_height(&region, 300) == 200);
	assert(sway_xwayland_to_layout_width(&region, 1920) == 1280);
	assert(fabs(sway_xwayland_to_layout_x(&region, 3840) + 1920.0) < 1e-9);
	assert(fabs(sway_xwayland_to_layout_y(&region, 300) + 880.0) < 1e-9);
}

int main(void) {
	test_integer_scale();
	test_fractional_scale_negative_origin();
	return 0;
}
