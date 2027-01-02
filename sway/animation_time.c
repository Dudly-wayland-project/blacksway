#include <limits.h>
#include "sway/animation_time.h"

bool sway_animation_time_to_ns(const struct timespec *ts, int64_t *out) {
	if (!ts || !out || ts->tv_sec < 0 || ts->tv_nsec < 0 ||
			ts->tv_nsec >= 1000000000L) {
		return false;
	}
	if (ts->tv_sec > (INT64_MAX - ts->tv_nsec) / 1000000000LL) {
		return false;
	}
	*out = (int64_t)ts->tv_sec * 1000000000LL + ts->tv_nsec;
	return true;
}

double sway_animation_vblank_ms(const struct timespec *last_presentation,
		uint32_t refresh_nsec, const struct timespec *now,
		double fallback_ms) {
	if (!last_presentation || !now || refresh_nsec == 0) {
		return fallback_ms;
	}
	int64_t last_ns = 0;
	int64_t now_ns = 0;
	if (!sway_animation_time_to_ns(last_presentation, &last_ns) ||
			last_ns == 0 || !sway_animation_time_to_ns(now, &now_ns) ||
			now_ns < last_ns) {
		return fallback_ms;
	}
	int64_t refresh_ns = (int64_t)refresh_nsec;
	int64_t periods = (now_ns - last_ns) / refresh_ns;
	return (double)(last_ns + periods * refresh_ns) / 1000000.0;
}
