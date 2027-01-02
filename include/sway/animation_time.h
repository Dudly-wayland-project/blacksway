#ifndef SWAY_ANIMATION_TIME_H
#define SWAY_ANIMATION_TIME_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

bool sway_animation_time_to_ns(const struct timespec *ts, int64_t *out);

/*
 * Return the latest vblank-grid time not after now, or fallback_ms when the
 * output has no usable presentation timing.
 */
double sway_animation_vblank_ms(const struct timespec *last_presentation,
	uint32_t refresh_nsec, const struct timespec *now, double fallback_ms);

#endif
