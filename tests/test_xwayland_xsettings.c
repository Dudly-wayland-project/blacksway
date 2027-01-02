#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "sway/xwayland_xsettings.h"

static uint16_t read_u16(const uint8_t *p) {
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t find_integer(const uint8_t *data, size_t size,
		const char *wanted) {
	size_t pos = 12;
	uint32_t count = read_u32(data + 8);
	for (uint32_t i = 0; i < count; i++) {
		assert(pos + 4 <= size);
		uint8_t type = data[pos];
		uint16_t name_len = read_u16(data + pos + 2);
		pos += 4;
		assert(pos + name_len <= size);
		const char *name = (const char *)(data + pos);
		pos += name_len;
		while ((pos & 3) != 0) {
			pos++;
		}
		assert(pos + 4 <= size);
		pos += 4; // serial
		if (type == 0) {
			assert(pos + 4 <= size);
			int32_t value = (int32_t)read_u32(data + pos);
			pos += 4;
			if (name_len == strlen(wanted) &&
					memcmp(name, wanted, name_len) == 0) {
				return value;
			}
		} else {
			assert(pos + 4 <= size);
			uint32_t len = read_u32(data + pos);
			pos += 4 + len;
			while ((pos & 3) != 0) {
				pos++;
			}
		}
	}
	return INT32_MIN;
}

int main(void) {
	uint8_t data[224] = {0};
	size_t size = sway_xwayland_xsettings_encode(data, sizeof(data), 7, 2.0);
	assert(size > 12 && size <= sizeof(data));
	assert(data[0] == 0);
	assert(read_u32(data + 4) == 7);
	assert(read_u32(data + 8) == 3);
	assert(find_integer(data, size, "Gdk/WindowScalingFactor") == 2);
	assert(find_integer(data, size, "Gdk/UnscaledDPI") == 98304);
	assert(find_integer(data, size, "Xft/DPI") == 196608);

	size = sway_xwayland_xsettings_encode(data, sizeof(data), 8, 1.5);
	assert(size > 12);
	assert(find_integer(data, size, "Gdk/WindowScalingFactor") == 1);
	assert(find_integer(data, size, "Gdk/UnscaledDPI") == 147456);
	assert(find_integer(data, size, "Xft/DPI") == 147456);

	uint8_t tiny[16] = {0};
	assert(sway_xwayland_xsettings_encode(tiny, sizeof(tiny), 1, 2.0) == 0);
	return 0;
}
