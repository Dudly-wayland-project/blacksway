#include <math.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/util/edges.h>
#include "sway/animation.h"
#include "sway/commands.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/input/window_ops.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/maximize.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"

#define RESIZE_SLOP 8.0

struct seatop_resize_tiling_event {
	struct sway_container *con;
	struct sway_container *h_con;
	struct sway_container *v_con;
	struct sway_container *h_sib;
	struct sway_container *v_sib;

	struct sway_workspace *ws;
	enum sway_layout_mode mode;
	enum sway_container_layout classic_layout;
	enum sway_scrolling_axis scrolling_axis;

	enum wlr_edges edge;
	enum wlr_edges edge_x, edge_y;
	bool edge_drag;
	bool pending;
	bool animation_held;
	bool finished;

	double ref_lx, ref_ly;
	double start_lx, start_ly;
	double h_con_orig_width;
	double v_con_orig_height;
	double scroll_max_extent;
};

static struct sway_container *container_get_resize_sibling(
		struct sway_container *con, uint32_t edge) {
	if (!con) {
		return NULL;
	}
	list_t *siblings = container_get_siblings(con);
	if (!siblings || siblings->length == 1) {
		return NULL;
	}
	int index = container_sibling_index(con);
	int offset = edge & (WLR_EDGE_TOP | WLR_EDGE_LEFT) ? -1 : 1;
	if (index < 0 || index + offset < 0 ||
			index + offset >= (int)siblings->length) {
		return NULL;
	}
	return siblings->items[index + offset];
}

static bool layout_is_stale(struct seatop_resize_tiling_event *e) {
	if (!e->con || !e->ws || e->con->pending.workspace != e->ws) {
		return true;
	}
	if (e->ws->layout_state.mode != e->mode ||
			e->ws->layout != e->classic_layout ||
			e->ws->layout_state.scrolling_axis != e->scrolling_axis) {
		return true;
	}
	return false;
}

static void set_resize_cursor(struct seatop_resize_tiling_event *e,
		struct sway_seat *seat, uint32_t edges) {
	if (edges == WLR_EDGE_NONE) {
		return;
	}
	cursor_set_image(seat->cursor,
		sway_mouse_resize_cursor_name(edges, true), NULL);
}

static void clear_resizing(struct seatop_resize_tiling_event *e) {
	container_set_resizing(e->h_con, false);
	container_set_resizing(e->h_sib, false);
	container_set_resizing(e->v_con, false);
	container_set_resizing(e->v_sib, false);
}

static void arrange_resize_parents(struct seatop_resize_tiling_event *e) {
	if (e->h_con) {
		if (e->h_con->pending.parent) {
			arrange_container(e->h_con->pending.parent);
		} else if (e->h_con->pending.workspace) {
			arrange_workspace(e->h_con->pending.workspace);
		}
	}
	if (e->v_con && e->v_con != e->h_con) {
		if (e->v_con->pending.parent) {
			arrange_container(e->v_con->pending.parent);
		} else if (e->v_con->pending.workspace) {
			arrange_workspace(e->v_con->pending.workspace);
		}
	}
}

static void finish_resize(struct sway_seat *seat, bool apply) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	if (!e->pending && e->con) {
		clear_resizing(e);
		if (e->animation_held) {
			sway_animation_end_interactive();
			e->animation_held = false;
		}
		e->finished = true;
		if (apply) {
			arrange_resize_parents(e);
			transaction_commit_dirty();
		}
	} else {
		e->finished = true;
	}
	seatop_begin_default(seat);
}

static bool promote_resize(struct sway_seat *seat) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	if (layout_is_stale(e)) {
		seatop_begin_default(seat);
		return false;
	}
	struct sway_container *con = e->con;
	struct sway_workspace *ws = e->ws;
	if (container_is_maximized_target(con)) {
		container_restore_maximized_for_resize(con);
		transaction_commit_dirty();
	}
	uint32_t edges = sway_mouse_sanitize_tiled_edges(con, e->edge);
	if (edges == WLR_EDGE_NONE) {
		seatop_begin_default(seat);
		return false;
	}
	e->edge = edges;
	e->edge_x = edges & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
	e->edge_y = edges & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM);

	enum sway_layout_mode mode = ws->layout_state.mode;
	bool scrolling_vertical = mode == SWAY_LAYOUT_SCROLLING &&
		ws->layout_state.scrolling_axis == SWAY_SCROLLING_VERTICAL;
	if (e->edge_x) {
		if (mode == SWAY_LAYOUT_MASTER && con->pending.parent == NULL) {
			e->h_con = con;
		} else if (mode == SWAY_LAYOUT_SCROLLING &&
				!scrolling_vertical) {
			struct sway_container *column = con;
			while (column->pending.parent) {
				column = column->pending.parent;
			}
			if (column->pending.workspace == ws) {
				e->h_con = column;
			}
		} else {
			e->h_con = container_find_resize_parent(con, e->edge_x);
		}
		if (e->h_con) {
			e->h_sib = container_get_resize_sibling(e->h_con, e->edge_x);
			e->h_con_orig_width = e->h_con->pending.width;
		}
	}
	if (e->edge_y) {
		if (mode == SWAY_LAYOUT_MASTER && con->pending.parent == NULL) {
			e->v_con = con;
		} else if (mode == SWAY_LAYOUT_SCROLLING && scrolling_vertical) {
			struct sway_container *lane = con;
			while (lane->pending.parent) {
				lane = lane->pending.parent;
			}
			if (lane->pending.workspace == ws) {
				e->v_con = lane;
			}
		} else {
			e->v_con = container_find_resize_parent(con, e->edge_y);
		}
		if (e->v_con) {
			e->v_sib = container_get_resize_sibling(e->v_con, e->edge_y);
			e->v_con_orig_height = e->v_con->pending.height;
		}
	}
	if (!e->h_con && !e->v_con) {
		seatop_begin_default(seat);
		return false;
	}

	/* Re-anchor at the promotion point so the initial slop movement does not
	 * make the tile jump. */
	e->ref_lx = seat->cursor->cursor->x;
	e->ref_ly = seat->cursor->cursor->y;
	e->pending = false;

	if (mode == SWAY_LAYOUT_SCROLLING && e->edge_drag) {
		struct sway_container *column = scrolling_vertical ?
			e->v_con : e->h_con;
		if (column) {
			double extent = column->scrolling_extent;
			if (!isfinite(extent) || extent <= 0) {
				extent = ws->layout_state.scrolling_extent;
			}
			if (!isfinite(extent) || extent <= 0) {
				extent = 0.5;
			}
			e->scroll_max_extent = fmax(1.0, fmin(4.0, extent));
		} else {
			e->scroll_max_extent = 1.0;
		}
	} else {
		e->scroll_max_extent = 4.0;
	}

	container_set_resizing(e->h_con, true);
	container_set_resizing(e->h_sib, true);
	container_set_resizing(e->v_con, true);
	container_set_resizing(e->v_sib, true);
	if (!e->animation_held) {
		sway_animation_begin_interactive();
		e->animation_held = true;
	}
	set_resize_cursor(e, seat, edges);
	return true;
}

static void handle_pointer_motion_common(struct sway_seat *seat,
		uint32_t time_msec, bool commit) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	if (!e->con || e->finished) {
		return;
	}
	struct sway_cursor *cursor = seat->cursor;
	double cx = cursor->cursor->x;
	double cy = cursor->cursor->y;
	if (e->pending) {
		if (fabs(cx - e->start_lx) <= RESIZE_SLOP &&
				fabs(cy - e->start_ly) <= RESIZE_SLOP) {
			return;
		}
		if (!promote_resize(seat)) {
			return;
		}
	}
	if (!e->con || layout_is_stale(e)) {
		finish_resize(seat, true);
		return;
	}

	int moved_x = (int)lround(cx - e->ref_lx);
	int moved_y = (int)lround(cy - e->ref_ly);
	int amount_x = 0;
	int amount_y = 0;

	if (e->h_con) {
		if (e->edge_x & WLR_EDGE_LEFT) {
			amount_x = (int)lround((e->h_con_orig_width - moved_x) -
				e->h_con->pending.width);
		} else if (e->edge_x & WLR_EDGE_RIGHT) {
			amount_x = (int)lround((e->h_con_orig_width + moved_x) -
				e->h_con->pending.width);
		}
	}
	if (e->v_con) {
		if (e->edge_y & WLR_EDGE_TOP) {
			amount_y = (int)lround((e->v_con_orig_height - moved_y) -
				e->v_con->pending.height);
		} else if (e->edge_y & WLR_EDGE_BOTTOM) {
			amount_y = (int)lround((e->v_con_orig_height + moved_y) -
				e->v_con->pending.height);
		}
	}

	if (amount_x != 0) {
		struct sway_workspace *ws = e->ws;
		bool scrolling = ws && ws->layout_state.mode ==
			SWAY_LAYOUT_SCROLLING && e->edge_drag;
		bool scrolling_vertical = scrolling &&
			ws->layout_state.scrolling_axis == SWAY_SCROLLING_VERTICAL;
		if (scrolling && !scrolling_vertical &&
				(e->edge_x & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT))) {
			if (sway_layout_scrolling_resize_extent(ws, e->h_con,
					e->edge_x, amount_x, e->scroll_max_extent)) {
				arrange_workspace(ws);
			}
		} else {
			container_resize_tiled(e->h_con, e->edge_x, amount_x);
		}
	}
	if (amount_y != 0) {
		struct sway_workspace *ws = e->ws;
		bool scrolling = ws && ws->layout_state.mode ==
			SWAY_LAYOUT_SCROLLING && e->edge_drag;
		bool scrolling_vertical = scrolling &&
			ws->layout_state.scrolling_axis == SWAY_SCROLLING_VERTICAL;
		if (scrolling && scrolling_vertical &&
				(e->edge_y & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM))) {
			if (sway_layout_scrolling_resize_extent(ws, e->v_con,
					e->edge_y, amount_y, e->scroll_max_extent)) {
				arrange_workspace(ws);
			}
		} else {
			container_resize_tiled(e->v_con, e->edge_y, amount_y);
		}
	}
	if (commit) {
		transaction_commit_dirty();
	}
}

static void handle_pointer_motion(struct sway_seat *seat,
		uint32_t time_msec) {
	handle_pointer_motion_common(seat, time_msec, true);
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		finish_resize(seat, true);
	}
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	bool affected = con == e->con || con == e->h_con || con == e->v_con ||
		con == e->h_sib || con == e->v_sib;
	if (!affected) {
		return;
	}
	if (con == e->h_sib) {
		e->h_sib = NULL;
	} else if (con == e->v_sib) {
		e->v_sib = NULL;
	}
	if (con == e->con) {
		e->con = NULL;
	}
	if (con == e->h_con) {
		e->h_con = NULL;
	}
	if (con == e->v_con) {
		e->v_con = NULL;
	}
	finish_resize(seat, false);
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	if (!e->pending) {
		handle_pointer_motion_common(seat, time_msec, false);
	}
}

static void handle_end(struct sway_seat *seat) {
	struct seatop_resize_tiling_event *e = seat->seatop_data;
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
	if (!e->finished && !e->pending) {
		clear_resizing(e);
	}
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_rebase,
	.unref = handle_unref,
	.end = handle_end,
};

static void begin_resize_tiling(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edge, bool edge_drag,
		bool defer) {
	if (!con || !con->pending.workspace) {
		return;
	}
	seatop_end(seat);
	struct seatop_resize_tiling_event *e =
		calloc(1, sizeof(struct seatop_resize_tiling_event));
	if (!e) {
		return;
	}
	e->con = con;
	e->ws = con->pending.workspace;
	e->mode = e->ws->layout_state.mode;
	e->classic_layout = e->ws->layout;
	e->scrolling_axis = e->ws->layout_state.scrolling_axis;
	e->edge = edge;
	e->edge_drag = edge_drag;
	e->pending = defer;
	e->start_lx = seat->cursor->cursor->x;
	e->start_ly = seat->cursor->cursor->y;
	e->ref_lx = e->start_lx;
	e->ref_ly = e->start_ly;
	e->scroll_max_extent = 4.0;

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;

	uint32_t sanitized = sway_mouse_sanitize_tiled_edges(con, edge);
	set_resize_cursor(e, seat, sanitized ? sanitized : edge);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
	if (!defer) {
		promote_resize(seat);
	}
}

void seatop_begin_resize_tiling(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edge) {
	begin_resize_tiling(seat, con, edge, false, false);
}

void seatop_begin_resize_tiling_threshold(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edge, bool edge_drag) {
	begin_resize_tiling(seat, con, edge, edge_drag, true);
}
