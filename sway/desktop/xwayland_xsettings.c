#include <math.h>
#include <stdbool.h>
#include <string.h>
#include "sway/xwayland_xsettings.h"

struct xsettings_writer {
	uint8_t *data;
	size_t size;
	size_t offset;
	bool failed;
};

static void put_bytes(struct xsettings_writer *writer,
		const uint8_t *bytes, size_t length) {
	if (writer->failed) {
		return;
	}
	if (length > writer->size - writer->offset) {
		writer->failed = true;
		return;
	}
	memcpy(writer->data + writer->offset, bytes, length);
	writer->offset += length;
}

static void put_u8(struct xsettings_writer *writer, uint8_t value) {
	put_bytes(writer, &value, 1);
}

static void put_u32(struct xsettings_writer *writer, uint32_t value) {
	uint8_t bytes[4] = {
		(uint8_t)(value & 0xff),
		(uint8_t)((value >> 8) & 0xff),
		(uint8_t)((value >> 16) & 0xff),
		(uint8_t)((value >> 24) & 0xff),
	};
	put_bytes(writer, bytes, sizeof(bytes));
}

static void put_header(struct xsettings_writer *writer, uint8_t type,
		const char *name, uint32_t serial) {
	size_t length = strlen(name);
	put_u8(writer, type);
	put_u8(writer, 0);
	put_u8(writer, (uint8_t)(length & 0xff));
	put_u8(writer, (uint8_t)((length >> 8) & 0xff));
	put_bytes(writer, (const uint8_t *)name, length);
	while ((writer->offset & 3) != 0) {
		put_u8(writer, 0);
	}
	put_u32(writer, serial);
}

static void put_integer(struct xsettings_writer *writer, const char *name,
		int32_t value, uint32_t serial) {
	put_header(writer, 0, name, serial);
	put_u32(writer, (uint32_t)value);
}

size_t sway_xwayland_xsettings_encode(uint8_t *data, size_t size,
		uint32_t serial, double scale) {
	if (!data || size == 0 || !isfinite(scale)) {
		return 0;
	}
	double effective = scale > 1.0 ? scale : 1.0;
	int32_t window_scale = (int32_t)floor(effective);
	if (window_scale < 1) {
		window_scale = 1;
	}
	int32_t xft_dpi = (int32_t)lround(96.0 * 1024.0 * effective);
	int32_t unscaled_dpi = (int32_t)lround((double)xft_dpi / window_scale);

	struct xsettings_writer writer = {
		.data = data,
		.size = size,
	};
	put_u8(&writer, 0); // little endian
	put_u8(&writer, 0);
	put_u8(&writer, 0);
	put_u8(&writer, 0);
	put_u32(&writer, serial);
	put_u32(&writer, 3);
	put_integer(&writer, "Gdk/WindowScalingFactor", window_scale, serial);
	put_integer(&writer, "Gdk/UnscaledDPI", unscaled_dpi, serial);
	put_integer(&writer, "Xft/DPI", xft_dpi, serial);
	return writer.failed ? 0 : writer.offset;
}
