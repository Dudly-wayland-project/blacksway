#include <assert.h>
#include <math.h>
#include "sway/animation_time.h"

static struct timespec make_time(time_t sec, long nsec) {
	return (struct timespec){ .tv_sec = sec, .tv_nsec = nsec };
}

int main(void) {
	struct timespec last = make_time(10, 0);
	struct timespec now = make_time(10, 40000000);
	double sample = sway_animation_vblank_ms(&last, 16000000, &now, -1.0);
	assert(fabs(sample - 10032.0) < 1e-9);

	now = make_time(10, 15999999);
	sample = sway_animation_vblank_ms(&last, 16000000, &now, -1.0);
	assert(fabs(sample - 10000.0) < 1e-9);

	now = make_time(9, 999000000);
	assert(sway_animation_vblank_ms(&last, 16000000, &now, 123.5) == 123.5);
	now = make_time(10, 40000000);
	assert(sway_animation_vblank_ms(&last, 0, &now, 123.5) == 123.5);
	assert(sway_animation_vblank_ms(NULL, 16000000, &now, 123.5) == 123.5);

	struct timespec zero = {0};
	assert(sway_animation_vblank_ms(&zero, 16000000, &now, 42.0) == 42.0);
	return 0;
}
