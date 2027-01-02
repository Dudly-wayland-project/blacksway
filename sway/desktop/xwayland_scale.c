#define _POSIX_C_SOURCE 200809L
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/util/box.h>
#include "list.h"
#include "log.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/root.h"
#include "sway/xwayland_scale.h"
#include "sway/xwayland_xsettings.h"
#include "xdg-output-unstable-v1-protocol.h"

static int scaled(double value) {
	return (int)lround(value);
}

static double output_scale(const struct wlr_output *output) {
	return output && output->scale > 0.0 ? output->scale : 1.0;
}

static void layout_space_context(struct wlr_box *extents,
		double *position_scale) {
	*extents = (struct wlr_box){0};
	if (root && root->output_layout) {
		wlr_output_layout_get_box(root->output_layout, NULL, extents);
	}
	*position_scale = 1.0;
	if (!root) {
		return;
	}
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output) {
			continue;
		}
		double scale = output_scale(output->wlr_output);
		if (scale > *position_scale) {
			*position_scale = scale;
		}
	}
}

static void region_for_output(struct sway_output *output,
		const struct wlr_box *extents, double position_scale,
		struct sway_xwayland_region *region) {
	struct wlr_box layout = {0};
	wlr_output_layout_get_box(root->output_layout, output->wlr_output,
		&layout);
	struct wlr_box x = {
		.x = scaled((layout.x - extents->x) * position_scale),
		.y = scaled((layout.y - extents->y) * position_scale),
	};
	wlr_output_transformed_resolution(output->wlr_output,
		&x.width, &x.height);
	*region = (struct sway_xwayland_region){
		.layout = layout,
		.x = x,
		.scale = output_scale(output->wlr_output),
	};
}

static struct sway_output *output_nearest_layout(double lx, double ly) {
	struct sway_output *best = NULL;
	double best_distance = HUGE_VAL;
	for (int i = 0; root && i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output) {
			continue;
		}
		struct wlr_box box = {0};
		wlr_output_layout_get_box(root->output_layout,
			output->wlr_output, &box);
		if (wlr_box_contains_point(&box, lx, ly)) {
			return output;
		}
		double dx = lx < box.x ? box.x - lx :
			(lx >= box.x + box.width ? lx - (box.x + box.width - 1) : 0);
		double dy = ly < box.y ? box.y - ly :
			(ly >= box.y + box.height ? ly - (box.y + box.height - 1) : 0);
		double distance = dx * dx + dy * dy;
		if (distance < best_distance) {
			best = output;
			best_distance = distance;
		}
	}
	return best;
}

static struct sway_output *output_nearest_x(int x, int y) {
	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	struct sway_output *best = NULL;
	double best_distance = HUGE_VAL;
	for (int i = 0; root && i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output) {
			continue;
		}
		struct sway_xwayland_region region;
		region_for_output(output, &extents, position_scale, &region);
		if (wlr_box_contains_point(&region.x, x, y)) {
			return output;
		}
		double dx = x < region.x.x ? region.x.x - x :
			(x >= region.x.x + region.x.width ?
				x - (region.x.x + region.x.width - 1) : 0);
		double dy = y < region.x.y ? region.x.y - y :
			(y >= region.x.y + region.x.height ?
				y - (region.x.y + region.x.height - 1) : 0);
		double distance = dx * dx + dy * dy;
		if (distance < best_distance) {
			best = output;
			best_distance = distance;
		}
	}
	return best;
}

struct sway_xwayland_region sway_xwayland_region_at_layout(
		double lx, double ly) {
	struct sway_output *output = output_nearest_layout(lx, ly);
	if (!output) {
		struct sway_xwayland_region fallback = {
			.layout = {0},
			.x = {0},
			.scale = 1.0,
		};
		return fallback;
	}
	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	struct sway_xwayland_region region;
	region_for_output(output, &extents, position_scale, &region);
	return region;
}

struct sway_xwayland_region sway_xwayland_region_at_x(int x, int y) {
	struct sway_output *output = output_nearest_x(x, y);
	if (!output) {
		struct sway_xwayland_region fallback = {
			.layout = {0},
			.x = {0},
			.scale = 1.0,
		};
		return fallback;
	}
	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	struct sway_xwayland_region region;
	region_for_output(output, &extents, position_scale, &region);
	return region;
}

/* ---- Xwayland-only xdg-output manager ------------------------------- */

struct sway_xwayland_output_entry {
	struct wl_list link;
	struct wl_resource *resource;
	struct wlr_output *output;
	struct wl_listener output_destroy;
	struct wlr_box sent;
	bool sent_valid;
};

static struct {
	struct wl_global *global;
	struct wl_list entries;
	bool initialized;
} xwayland_outputs;

static void xwayland_output_entry_send(struct sway_xwayland_output_entry *entry,
		bool initial) {
	if (!entry->output) {
		return;
	}
	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	struct sway_output *sway_output = output_from_wlr_output(entry->output);
	if (!sway_output) {
		return;
	}
	struct sway_xwayland_region region;
	region_for_output(sway_output, &extents, position_scale, &region);
	struct wlr_box box = region.x;
	if (!initial && entry->sent_valid && wlr_box_equal(&box, &entry->sent)) {
		return;
	}
	entry->sent = box;
	entry->sent_valid = true;

	int version = wl_resource_get_version(entry->resource);
	if (initial && version >= ZXDG_OUTPUT_V1_NAME_SINCE_VERSION) {
		zxdg_output_v1_send_name(entry->resource, entry->output->name);
		if (entry->output->description != NULL) {
			zxdg_output_v1_send_description(entry->resource,
				entry->output->description);
		}
	}
	zxdg_output_v1_send_logical_position(entry->resource, box.x, box.y);
	zxdg_output_v1_send_logical_size(entry->resource, box.width, box.height);
	if (version >= 3) {
		wlr_output_schedule_done(entry->output);
	} else {
		zxdg_output_v1_send_done(entry->resource);
	}
}

static void xwayland_output_handle_destroy(struct wl_listener *listener,
		void *data) {
	struct sway_xwayland_output_entry *entry =
		wl_container_of(listener, entry, output_destroy);
	wl_list_remove(&entry->output_destroy.link);
	wl_resource_set_user_data(entry->resource, NULL);
	wl_list_remove(&entry->link);
	free(entry);
}

static void xwayland_output_handle_resource_destroy(struct wl_resource *resource) {
	struct sway_xwayland_output_entry *entry =
		wl_resource_get_user_data(resource);
	if (!entry) {
		return;
	}
	wl_list_remove(&entry->output_destroy.link);
	wl_list_remove(&entry->link);
	free(entry);
}

static void xwayland_output_manager_destroy(struct wl_client *client,
		struct wl_resource *resource);

static void xwayland_output_manager_get_xdg_output(struct wl_client *client,
		struct wl_resource *manager, uint32_t id,
		struct wl_resource *output_resource) {
	struct wl_resource *resource = wl_resource_create(client,
		&zxdg_output_v1_interface, wl_resource_get_version(manager), id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	static const struct zxdg_output_v1_interface implementation = {
		.destroy = xwayland_output_manager_destroy,
	};
	wl_resource_set_implementation(resource, &implementation, NULL,
		xwayland_output_handle_resource_destroy);
	struct wlr_output *output = wlr_output_from_resource(output_resource);
	if (!output) {
		return;
	}
	struct sway_xwayland_output_entry *entry =
		calloc(1, sizeof(*entry));
	if (!entry) {
		wl_resource_destroy(resource);
		return;
	}
	entry->resource = resource;
	entry->output = output;
	wl_resource_set_user_data(resource, entry);
	entry->output_destroy.notify = xwayland_output_handle_destroy;
	wl_signal_add(&output->events.destroy, &entry->output_destroy);
	wl_list_insert(&xwayland_outputs.entries, &entry->link);
	xwayland_output_entry_send(entry, true);
}

static void xwayland_output_manager_destroy(struct wl_client *client,
		struct wl_resource *resource) {
	wl_resource_destroy(resource);
}

static const struct zxdg_output_manager_v1_interface
	xwayland_output_manager_implementation = {
	.destroy = xwayland_output_manager_destroy,
	.get_xdg_output = xwayland_output_manager_get_xdg_output,
};

static void xwayland_output_manager_bind(struct wl_client *client, void *data,
		uint32_t version, uint32_t id) {
	struct wl_resource *resource = wl_resource_create(client,
		&zxdg_output_manager_v1_interface,
		(int)version < 3 ? (int)version : 3, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource,
		&xwayland_output_manager_implementation, NULL, NULL);
}

void sway_xwayland_outputs_init(struct wl_display *display) {
	if (xwayland_outputs.initialized) {
		return;
	}
	wl_list_init(&xwayland_outputs.entries);
	xwayland_outputs.global = wl_global_create(display,
		&zxdg_output_manager_v1_interface, 3, NULL,
		xwayland_output_manager_bind);
	if (!xwayland_outputs.global) {
		sway_log(SWAY_ERROR, "Failed to create Xwayland output manager");
		return;
	}
	xwayland_outputs.initialized = true;
}

void sway_xwayland_outputs_fini(void) {
	if (!xwayland_outputs.initialized) {
		return;
	}
	struct sway_xwayland_output_entry *entry, *tmp;
	wl_list_for_each_safe(entry, tmp, &xwayland_outputs.entries, link) {
		wl_resource_set_user_data(entry->resource, NULL);
		wl_list_remove(&entry->output_destroy.link);
		wl_list_remove(&entry->link);
		free(entry);
	}
	wl_global_destroy(xwayland_outputs.global);
	xwayland_outputs.global = NULL;
	xwayland_outputs.initialized = false;
}

void sway_xwayland_outputs_update(void) {
	if (!xwayland_outputs.initialized) {
		return;
	}
	struct sway_xwayland_output_entry *entry;
	wl_list_for_each(entry, &xwayland_outputs.entries, link) {
		xwayland_output_entry_send(entry, false);
	}
}

static bool xwayland_client(const struct wl_client *client) {
#if WLR_HAS_XWAYLAND
	struct wlr_xwayland *xwayland = server.xwayland.wlr_xwayland;
	return xwayland && xwayland->server &&
		xwayland->server->client == client;
#else
	(void)client;
	return false;
#endif
}

int sway_xwayland_filter_global(const struct wl_client *client,
		const struct wl_global *global) {
	if (!xwayland_outputs.initialized) {
		return 0;
	}
	bool is_xwayland = xwayland_client(client);
	if (global == xwayland_outputs.global) {
		return is_xwayland ? 1 : -1;
	}
	// Xwayland must use the native-resolution view above, not the regular
	// logical xdg-output manager. Other clients keep the normal policy,
	// including the sandbox filtering in filter_global().
	if (is_xwayland && server.xdg_output_manager_v1 &&
			global == server.xdg_output_manager_v1->global) {
		return -1;
	}
	return 0;
}
/* ---- XSETTINGS DPI and interface scaling ----------------------------- */

static struct {
	xcb_connection_t *connection;
	xcb_window_t window;
	xcb_atom_t selection_atom;
	xcb_atom_t settings_atom;
	xcb_atom_t manager_atom;
	uint32_t serial;
	double scale;
	bool initialized;
} xsettings;

static xcb_atom_t xsettings_intern_atom(xcb_connection_t *connection,
		const char *name) {
	xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(connection,
		xcb_intern_atom(connection, 0, (uint16_t)strlen(name), name), NULL);
	if (!reply) {
		return XCB_ATOM_NONE;
	}
	xcb_atom_t atom = reply->atom;
	free(reply);
	return atom;
}

static void xsettings_publish(double scale) {
	if (!xsettings.initialized || !xsettings.connection ||
			xcb_connection_has_error(xsettings.connection)) {
		return;
	}
	double effective = scale > 1.0 ? scale : 1.0;
	if (xsettings.serial != 0 && xsettings.scale == effective) {
		return;
	}
	xsettings.scale = effective;
	uint32_t serial = ++xsettings.serial;
	uint8_t data[224];
	size_t size = sway_xwayland_xsettings_encode(data, sizeof(data),
		serial, effective);
	if (size == 0) {
		return;
	}
	xcb_change_property(xsettings.connection, XCB_PROP_MODE_REPLACE,
		xsettings.window, xsettings.settings_atom,
		xsettings.settings_atom, 8, (uint32_t)size, data);
	xcb_flush(xsettings.connection);
}

void sway_xwayland_xsettings_init(void) {
	if (xsettings.initialized || !server.xwayland.wlr_xwayland) {
		return;
	}
	xcb_connection_t *connection =
		wlr_xwayland_get_xwm_connection(server.xwayland.wlr_xwayland);
	if (!connection) {
		return;
	}
	xcb_screen_iterator_t screens =
		xcb_setup_roots_iterator(xcb_get_setup(connection));
	if (screens.rem == 0) {
		return;
	}
	xcb_atom_t selection_atom =
		xsettings_intern_atom(connection, "_XSETTINGS_S0");
	xcb_atom_t settings_atom =
		xsettings_intern_atom(connection, "_XSETTINGS_SETTINGS");
	xcb_atom_t manager_atom =
		xsettings_intern_atom(connection, "MANAGER");
	if (selection_atom == XCB_ATOM_NONE ||
			settings_atom == XCB_ATOM_NONE ||
			manager_atom == XCB_ATOM_NONE) {
		sway_log(SWAY_DEBUG, "XSETTINGS atoms unavailable");
		return;
	}
	xcb_window_t window = xcb_generate_id(connection);
	xcb_create_window(connection, 0, window, screens.data->root,
		-1, -1, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY,
		XCB_COPY_FROM_PARENT, 0, NULL);
	xsettings.connection = connection;
	xsettings.window = window;
	xsettings.selection_atom = selection_atom;
	xsettings.settings_atom = settings_atom;
	xsettings.manager_atom = manager_atom;
	xsettings.serial = 0;
	xsettings.scale = 0.0;
	xsettings.initialized = true;

	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	xsettings_publish(position_scale);
	xcb_set_selection_owner(connection, window, selection_atom,
		XCB_CURRENT_TIME);
	xcb_client_message_event_t manager = {0};
	manager.response_type = XCB_CLIENT_MESSAGE;
	manager.format = 32;
	manager.window = screens.data->root;
	manager.type = manager_atom;
	manager.data.data32[0] = XCB_CURRENT_TIME;
	manager.data.data32[1] = selection_atom;
	manager.data.data32[2] = window;
	xcb_send_event(connection, 0, screens.data->root,
		XCB_EVENT_MASK_STRUCTURE_NOTIFY, (const char *)&manager);
	xcb_flush(connection);
}

void sway_xwayland_xsettings_update(void) {
	if (!xsettings.initialized) {
		return;
	}
	struct wlr_box extents = {0};
	double position_scale = 1.0;
	layout_space_context(&extents, &position_scale);
	xsettings_publish(position_scale);
}

void sway_xwayland_xsettings_fini(void) {
	memset(&xsettings, 0, sizeof(xsettings));
}
