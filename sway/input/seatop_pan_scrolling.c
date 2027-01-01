#include <wlr/types/wlr_cursor.h>
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct seatop_pan_scrolling_event {
	struct sway_workspace *ws;
	double last_pos;
	bool vertical;
};

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		transaction_commit_dirty();
		seatop_begin_default(seat);
	}
}

static void handle_pointer_motion(struct sway_seat *seat,
		uint32_t time_msec) {
	struct seatop_pan_scrolling_event *e = seat->seatop_data;
	double pos = e->vertical ?
		seat->cursor->cursor->y : seat->cursor->cursor->x;
	double delta = pos - e->last_pos;
	e->last_pos = pos;
	if (delta == 0 || !e->ws ||
			e->ws->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		return;
	}
	if (sway_layout_scrolling_scroll(e->ws, -delta)) {
		transaction_commit_dirty();
	}
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_pan_scrolling_event *e = seat->seatop_data;
	if (e->ws && con->pending.workspace == e->ws &&
			!container_is_floating_or_child(con)) {
		// Keep panning the workspace even if a container disappears.
	}
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	handle_pointer_motion(seat, time_msec);
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_rebase,
	.unref = handle_unref,
	.allow_set_cursor = true,
};

void seatop_begin_scroll_pan(struct sway_seat *seat,
		struct sway_workspace *ws) {
	seatop_end(seat);
	struct seatop_pan_scrolling_event *e =
		calloc(1, sizeof(struct seatop_pan_scrolling_event));
	if (!e) {
		return;
	}
	e->ws = ws;
	e->vertical = ws->layout_state.scrolling_axis ==
		SWAY_SCROLLING_VERTICAL;
	e->last_pos = e->vertical ?
		seat->cursor->cursor->y : seat->cursor->cursor->x;
	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;
	cursor_set_image(seat->cursor,
		e->vertical ? "ns-resize" : "ew-resize", NULL);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
}
