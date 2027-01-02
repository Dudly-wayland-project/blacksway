#include <math.h>
#include <wlr/types/wlr_cursor.h>
#include "sway/animation.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct seatop_pan_scrolling_event {
	struct sway_workspace *ws;
	double start_pos;
	double start_offset;
	bool vertical;
	bool animation_held;
};

static double pointer_axis_pos(struct sway_seat *seat, bool vertical) {
	struct wlr_cursor *cursor = seat->cursor->cursor;
	return vertical ? cursor->y : cursor->x;
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		transaction_commit_dirty();
		seatop_begin_default(seat);
	}
}

static void handle_pointer_motion_common(struct sway_seat *seat,
		bool commit) {
	struct seatop_pan_scrolling_event *e = seat->seatop_data;
	if (!e->ws || e->ws->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		return;
	}
	double pos = pointer_axis_pos(seat, e->vertical);
	double current = e->ws->layout_state.scrolling_offset;
	double wanted = e->start_offset - (pos - e->start_pos);
	double delta = wanted - current;
	if (fabs(delta) < 1e-6) {
		return;
	}
	if (sway_layout_scrolling_scroll(e->ws, delta) && commit) {
		transaction_commit_dirty();
	}
}

static void handle_pointer_motion(struct sway_seat *seat,
		uint32_t time_msec) {
	handle_pointer_motion_common(seat, true);
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	// Keep panning the workspace even if a container disappears.
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	handle_pointer_motion_common(seat, false);
}

static void handle_end(struct sway_seat *seat) {
	struct seatop_pan_scrolling_event *e = seat->seatop_data;
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_rebase,
	.unref = handle_unref,
	.end = handle_end,
	.allow_set_cursor = true,
};

static bool begin_pan(struct sway_seat *seat, struct sway_workspace *ws,
		double travel) {
	if (!ws || ws->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		return false;
	}
	seatop_end(seat);
	struct seatop_pan_scrolling_event *e =
		calloc(1, sizeof(struct seatop_pan_scrolling_event));
	if (!e) {
		return false;
	}
	e->ws = ws;
	e->vertical = ws->layout_state.scrolling_axis ==
		SWAY_SCROLLING_VERTICAL;
	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;
	sway_animation_begin_interactive();
	e->animation_held = true;

	if (travel != 0) {
		double current = ws->layout_state.scrolling_offset;
		double target = current - travel;
		if (sway_layout_scrolling_scroll(ws, target - current)) {
			transaction_commit_dirty();
		}
	}
	e->start_pos = pointer_axis_pos(seat, e->vertical);
	e->start_offset = ws->layout_state.scrolling_offset;
	if (!isfinite(e->start_offset)) {
		e->start_offset = 0;
	}
	cursor_set_image(seat->cursor, "grabbing", NULL);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
	return true;
}

void seatop_begin_scroll_pan(struct sway_seat *seat,
		struct sway_workspace *ws) {
	begin_pan(seat, ws, 0);
}

void seatop_begin_scroll_pan_travel(struct sway_seat *seat,
		struct sway_workspace *ws, double travel) {
	begin_pan(seat, ws, travel);
}
