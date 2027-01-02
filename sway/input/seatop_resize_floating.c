#include <float.h>
#include <math.h>
#include <limits.h>
#include <wlr/types/wlr_cursor.h>
#include "sway/animation.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/input/window_ops.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/maximize.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"

#define RESIZE_SLOP 8.0

struct seatop_resize_floating_event {
	struct sway_container *con;
	uint32_t edges;
	bool center;
	bool pending;
	bool animation_held;
	bool finished;

	double ref_lx, ref_ly;
	double offset_x, offset_y;

	int start_x, start_y, start_w, start_h;
	double content_dx, content_dy;
	double border_w, border_h;
	double min_w, max_w, min_h, max_h;
};

static double clampd(double value, double low, double high) {
	if (high < low) {
		return low;
	}
	if (value < low) {
		return low;
	}
	if (value > high) {
		return high;
	}
	return value;
}

static void compute_constraints(struct seatop_resize_floating_event *e) {
	int fmin_w = 0, fmax_w = INT_MAX;
	int fmin_h = 0, fmax_h = INT_MAX;
	floating_calculate_constraints(&fmin_w, &fmax_w, &fmin_h, &fmax_h);
	double vmin_w = 1, vmax_w = DBL_MAX;
	double vmin_h = 1, vmax_h = DBL_MAX;
	if (e->con->view) {
		view_get_constraints(e->con->view, &vmin_w, &vmax_w,
			&vmin_h, &vmax_h);
	}
	e->min_w = fmax((double)fmin_w, vmin_w + e->border_w);
	e->min_h = fmax((double)fmin_h, vmin_h + e->border_h);
	double config_max_w = fmax_w >= INT_MAX ? DBL_MAX : (double)fmax_w;
	double config_max_h = fmax_h >= INT_MAX ? DBL_MAX : (double)fmax_h;
	double view_max_w = vmax_w >= DBL_MAX / 2.0 ? DBL_MAX :
		vmax_w + e->border_w;
	double view_max_h = vmax_h >= DBL_MAX / 2.0 ? DBL_MAX :
		vmax_h + e->border_h;
	e->max_w = fmin(config_max_w, view_max_w);
	e->max_h = fmin(config_max_h, view_max_h);
	if (e->max_w < e->min_w) {
		e->max_w = e->min_w;
	}
	if (e->max_h < e->min_h) {
		e->max_h = e->min_h;
	}
}

static bool span_drag_low(int *low, int high, double border,
		double minimum, double maximum) {
	int value = (int)lround(border);
	int lo = value;
	if (high - lo < minimum) {
		lo = high - (int)lround(minimum);
	}
	if (maximum > 0 && maximum < DBL_MAX / 2.0 &&
			high - lo > maximum) {
		lo = high - (int)lround(maximum);
	}
	if (lo == *low) {
		return false;
	}
	*low = lo;
	return true;
}

static bool span_drag_high(int low, int *high, double border,
		double minimum, double maximum) {
	int value = (int)lround(border);
	int hi = value;
	if (hi - low < minimum) {
		hi = low + (int)lround(minimum);
	}
	if (maximum > 0 && maximum < DBL_MAX / 2.0 &&
			hi - low > maximum) {
		hi = low + (int)lround(maximum);
	}
	if (hi == *high) {
		return false;
	}
	*high = hi;
	return true;
}

static void apply_geometry(struct seatop_resize_floating_event *e,
		int x, int y, int width, int height, bool commit) {
	struct sway_container *con = e->con;
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}
	con->pending.x = x;
	con->pending.y = y;
	con->pending.width = width;
	con->pending.height = height;
	con->pending.content_x = x + e->content_dx;
	con->pending.content_y = y + e->content_dy;
	con->pending.content_width = fmax(1, width - e->border_w);
	con->pending.content_height = fmax(1, height - e->border_h);
	arrange_container(con);
	if (commit) {
		transaction_commit_dirty();
	}
}

static const char *resize_image(struct seatop_resize_floating_event *e) {
	if (e->center) {
		return "move";
	}
	return sway_mouse_resize_cursor_name(e->edges, false);
}

static void promote_resize(struct seatop_resize_floating_event *e,
		struct sway_seat *seat) {
	if (!e->pending || !e->con) {
		return;
	}
	if (e->center && !sway_mouse_resizes_from_center(e->con)) {
		seatop_begin_default(seat);
		return;
	}
	struct sway_cursor *cursor = seat->cursor;
	double cx = cursor->cursor->x;
	double cy = cursor->cursor->y;
	e->ref_lx = cx;
	e->ref_ly = cy;
	if (e->center) {
		e->offset_x = cx;
		e->offset_y = cy;
	} else {
		double border_x = e->start_x +
			((e->edges & WLR_EDGE_RIGHT) ? e->start_w : 0);
		double border_y = e->start_y +
			((e->edges & WLR_EDGE_BOTTOM) ? e->start_h : 0);
		e->offset_x = cx - border_x;
		e->offset_y = cy - border_y;
	}
	e->pending = false;
	if (!e->animation_held) {
		sway_animation_begin_interactive();
		e->animation_held = true;
	}
	container_set_resizing(e->con, true);
	container_raise_floating(e->con);
	cursor_set_image(cursor, resize_image(e), NULL);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
}

static void handle_pointer_motion_common(struct sway_seat *seat,
		uint32_t time_msec, bool commit) {
	struct seatop_resize_floating_event *e = seat->seatop_data;
	if (!e->con || e->finished) {
		return;
	}
	struct sway_cursor *cursor = seat->cursor;
	double cx = cursor->cursor->x;
	double cy = cursor->cursor->y;
	if (e->pending) {
		if (fabs(cx - e->ref_lx) <= RESIZE_SLOP &&
				fabs(cy - e->ref_ly) <= RESIZE_SLOP) {
			return;
		}
		promote_resize(e, seat);
		if (!e->con || e->pending) {
			return;
		}
	}

	double border_x = cx - e->offset_x;
	double border_y = cy - e->offset_y;
	int x = e->start_x;
	int y = e->start_y;
	int w = e->start_w;
	int h = e->start_h;

	if (e->center) {
		int nw = (int)lround(e->start_w + 2.0 * border_x);
		int nh = (int)lround(e->start_h + 2.0 * border_y);
		nw = (int)clampd(nw, e->min_w, e->max_w);
		nh = (int)clampd(nh, e->min_h, e->max_h);
		if (nw < 1) {
			nw = 1;
		}
		if (nh < 1) {
			nh = 1;
		}
		x = (int)lround(e->start_x + (e->start_w - nw) / 2.0);
		y = (int)lround(e->start_y + (e->start_h - nh) / 2.0);
		w = nw;
		h = nh;
	} else {
		int low_x = e->start_x;
		int high_x = e->start_x + e->start_w;
		int low_y = e->start_y;
		int high_y = e->start_y + e->start_h;
		if (e->edges & WLR_EDGE_LEFT) {
			span_drag_low(&low_x, high_x, border_x,
				e->min_w, e->max_w);
		} else if (e->edges & WLR_EDGE_RIGHT) {
			span_drag_high(low_x, &high_x, border_x,
				e->min_w, e->max_w);
		}
		if (e->edges & WLR_EDGE_TOP) {
			span_drag_low(&low_y, high_y, border_y,
				e->min_h, e->max_h);
		} else if (e->edges & WLR_EDGE_BOTTOM) {
			span_drag_high(low_y, &high_y, border_y,
				e->min_h, e->max_h);
		}
		x = low_x;
		y = low_y;
		w = high_x - low_x;
		h = high_y - low_y;
	}
	apply_geometry(e, x, y, w, h, commit);
}

static void handle_pointer_motion(struct sway_seat *seat,
		uint32_t time_msec) {
	handle_pointer_motion_common(seat, time_msec, true);
}

static void finish_resize(struct sway_seat *seat) {
	struct seatop_resize_floating_event *e = seat->seatop_data;
	if (e->con) {
		if (e->animation_held) {
			sway_animation_end_interactive();
			e->animation_held = false;
		}
		if (!e->pending) {
			container_set_resizing(e->con, false);
			arrange_container(e->con);
			e->finished = true;
			transaction_commit_dirty();
		} else {
			e->finished = true;
		}
	} else {
		e->finished = true;
	}
	seatop_begin_default(seat);
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		finish_resize(seat);
	}
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_resize_floating_event *e = seat->seatop_data;
	if (e->con == con) {
		con->interactive_transform = false;
		e->con = NULL;
		seatop_begin_default(seat);
	}
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	struct seatop_resize_floating_event *e = seat->seatop_data;
	if (!e->pending) {
		handle_pointer_motion_common(seat, time_msec, false);
	}
}

static void handle_end(struct sway_seat *seat) {
	struct seatop_resize_floating_event *e = seat->seatop_data;
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
	if (e->con && e->con->interactive_transform) {
		container_set_resizing(e->con, false);
	}
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_rebase,
	.unref = handle_unref,
	.end = handle_end,
};

static void begin_resize_floating(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edges, bool defer) {
	if (!con) {
		return;
	}
	bool center = edges == WLR_EDGE_NONE;
	if (center && !sway_mouse_resizes_from_center(con)) {
		return;
	}
	seatop_end(seat);

	struct seatop_resize_floating_event *e =
		calloc(1, sizeof(struct seatop_resize_floating_event));
	if (!e) {
		return;
	}
	struct sway_container *max_con = container_toplevel_ancestor(con);
	if (max_con->pending.maximized || max_con->has_maximize_restore) {
		container_restore_maximized_floating(max_con);
		if (max_con != con && con->pending.workspace) {
			arrange_workspace(con->pending.workspace);
		}
		transaction_commit_dirty();
	}
	e->con = con;
	e->edges = edges;
	e->center = center;
	e->pending = defer;
	e->ref_lx = seat->cursor->cursor->x;
	e->ref_ly = seat->cursor->cursor->y;
	e->start_x = (int)lround(con->pending.x);
	e->start_y = (int)lround(con->pending.y);
	e->start_w = (int)lround(con->pending.width);
	e->start_h = (int)lround(con->pending.height);
	if (e->start_w < 1) {
		e->start_w = 1;
	}
	if (e->start_h < 1) {
		e->start_h = 1;
	}
	e->content_dx = con->pending.content_x - con->pending.x;
	e->content_dy = con->pending.content_y - con->pending.y;
	e->border_w = fmax(0, e->start_w -
		(int)lround(con->pending.content_width));
	e->border_h = fmax(0, e->start_h -
		(int)lround(con->pending.content_height));
	compute_constraints(e);

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;

	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
	if (!defer) {
		promote_resize(e, seat);
	} else {
		cursor_set_image(seat->cursor, resize_image(e), NULL);
	}
}

void seatop_begin_resize_floating(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edge) {
	begin_resize_floating(seat, con, edge, false);
}

void seatop_begin_resize_floating_threshold(struct sway_seat *seat,
		struct sway_container *con, enum wlr_edges edge) {
	begin_resize_floating(seat, con, edge, true);
}
