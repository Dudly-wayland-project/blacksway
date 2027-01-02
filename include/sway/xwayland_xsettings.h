#ifndef SWAY_XWAYLAND_XSETTINGS_H
#define SWAY_XWAYLAND_XSETTINGS_H

#include <stddef.h>
#include <stdint.h>

/*
 * Encode the _XSETTINGS_SETTINGS property for the given interface scale.
 * Returns the encoded length, or 0 if the buffer is too small.
 */
size_t sway_xwayland_xsettings_encode(uint8_t *data, size_t size,
	uint32_t serial, double scale);

#endif
