#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>
#include <wlr/util/box.h>
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/maximize.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "list.h"
#include "log.h"

static struct sway_container *top_tiling_container(
		struct sway_container *con) {
	while (con && con->pending.parent) {
		con = con->pending.parent;
	}
	return con;
}

static struct sway_container *top_floating_container(
		struct sway_container *con) {
	if (!con) {
		return NULL;
	}
	con = container_toplevel_ancestor(con);
	return container_is_floating(con) ? con : NULL;
}

static bool scrolling_workspace(struct sway_workspace *ws) {
	return ws && ws->layout_state.mode == SWAY_LAYOUT_SCROLLING;
}

static void set_max_flag_recursive(struct sway_container *con, bool maximize) {
	if (!con) {
		return;
	}
	if (con->pending.maximized != maximize) {
		con->pending.maximized = maximize;
		node_set_dirty(&con->node);
		if (con->view) {
			view_set_maximized(con->view, maximize);
			ipc_event_window(con, "maximize");
		}
	}
	if (con->pending.children) {
		for (int i = 0; i < con->pending.children->length; ++i) {
			set_max_flag_recursive(con->pending.children->items[i], maximize);
		}
	}
}

void container_sync_scrolling_maximized(struct sway_container *column) {
	if (!column) {
		return;
	}
	set_max_flag_recursive(column, column->maximize_full_width);
}

static void clear_classic_workspace_maximized(struct sway_workspace *ws) {
	if (!ws || !ws->maximized) {
		return;
	}
	struct sway_container *cover = ws->maximized;
	ws->maximized = NULL;
	set_max_flag_recursive(cover, false);
	node_set_dirty(&ws->node);
}

static void clear_classic_workspace_maximized_arranged(
		struct sway_workspace *ws) {
	if (!ws || !ws->maximized) {
		return;
	}
	struct sway_container *cover = ws->maximized;
	ws->maximized = NULL;
	arrange_workspace(ws);
	set_max_flag_recursive(cover, false);
	node_set_dirty(&ws->node);
}

void container_clear_classic_maximized_workspace(struct sway_workspace *ws) {
	clear_classic_workspace_maximized(ws);
}

void container_clear_scrolling_maximized(struct sway_container *column,
		bool restore_extent) {
	if (!column) {
		return;
	}
	bool was_maximized = column->maximize_full_width;
	double restore = column->maximize_restore_extent;
	if (was_maximized && restore_extent &&
			isfinite(restore) && restore > 0) {
		column->scrolling_extent = restore;
	}
	column->maximize_full_width = false;
	column->maximize_restore_extent = 0;
	if (was_maximized || column->pending.maximized) {
		node_set_dirty(&column->node);
	}
	/* Also clear any stale leaf flag left by a structural edit. */
	set_max_flag_recursive(column, false);
	struct sway_workspace *ws = column->pending.workspace;
	if (ws && was_maximized) {
		node_set_dirty(&ws->node);
	}
}

void container_transfer_scrolling_maximized(struct sway_container *from,
		struct sway_container *to) {
	if (!from || !to || !from->maximize_full_width) {
		return;
	}
	to->maximize_full_width = true;
	to->maximize_restore_extent = from->maximize_restore_extent;
	to->scrolling_extent = from->scrolling_extent;
	from->maximize_full_width = false;
	from->maximize_restore_extent = 0;
	node_set_dirty(&from->node);
	node_set_dirty(&to->node);
	set_max_flag_recursive(to, true);
	struct sway_workspace *ws = to->pending.workspace;
	if (ws) {
		node_set_dirty(&ws->node);
	}
}

void container_clear_workspace_maximized(struct sway_workspace *ws) {
	if (!ws) {
		return;
	}
	clear_classic_workspace_maximized(ws);
	for (int i = 0; i < ws->tiling->length; ++i) {
		struct sway_container *column = ws->tiling->items[i];
		if (column->maximize_full_width || column->pending.maximized) {
			container_clear_scrolling_maximized(column, true);
		}
	}
}

static void restore_floating_box(struct sway_container *con) {
	if (con->has_maximize_restore) {
		con->pending.x = con->maximize_restore.x;
		con->pending.y = con->maximize_restore.y;
		con->pending.width = con->maximize_restore.width;
		con->pending.height = con->maximize_restore.height;
	}
	con->has_maximize_restore = false;
	memset(&con->maximize_restore, 0, sizeof(con->maximize_restore));
}

static void floating_outer_extras(struct sway_container *con,
		double *extra_w, double *extra_h) {
	*extra_w = 0;
	*extra_h = 0;
	if (!con->view) {
		return;
	}
	if (con->pending.border == B_NORMAL) {
		double border = con->pending.border_thickness;
		*extra_w = border * 2;
		*extra_h = container_titlebar_height() + border;
	} else if (con->pending.border == B_PIXEL) {
		double border = con->pending.border_thickness;
		*extra_w = border * 2;
		*extra_h = border * 2;
	}
}

static bool floating_maximized_box(struct sway_container *con,
		struct wlr_box *out) {
	struct sway_workspace *ws = con->pending.workspace;
	if (!ws || ws->width <= 0 || ws->height <= 0) {
		return false;
	}
	struct wlr_box area;
	workspace_get_box(ws, &area);
	if (area.width <= 0 || area.height <= 0) {
		return false;
	}

	double extra_w, extra_h;
	floating_outer_extras(con, &extra_w, &extra_h);
	double min_content_w = 1, max_content_w = DBL_MAX;
	double min_content_h = 1, max_content_h = DBL_MAX;
	if (con->view) {
		view_get_constraints(con->view, &min_content_w, &max_content_w,
			&min_content_h, &max_content_h);
	}
	int config_min_w = 0, config_max_w = INT_MAX;
	int config_min_h = 0, config_max_h = INT_MAX;
	floating_calculate_constraints(&config_min_w, &config_max_w,
		&config_min_h, &config_max_h);

	double min_w = min_content_w + extra_w;
	double max_w = max_content_w >= DBL_MAX / 2.0 ? DBL_MAX :
		max_content_w + extra_w;
	double min_h = min_content_h + extra_h;
	double max_h = max_content_h >= DBL_MAX / 2.0 ? DBL_MAX :
		max_content_h + extra_h;
	if (config_min_w > 0) {
		min_w = fmax(min_w, config_min_w);
	}
	if (config_max_w > 0 && config_max_w < INT_MAX) {
		max_w = fmin(max_w, config_max_w);
	}
	if (config_min_h > 0) {
		min_h = fmax(min_h, config_min_h);
	}
	if (config_max_h > 0 && config_max_h < INT_MAX) {
		max_h = fmin(max_h, config_max_h);
	}
	if (max_w < min_w) {
		max_w = min_w;
	}
	if (max_h < min_h) {
		max_h = min_h;
	}

	double width = fmin(max_w, fmax(min_w, (double)area.width));
	double height = fmin(max_h, fmax(min_h, (double)area.height));
	width = fmax(1.0, width);
	height = fmax(1.0, height);

	out->x = (int)lround(area.x + (area.width - width) / 2.0);
	out->y = (int)lround(area.y + (area.height - height) / 2.0);
	out->width = (int)lround(width);
	out->height = (int)lround(height);
	return true;
}

void container_refit_maximized_floating(struct sway_container *con) {
	if (!con || !con->pending.maximized ||
			!con->has_maximize_restore ||
			con->pending.fullscreen_mode != FULLSCREEN_NONE ||
			!container_is_floating(con)) {
		return;
	}
	struct wlr_box box;
	if (!floating_maximized_box(con, &box)) {
		return;
	}
	if ((int)lround(con->pending.x) == box.x &&
			(int)lround(con->pending.y) == box.y &&
			(int)lround(con->pending.width) == box.width &&
			(int)lround(con->pending.height) == box.height) {
		return;
	}
	con->pending.x = box.x;
	con->pending.y = box.y;
	con->pending.width = box.width;
	con->pending.height = box.height;
	node_set_dirty(&con->node);
}

void container_transform_maximize_restore(struct sway_container *con,
		struct wlr_box *old, struct wlr_box *new) {
	if (!con || !con->has_maximize_restore ||
			!old || !new || old->width <= 0 || old->height <= 0 ||
			new->width <= 0 || new->height <= 0) {
		return;
	}
	struct wlr_box *restore = &con->maximize_restore;
	double rel_x = restore->x - old->x + restore->width / 2.0;
	double rel_y = restore->y - old->y + restore->height / 2.0;
	restore->x = (int)lround(new->x +
		(rel_x * new->width) / old->width - restore->width / 2.0);
	restore->y = (int)lround(new->y +
		(rel_y * new->height) / old->height - restore->height / 2.0);
}

static bool set_floating_maximized(struct sway_container *con, bool maximize) {
	if (maximize) {
		if (con->pending.maximized && con->has_maximize_restore) {
			container_refit_maximized_floating(con);
			if (con->view) {
				arrange_container(con);
			}
			return true;
		}
		struct wlr_box restore = {
			.x = (int)lround(con->pending.x),
			.y = (int)lround(con->pending.y),
			.width = (int)lround(con->pending.width),
			.height = (int)lround(con->pending.height),
		};
		struct wlr_box box;
		if (!floating_maximized_box(con, &box)) {
			return false;
		}
		con->maximize_restore = restore;
		con->has_maximize_restore = true;
		con->pending.x = box.x;
		con->pending.y = box.y;
		con->pending.width = box.width;
		con->pending.height = box.height;
		node_set_dirty(&con->node);
		if (con->view) {
			arrange_container(con);
		}
		set_max_flag_recursive(con, true);
		return true;
	}

	if (!con->pending.maximized && !con->has_maximize_restore) {
		return true;
	}
	restore_floating_box(con);
	node_set_dirty(&con->node);
	if (con->view) {
		arrange_container(con);
	}
	set_max_flag_recursive(con, false);
	return true;
}

bool container_restore_maximized_floating(struct sway_container *con) {
	if (!con) {
		return false;
	}
	if (!con->pending.maximized && !con->has_maximize_restore) {
		return false;
	}
	restore_floating_box(con);
	node_set_dirty(&con->node);
	if (con->view) {
		arrange_container(con);
	}
	set_max_flag_recursive(con, false);
	return true;
}

static bool set_classic_maximized(struct sway_workspace *ws,
		struct sway_container *target, bool maximize) {
	if (maximize) {
		if (ws->maximized == target) {
			if (!target->pending.maximized) {
				set_max_flag_recursive(target, true);
			}
			return true;
		}
		struct sway_container *old_cover = ws->maximized;
		ws->maximized = target;
		arrange_workspace(ws);
		if (old_cover && old_cover != target) {
			set_max_flag_recursive(old_cover, false);
		}
		set_max_flag_recursive(target, true);
		node_set_dirty(&ws->node);
		return true;
	}
	if (ws->maximized == target) {
		clear_classic_workspace_maximized_arranged(ws);
	}
	return true;
}

static bool set_scrolling_maximized(struct sway_container *column,
		bool maximize) {
	if (!column || !column->pending.workspace ||
			container_is_floating_or_child(column)) {
		return false;
	}
	struct sway_workspace *ws = column->pending.workspace;
	if (column->maximize_full_width == maximize) {
		container_sync_scrolling_maximized(column);
		return true;
	}
	if (maximize) {
		double extent = column->scrolling_extent;
		if (!isfinite(extent) || extent <= 0) {
			extent = ws->layout_state.scrolling_extent;
		}
		if (!isfinite(extent) || extent <= 0) {
			extent = 0.5;
		}
		column->maximize_restore_extent = fmin(4.0, fmax(0.1, extent));
		column->scrolling_extent = 1.0;
		column->maximize_full_width = true;
		node_set_dirty(&column->node);
		node_set_dirty(&ws->node);
		arrange_workspace(ws);
		container_sync_scrolling_maximized(column);
	} else {
		double restore = column->maximize_restore_extent;
		if (isfinite(restore) && restore > 0) {
			column->scrolling_extent = fmin(4.0, fmax(0.1, restore));
		}
		column->maximize_full_width = false;
		column->maximize_restore_extent = 0;
		node_set_dirty(&column->node);
		node_set_dirty(&ws->node);
		arrange_workspace(ws);
		container_sync_scrolling_maximized(column);
	}
	return true;
}

static struct sway_container *resolve_maximize_target(
		struct sway_container *con) {
	if (!con) {
		return NULL;
	}
	if (container_is_floating_or_child(con)) {
		return top_floating_container(con);
	}
	if (con->view) {
		return con;
	}
	struct sway_seat *seat = config->handler_context.seat;
	if (!seat) {
		seat = input_manager_current_seat();
	}
	if (!seat) {
		return NULL;
	}
	return seat_get_focus_inactive_view(seat, &con->node);
}

bool container_is_maximized_target(struct sway_container *con) {
	struct sway_container *target = resolve_maximize_target(con);
	if (!target || !target->pending.workspace) {
		return false;
	}
	if (container_is_floating(target)) {
		return target->pending.maximized;
	}
	struct sway_workspace *ws = target->pending.workspace;
	if (scrolling_workspace(ws)) {
		struct sway_container *column = top_tiling_container(target);
		return column && column->maximize_full_width;
	}
	return ws->maximized == target;
}

static bool set_maximized_internal(struct sway_container *con, bool maximize) {
	struct sway_container *target = resolve_maximize_target(con);
	if (!target || target->scratchpad || !target->pending.workspace ||
			container_is_fullscreen_or_child(target)) {
		return false;
	}
	if (container_is_floating(target)) {
		return set_floating_maximized(target, maximize);
	}
	struct sway_workspace *ws = target->pending.workspace;
	if (scrolling_workspace(ws)) {
		struct sway_container *column = top_tiling_container(target);
		if (!column || column->pending.workspace != ws ||
				list_find(ws->tiling, column) < 0) {
			return false;
		}
		return set_scrolling_maximized(column, maximize);
	}
	return set_classic_maximized(ws, target, maximize);
}

bool container_set_maximized(struct sway_container *con, bool maximize) {
	if (!con) {
		return false;
	}
	if (container_is_fullscreen_or_child(con)) {
		return false;
	}
	return set_maximized_internal(con, maximize);
}

bool container_clear_maximized(struct sway_container *con) {
	if (!con) {
		return false;
	}
	if (con->pending.workspace && !scrolling_workspace(con->pending.workspace)) {
		struct sway_workspace *ws = con->pending.workspace;
		if (ws->maximized &&
				(ws->maximized == con ||
				 container_has_ancestor(ws->maximized, con) ||
				 container_has_ancestor(con, ws->maximized))) {
			clear_classic_workspace_maximized(ws);
			return true;
		}
	}
	struct sway_container *target = resolve_maximize_target(con);
	if (!target) {
		return false;
	}
	if (target->scratchpad) {
		/* Hidden scratchpad windows may already lack a workspace. Clear any
		 * leftover floating maximize state directly. */
		if (target->pending.maximized || target->has_maximize_restore) {
			restore_floating_box(target);
			set_max_flag_recursive(target, false);
			node_set_dirty(&target->node);
			return true;
		}
		return false;
	}
	struct sway_workspace *ws = target->pending.workspace;
	if (!ws) {
		if (target->pending.maximized || target->has_maximize_restore) {
			restore_floating_box(target);
			set_max_flag_recursive(target, false);
			node_set_dirty(&target->node);
			return true;
		}
		return false;
	}
	if (container_is_floating(target)) {
		bool was = target->pending.maximized || target->has_maximize_restore;
		if (was) {
			restore_floating_box(target);
			set_max_flag_recursive(target, false);
			node_set_dirty(&target->node);
			if (target->view) {
				arrange_container(target);
			}
		}
		return was;
	}
	if (scrolling_workspace(ws)) {
		struct sway_container *column = top_tiling_container(target);
		if (column && column->maximize_full_width) {
			container_clear_scrolling_maximized(column, true);
			return true;
		}
		return false;
	}
	if (ws->maximized &&
			(ws->maximized == target ||
			 container_has_ancestor(ws->maximized, target) ||
			 container_has_ancestor(target, ws->maximized))) {
		clear_classic_workspace_maximized(ws);
		return true;
	}
	return false;
}

void container_clear_tile_cover_for_focus(struct sway_workspace *ws,
		struct sway_container *target) {
	if (!ws || !ws->maximized || scrolling_workspace(ws) || !target ||
			ws->fullscreen) {
		return;
	}
	if (ws->maximized == target) {
		return;
	}
	if (container_is_floating_or_child(target)) {
		return;
	}
	/* Keeping focus on the covering tile or one of its ancestors does not hide
	 * the focused node. */
	if (container_has_ancestor(ws->maximized, target) ||
			container_has_ancestor(target, ws->maximized)) {
		return;
	}
	clear_classic_workspace_maximized_arranged(ws);
}

bool container_restore_maximized_for_move(struct sway_container *con) {
	if (!con || !con->pending.workspace) {
		return false;
	}
	if (container_is_floating_or_child(con)) {
		return false;
	}
	struct sway_workspace *ws = con->pending.workspace;
	bool changed = false;
	if (ws->maximized &&
			(ws->maximized == con ||
			 container_has_ancestor(ws->maximized, con))) {
		clear_classic_workspace_maximized(ws);
		changed = true;
	}
	if (scrolling_workspace(ws)) {
		struct sway_container *column = top_tiling_container(con);
		if (column && column->maximize_full_width) {
			container_clear_scrolling_maximized(column, true);
			changed = true;
		}
	}
	if (changed) {
		arrange_workspace(ws);
	}
	return changed;
}

bool container_restore_maximized_for_resize(struct sway_container *con) {
	if (!con || !con->pending.workspace) {
		return false;
	}
	if (container_is_floating_or_child(con)) {
		struct sway_container *floater = top_floating_container(con);
		return container_restore_maximized_floating(floater);
	}
	return container_restore_maximized_for_move(con);
}

void container_detach_maximize_cleanup(struct sway_container *child) {
	if (!child || !child->pending.workspace) {
		return;
	}
	struct sway_workspace *ws = child->pending.workspace;
	if (ws->maximized &&
			(ws->maximized == child ||
			 container_has_ancestor(ws->maximized, child))) {
		clear_classic_workspace_maximized(ws);
	}
	if (!scrolling_workspace(ws)) {
		return;
	}
	struct sway_container *column = top_tiling_container(child);
	if (!column || column->pending.workspace != ws ||
			list_find(ws->tiling, column) < 0 ||
			!column->maximize_full_width) {
		return;
	}
	if (child == column) {
		/* Moving the whole column clears its full-width state. */
		container_clear_scrolling_maximized(column, true);
	} else {
		/* A row leaving a full-width column stops being maximized itself; the
		 * column stays full-width for the remaining rows. */
		set_max_flag_recursive(child, false);
	}
}

void container_replace_maximize_cleanup(struct sway_container *container,
		struct sway_container *replacement) {
	if (!container || !replacement) {
		return;
	}
	if (container->maximize_full_width) {
		container_transfer_scrolling_maximized(container, replacement);
		return;
	}
	struct sway_workspace *ws = container->pending.workspace;
	if (ws && ws->maximized &&
			(ws->maximized == container ||
			 container_has_ancestor(ws->maximized, container))) {
		clear_classic_workspace_maximized(ws);
	}
	if (container->has_maximize_restore && container->pending.maximized) {
		replacement->has_maximize_restore = true;
		replacement->maximize_restore = container->maximize_restore;
		replacement->pending.maximized = true;
		container->has_maximize_restore = false;
		memset(&container->maximize_restore, 0,
			sizeof(container->maximize_restore));
		node_set_dirty(&replacement->node);
		node_set_dirty(&container->node);
	}
}
