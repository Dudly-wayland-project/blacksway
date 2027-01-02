#include <math.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/util/box.h>
#include "sway/animation.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/maximize.h"
#include "sway/tree/root.h"
#include "sway/tree/workspace.h"

struct seatop_move_floating_event {
	struct sway_container *con;
	double offset_x, offset_y;
	double drag_x, drag_y;
	bool animation_held;
	bool finished;
};

static void apply_drag_position(struct seatop_move_floating_event *e,
		double x, double y) {
	struct sway_container *con = e->con;
	e->drag_x = x;
	e->drag_y = y;
	int ix = (int)lround(x);
	int iy = (int)lround(y);
	con->drag_presentation = true;
	con->drag_x = ix;
	con->drag_y = iy;
	con->interactive_transform = true;
	if (con->scene_tree->node.parent != root->layers.floating) {
		blacksway_scene_node_reparent(&con->scene_tree->node,
			root->layers.floating);
	}
	blacksway_scene_node_set_enabled(&con->scene_tree->node, true);
	blacksway_scene_node_raise_to_top(&con->scene_tree->node);
	blacksway_scene_node_set_position(&con->scene_tree->node, ix, iy);
	con->anim_prev_x = ix;
	con->anim_prev_y = iy;
	con->anim_prev_width = con->current.width;
	con->anim_prev_height = con->current.height;
	con->anim_prev_valid = true;
}

static void clamp_position(struct sway_container *con) {
	if (!con || container_is_scratchpad_hidden(con)) {
		return;
	}
	struct sway_output *output = container_floating_find_output(con);
	if (!output || !output->enabled) {
		return;
	}
	struct wlr_box usable = {
		.x = output->lx + output->usable_area.x,
		.y = output->ly + output->usable_area.y,
		.width = output->usable_area.width,
		.height = output->usable_area.height,
	};
	if (usable.width <= 0 || usable.height <= 0) {
		return;
	}
	int width = (int)lround(con->pending.width);
	int height = (int)lround(con->pending.height);
	int visible_x = width / 4;
	if (visible_x < 10) {
		visible_x = 10;
	} else if (visible_x > 75) {
		visible_x = 75;
	}
	int visible_y = height / 4;
	if (visible_y < 10) {
		visible_y = 10;
	} else if (visible_y > 75) {
		visible_y = 75;
	}
	int min_x = usable.x + visible_x - width;
	int max_x = usable.x + usable.width - visible_x;
	int min_y = usable.y + visible_y - height;
	int max_y = usable.y + usable.height - visible_y;
	if (min_x > max_x) {
		min_x = max_x = usable.x;
	}
	if (min_y > max_y) {
		min_y = max_y = usable.y;
	}
	double x = con->pending.x;
	double y = con->pending.y;
	if (x < min_x) {
		x = min_x;
	} else if (x > max_x) {
		x = max_x;
	}
	if (y < min_y) {
		y = min_y;
	} else if (y > max_y) {
		y = max_y;
	}
	if (x != con->pending.x || y != con->pending.y) {
		container_floating_translate(con, x - con->pending.x,
			y - con->pending.y);
	}
}

static void finalize_move(struct sway_seat *seat) {
	struct seatop_move_floating_event *e = seat->seatop_data;
	struct sway_container *con = e->con;
	if (con) {
		container_floating_translate(con,
			e->drag_x - con->pending.x,
			e->drag_y - con->pending.y);
		if (e->animation_held) {
			sway_animation_end_interactive();
			e->animation_held = false;
		}
		con->drag_presentation = false;
		con->interactive_transform = false;
		clamp_position(con);
		container_floating_move_to(con, con->pending.x, con->pending.y);
		e->finished = true;
		transaction_commit_dirty();
	} else {
		e->finished = true;
	}
	seatop_begin_default(seat);
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		finalize_move(seat);
	}
}

static void handle_tablet_tool_tip(struct sway_seat *seat,
		struct sway_tablet_tool *tool, uint32_t time_msec,
		enum wlr_tablet_tool_tip_state state) {
	if (state == WLR_TABLET_TOOL_TIP_UP) {
		finalize_move(seat);
	}
}

static void handle_pointer_motion_common(struct sway_seat *seat) {
	struct seatop_move_floating_event *e = seat->seatop_data;
	if (!e->con || e->finished) {
		return;
	}
	struct wlr_cursor *cursor = seat->cursor->cursor;
	double x = cursor->x - e->offset_x;
	double y = cursor->y - e->offset_y;
	apply_drag_position(e, x, y);
}

static void handle_pointer_motion(struct sway_seat *seat, uint32_t time_msec) {
	handle_pointer_motion_common(seat);
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_move_floating_event *e = seat->seatop_data;
	if (e->con == con) {
		con->drag_presentation = false;
		con->interactive_transform = false;
		e->con = NULL;
		seatop_begin_default(seat);
	}
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	handle_pointer_motion_common(seat);
}

static void handle_end(struct sway_seat *seat) {
	struct seatop_move_floating_event *e = seat->seatop_data;
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
	if (e->con && e->con->drag_presentation) {
		e->con->drag_presentation = false;
		e->con->interactive_transform = false;
		struct sway_workspace *ws = e->con->pending.workspace;
		if (ws) {
			arrange_workspace(ws);
			transaction_commit_dirty();
		}
	}
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.tablet_tool_tip = handle_tablet_tool_tip,
	.rebase = handle_rebase,
	.unref = handle_unref,
	.end = handle_end,
};

void seatop_begin_move_floating(struct sway_seat *seat,
		struct sway_container *con) {
	seatop_end(seat);

	struct sway_cursor *cursor = seat->cursor;
	struct seatop_move_floating_event *e =
		calloc(1, sizeof(struct seatop_move_floating_event));
	if (!e) {
		return;
	}
	if (con->pending.maximized || con->has_maximize_restore) {
		double cx = cursor->cursor->x;
		double cy = cursor->cursor->y;
		double fx = con->pending.width > 0 ?
			(cx - con->pending.x) / con->pending.width : 0.5;
		double fy = con->pending.height > 0 ?
			(cy - con->pending.y) / con->pending.height : 0.5;
		fx = fmin(1.0, fmax(0.0, fx));
		fy = fmin(1.0, fmax(0.0, fy));
		if (container_restore_maximized_floating(con)) {
			double new_x = cx - fx * con->pending.width;
			double new_y = cy - fy * con->pending.height;
			container_floating_translate(con,
				new_x - con->pending.x, new_y - con->pending.y);
			struct sway_workspace *ws = con->pending.workspace;
			if (ws) {
				arrange_workspace(ws);
			}
			transaction_commit_dirty();
		}
	}
	e->con = con;
	e->offset_x = cursor->cursor->x - con->pending.x;
	e->offset_y = cursor->cursor->y - con->pending.y;

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;
	sway_animation_begin_interactive();
	e->animation_held = true;

	container_raise_floating(con);
	apply_drag_position(e, con->pending.x, con->pending.y);

	cursor_set_image(cursor, "grabbing", NULL);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
}
