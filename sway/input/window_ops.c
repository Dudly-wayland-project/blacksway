#include <math.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/util/box.h>
#include <wlr/util/edges.h>
#include "sway/commands.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/input/window_ops.h"
#include "sway/output.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"

#define TILED_EDGE_INSET 4.0

static bool edge_is_horizontal(uint32_t edge) {
	return edge & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
}

static struct sway_container *top_tiling_tile(struct sway_container *con) {
	while (con && con->pending.parent) {
		con = con->pending.parent;
	}
	return con;
}

uint32_t sway_mouse_resize_edges_for_point(const struct wlr_box *box,
		double lx, double ly) {
	if (!box || box->width <= 0 || box->height <= 0) {
		return WLR_EDGE_NONE;
	}
	const double px = lx - box->x;
	const double py = ly - box->y;
	uint32_t edges = WLR_EDGE_NONE;
	if (px < box->width / 3.0) {
		edges |= WLR_EDGE_LEFT;
	} else if (px > 2.0 * box->width / 3.0) {
		edges |= WLR_EDGE_RIGHT;
	}
	if (py < box->height / 3.0) {
		edges |= WLR_EDGE_TOP;
	} else if (py > 2.0 * box->height / 3.0) {
		edges |= WLR_EDGE_BOTTOM;
	}
	return edges;
}

static bool single_edge_allowed(struct sway_workspace *ws,
		struct sway_container *con, uint32_t edge) {
	enum sway_layout_mode mode = ws->layout_state.mode;
	if (mode == SWAY_LAYOUT_CLASSIC || mode == SWAY_LAYOUT_DWINDLE) {
		return container_find_resize_parent(con, edge) != NULL;
	}

	struct sway_container *tile = top_tiling_tile(con);
	if (!tile || tile->pending.workspace != ws) {
		return false;
	}
	int index = list_find(ws->tiling, tile);
	if (index < 0) {
		return false;
	}
	int count = ws->tiling->length;
	if (mode == SWAY_LAYOUT_MASTER) {
		int master_count = ws->layout_state.master_count;
		if (master_count < 1) {
			master_count = 1;
		}
		if (master_count > count) {
			master_count = count;
		}
		int stack_count = count - master_count;
		bool in_master = index < master_count;
		enum sway_master_position pos = ws->layout_state.master_position;
		if (edge_is_horizontal(edge)) {
			if (stack_count <= 0) {
				return false;
			}
			if (pos == SWAY_MASTER_LEFT) {
				return in_master ? edge == WLR_EDGE_RIGHT :
					edge == WLR_EDGE_LEFT;
			}
			if (pos == SWAY_MASTER_RIGHT) {
				return in_master ? edge == WLR_EDGE_LEFT :
					edge == WLR_EDGE_RIGHT;
			}
			int left_count = (stack_count + 1) / 2;
			int right_count = stack_count - left_count;
			if (in_master) {
				if (edge == WLR_EDGE_LEFT) {
					return left_count > 0;
				}
				return edge == WLR_EDGE_RIGHT && right_count > 0;
			}
			if (index < master_count + left_count) {
				return edge == WLR_EDGE_RIGHT;
			}
			return edge == WLR_EDGE_LEFT;
		}
		int start, area_count;
		if (in_master) {
			start = 0;
			area_count = master_count;
		} else if (pos == SWAY_MASTER_CENTER) {
			int left_count = (stack_count + 1) / 2;
			if (index < master_count + left_count) {
				start = master_count;
				area_count = left_count;
			} else {
				start = master_count + left_count;
				area_count = stack_count - left_count;
			}
		} else {
			start = master_count;
			area_count = stack_count;
		}
		int row = index - start;
		if (edge == WLR_EDGE_TOP) {
			return row > 0;
		}
		return row >= 0 && row < area_count - 1;
	}

	if (mode == SWAY_LAYOUT_SCROLLING) {
		bool vertical = ws->layout_state.scrolling_axis ==
			SWAY_SCROLLING_VERTICAL;
		uint32_t primary_start = vertical ?
			WLR_EDGE_TOP : WLR_EDGE_LEFT;
		uint32_t primary_end = vertical ?
			WLR_EDGE_BOTTOM : WLR_EDGE_RIGHT;
		uint32_t cross_start = vertical ?
			WLR_EDGE_LEFT : WLR_EDGE_TOP;
		uint32_t cross_end = vertical ?
			WLR_EDGE_RIGHT : WLR_EDGE_BOTTOM;
		if (edge == primary_start) {
			return index > 0;
		}
		if (edge == primary_end) {
			return true;
		}
		if (edge == cross_start || edge == cross_end) {
			return container_find_resize_parent(con, edge) != NULL;
		}
	}
	return false;
}

uint32_t sway_mouse_sanitize_tiled_edges(struct sway_container *con,
		uint32_t edges) {
	if (!con || !con->pending.workspace ||
			container_is_floating_or_child(con) ||
			container_is_fullscreen_or_child(con) ||
			container_is_scratchpad_hidden(con)) {
		return WLR_EDGE_NONE;
	}
	struct sway_workspace *ws = con->pending.workspace;
	uint32_t out = WLR_EDGE_NONE;
	const uint32_t all[] = {
		WLR_EDGE_LEFT, WLR_EDGE_RIGHT, WLR_EDGE_TOP, WLR_EDGE_BOTTOM,
	};
	for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
		uint32_t edge = all[i];
		if ((edges & edge) && single_edge_allowed(ws, con, edge)) {
			out |= edge;
		}
	}
	return out;
}

uint32_t sway_mouse_tiled_resize_edges_at(struct sway_container *con,
		double lx, double ly) {
	if (!con || !con->view || !con->pending.workspace ||
			container_is_floating_or_child(con) ||
			container_is_fullscreen_or_child(con) ||
			container_is_scratchpad_hidden(con)) {
		return WLR_EDGE_NONE;
	}
	struct wlr_box box = {
		.x = (int)lround(con->pending.x),
		.y = (int)lround(con->pending.y),
		.width = (int)lround(con->pending.width),
		.height = (int)lround(con->pending.height),
	};
	if (box.width <= 0 || box.height <= 0) {
		return WLR_EDGE_NONE;
	}
	struct wlr_box usable;
	workspace_get_box(con->pending.workspace, &usable);
	struct wlr_box reachable;
	if (!wlr_box_intersection(&reachable, &box, &usable)) {
		return WLR_EDGE_NONE;
	}
	uint32_t edges = sway_mouse_resize_edges_for_point(&box, lx, ly);
	return sway_mouse_sanitize_tiled_edges(con, edges);
}

uint32_t sway_mouse_float_resize_edges_at(struct sway_container *con,
		double lx, double ly) {
	if (!con) {
		return WLR_EDGE_NONE;
	}
	struct wlr_box box = {
		.x = (int)lround(con->pending.x),
		.y = (int)lround(con->pending.y),
		.width = (int)lround(con->pending.width),
		.height = (int)lround(con->pending.height),
	};
	return sway_mouse_resize_edges_for_point(&box, lx, ly);
}

bool sway_mouse_resizes_from_center(struct sway_container *con) {
	if (!con || !con->view) {
		return false;
	}
	con = container_toplevel_ancestor(con);
	if (!container_is_floating(con) || con->scratchpad ||
			container_is_fullscreen_or_child(con) ||
			container_is_scratchpad_hidden(con)) {
		return false;
	}
	return true;
}

static bool test_tile_edge(struct sway_container *con,
		struct sway_workspace *ws, double lx, double ly, double reach,
		struct sway_container **out_con, uint32_t *out_edges) {
	if (!con || !con->view || con->drag_presentation ||
			con->pending.workspace != ws ||
			container_is_floating_or_child(con) ||
			container_is_fullscreen_or_child(con) ||
			container_is_scratchpad_hidden(con) ||
			con->pending.width <= 0 || con->pending.height <= 0) {
		return false;
	}
	if (ws->layout_state.mode != SWAY_LAYOUT_SCROLLING &&
			ws->maximized && con != ws->maximized) {
		return false;
	}
	const double left = con->pending.x;
	const double top = con->pending.y;
	const double right = left + con->pending.width;
	const double bottom = top + con->pending.height;
	if (lx < left - reach || lx >= right + reach ||
			ly < top - reach || ly >= bottom + reach) {
		return false;
	}
	if (right <= ws->x || left >= ws->x + ws->width ||
			bottom <= ws->y || top >= ws->y + ws->height) {
		return false;
	}
	uint32_t edges = WLR_EDGE_NONE;
	if (lx < left + TILED_EDGE_INSET) {
		edges |= WLR_EDGE_LEFT;
	} else if (lx >= right - TILED_EDGE_INSET) {
		edges |= WLR_EDGE_RIGHT;
	}
	if (ly < top + TILED_EDGE_INSET) {
		edges |= WLR_EDGE_TOP;
	} else if (ly >= bottom - TILED_EDGE_INSET) {
		edges |= WLR_EDGE_BOTTOM;
	}
	if (edges == WLR_EDGE_NONE) {
		return false;
	}
	edges = sway_mouse_sanitize_tiled_edges(con, edges);
	if (edges == WLR_EDGE_NONE) {
		return false;
	}
	*out_con = con;
	*out_edges = edges;
	return true;
}

static bool scan_tile_list(list_t *children, struct sway_workspace *ws,
		double lx, double ly, double reach,
		struct sway_container **out_con, uint32_t *out_edges) {
	if (!children) {
		return false;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child->view) {
			if (test_tile_edge(child, ws, lx, ly, reach,
					out_con, out_edges)) {
				return true;
			}
		} else if (scan_tile_list(child->pending.children, ws, lx, ly,
				reach, out_con, out_edges)) {
			return true;
		}
	}
	return false;
}

bool sway_mouse_tiled_edge_at(struct sway_seat *seat, double lx, double ly,
		struct sway_container **out_con, uint32_t *out_edges) {
	if (!seat || !seat->cursor || !seat->cursor->cursor || !out_con ||
			!out_edges) {
		return false;
	}
	struct wlr_output *wlr_output = wlr_output_layout_output_at(
		root->output_layout, lx, ly);
	if (!wlr_output || !wlr_output->data) {
		return false;
	}
	struct sway_output *output = wlr_output->data;
	if (!output->enabled) {
		return false;
	}
	struct sway_workspace *ws = output_get_active_workspace(output);
	if (!ws) {
		return false;
	}

	struct wlr_surface *surface = NULL;
	double sx, sy;
	struct sway_node *node = node_at_coords(seat, lx, ly, &surface, &sx, &sy);
	if (!node) {
		return false;
	}
	struct sway_container *pointed = NULL;
	if (node->type == N_CONTAINER) {
		struct sway_container *con = node->sway_container;
		if (container_is_floating_or_child(con) ||
				container_is_scratchpad_hidden_or_child(con) ||
				container_is_fullscreen_or_child(con)) {
			return false;
		}
		if (con->pending.workspace != ws) {
			return false;
		}
		pointed = con;
	} else if (node->type != N_WORKSPACE) {
		return false;
	}

	double spacing = ws->gaps_inner > 0 ? ws->gaps_inner : 0;
	double reach = floor((spacing + 1.0) / 2.0);
	if (reach < 0) {
		reach = 0;
	}
	if (pointed && test_tile_edge(pointed, ws, lx, ly, reach,
			out_con, out_edges)) {
		return true;
	}
	if (scan_tile_list(ws->tiling, ws, lx, ly, reach, out_con, out_edges)) {
		return true;
	}
	return false;
}

const char *sway_mouse_resize_cursor_name(uint32_t edges, bool tiled) {
	if (edges == WLR_EDGE_NONE) {
		return "default";
	}
	if (tiled) {
		if (edges == WLR_EDGE_LEFT || edges == WLR_EDGE_RIGHT) {
			return "col-resize";
		}
		if (edges == WLR_EDGE_TOP || edges == WLR_EDGE_BOTTOM) {
			return "row-resize";
		}
	}
	const char *name = wlr_xcursor_get_resize_name(edges);
	return name ? name : "default";
}

static uint32_t floating_border_edge(struct sway_container *con,
		struct sway_cursor *cursor) {
	if (!con || !con->view || con->pending.fullscreen_mode ||
			container_is_fullscreen_or_child(con)) {
		return WLR_EDGE_NONE;
	}
	if (con->pending.border == B_NONE ||
			con->pending.border == B_CSD ||
			con->pending.border_thickness <= 0) {
		return WLR_EDGE_NONE;
	}
	double x = cursor->cursor->x;
	double y = cursor->cursor->y;
	uint32_t edge = WLR_EDGE_NONE;
	if (x < con->pending.x + con->pending.border_thickness) {
		edge |= WLR_EDGE_LEFT;
	}
	if (y < con->pending.y + con->pending.border_thickness) {
		edge |= WLR_EDGE_TOP;
	}
	if (x >= con->pending.x + con->pending.width -
			con->pending.border_thickness) {
		edge |= WLR_EDGE_RIGHT;
	}
	if (y >= con->pending.y + con->pending.height -
			con->pending.border_thickness) {
		edge |= WLR_EDGE_BOTTOM;
	}
	return edge;
}

void sway_mouse_update_cursor_image(struct sway_cursor *cursor,
		struct sway_node *node) {
	if (!cursor || !cursor->cursor) {
		return;
	}
	double lx = cursor->cursor->x;
	double ly = cursor->cursor->y;
	if (node && node->type == N_CONTAINER) {
		struct sway_container *con = node->sway_container;
		if (container_is_floating_or_child(con)) {
			struct sway_container *floating =
				container_toplevel_ancestor(con);
			uint32_t edge = floating_border_edge(floating, cursor);
			cursor_set_image(cursor,
				sway_mouse_resize_cursor_name(edge, false), NULL);
			return;
		}
		struct sway_container *edge_con = NULL;
		uint32_t edges = WLR_EDGE_NONE;
		if (sway_mouse_tiled_edge_at(cursor->seat, lx, ly,
				&edge_con, &edges)) {
			cursor_set_image(cursor,
				sway_mouse_resize_cursor_name(edges, true), NULL);
			return;
		}
	} else if (node && node->type == N_WORKSPACE) {
		struct sway_container *edge_con = NULL;
		uint32_t edges = WLR_EDGE_NONE;
		if (sway_mouse_tiled_edge_at(cursor->seat, lx, ly,
				&edge_con, &edges)) {
			cursor_set_image(cursor,
				sway_mouse_resize_cursor_name(edges, true), NULL);
			return;
		}
	}
	cursor_set_image(cursor, "default", NULL);
}
