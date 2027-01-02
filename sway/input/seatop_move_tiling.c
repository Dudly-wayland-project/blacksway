#define _POSIX_C_SOURCE 200809L
#include <float.h>
#include <limits.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/util/edges.h>
#include "sway/animation.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/server.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/maximize.h"
#include "sway/tree/node.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "log.h"

// Thickness of the dropzone when dragging to the edge of a layout container
#define DROP_LAYOUT_BORDER 30
// Thickness of indicator when dropping onto a titlebar.  This should be a
// multiple of 2.
#define DROP_SPLIT_INDICATOR 10

#define SCROLL_EDGE_TRIGGER 40.0
#define SCROLL_EDGE_DROP_WIDTH 32.0
#define SCROLL_EDGE_MAX_SPEED 900.0
#define SCROLL_EDGE_DELAY_MS 160
#define SCROLL_EDGE_TICK_MS 16
#define SCROLL_EDGE_MAX_ELAPSED_MS 50
#define COLUMN_HINT_WIDTH 300
#define ROW_HINT_EDGE_HEIGHT 150
#define ROW_HINT_MID_HEIGHT 300

struct seatop_move_tiling_event {
	struct sway_container *con;
	struct sway_seat *seat;
	struct sway_workspace *source_ws;

	struct sway_node *target_node;
	struct sway_workspace *target_ws;
	enum wlr_edges target_edge;
	int target_column; // Gap index for scrolling column drops.
	bool target_is_gap;
	bool split_target;
	bool insert_after_target;
	struct wlr_box hint_box;

	struct blacksway_scene_rect *indicator_rect;

	double ref_lx, ref_ly; // cursor's x/y at start of op
	double offset_x, offset_y;
	double last_x, last_y;
	double threshold;
	bool pending;
	bool lifted;
	bool titlebar;
	bool drag_finished;
	bool animation_held;

	// Edge scrolling of a scrolling workspace while dragging a tiled window.
	struct wl_event_source *scroll_timer;
	struct sway_workspace *scroll_ws;
	double scroll_speed;
	bool scroll_moving;
	uint32_t scroll_since;
	bool scroll_armed;
};

static uint32_t monotonic_msec(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u +
		(uint64_t)ts.tv_nsec / 1000000u);
}

static struct sway_container *top_tiling_tile(struct sway_container *con) {
	while (con && con->pending.parent) {
		con = con->pending.parent;
	}
	return con;
}

static void update_indicator(struct seatop_move_tiling_event *e,
		const struct wlr_box *box) {
	if (!e->indicator_rect) {
		return;
	}
	if (!box || box->width <= 0 || box->height <= 0) {
		blacksway_scene_rect_set_size(e->indicator_rect, 0, 0);
		return;
	}
	blacksway_scene_node_set_enabled(&e->indicator_rect->node, true);
	blacksway_scene_node_set_position(&e->indicator_rect->node,
		box->x, box->y);
	blacksway_scene_rect_set_size(e->indicator_rect,
		box->width, box->height);
}

static void hide_indicator(struct seatop_move_tiling_event *e) {
	if (e->indicator_rect) {
		blacksway_scene_rect_set_size(e->indicator_rect, 0, 0);
	}
}

static void clear_target(struct seatop_move_tiling_event *e) {
	e->target_node = NULL;
	e->target_ws = NULL;
	e->target_edge = WLR_EDGE_NONE;
	e->target_column = -1;
	e->target_is_gap = false;
	e->split_target = false;
	e->insert_after_target = false;
	hide_indicator(e);
}

static void set_target(struct seatop_move_tiling_event *e,
		struct sway_workspace *ws, struct sway_node *node,
		enum wlr_edges edge, const struct wlr_box *hint) {
	e->target_node = node;
	e->target_ws = ws;
	e->target_edge = edge;
	if (hint) {
		e->hint_box = *hint;
		update_indicator(e, hint);
	} else {
		hide_indicator(e);
	}
}

static struct wlr_box clamp_box_to_bounds(struct wlr_box box,
		const struct wlr_box *bounds) {
	if (box.width <= 0 || box.height <= 0 ||
			bounds->width <= 0 || bounds->height <= 0) {
		return (struct wlr_box){0};
	}
	if (box.width > bounds->width) {
		box.width = bounds->width;
	}
	if (box.height > bounds->height) {
		box.height = bounds->height;
	}
	if (box.x < bounds->x) {
		box.x = bounds->x;
	}
	if (box.y < bounds->y) {
		box.y = bounds->y;
	}
	if (box.x + box.width > bounds->x + bounds->width) {
		box.x = bounds->x + bounds->width - box.width;
	}
	if (box.y + box.height > bounds->y + bounds->height) {
		box.y = bounds->y + bounds->height - box.height;
	}
	return box;
}

static struct wlr_box workspace_box(struct sway_workspace *ws) {
	struct wlr_box box = {0};
	if (ws) {
		workspace_get_box(ws, &box);
	}
	return box;
}

static struct sway_workspace *workspace_at_pointer(double lx, double ly,
		struct sway_output **out_output) {
	struct wlr_output *wlr_output = wlr_output_layout_output_at(
		root->output_layout, lx, ly);
	if (out_output) {
		*out_output = NULL;
	}
	if (!wlr_output || !wlr_output->data) {
		return NULL;
	}
	struct sway_output *output = wlr_output->data;
	if (!output->enabled) {
		return NULL;
	}
	if (out_output) {
		*out_output = output;
	}
	return output_get_active_workspace(output);
}

static struct sway_node *node_at_coords_ignoring(struct sway_seat *seat,
		struct sway_container *skip, double lx, double ly,
		struct wlr_surface **surface, double *sx, double *sy) {
	if (!skip || !skip->scene_tree) {
		return node_at_coords(seat, lx, ly, surface, sx, sy);
	}
	bool enabled = skip->scene_tree->node.enabled;
	if (enabled) {
		blacksway_scene_node_set_enabled(&skip->scene_tree->node, false);
	}
	struct sway_node *node = node_at_coords(seat, lx, ly, surface, sx, sy);
	if (enabled) {
		blacksway_scene_node_set_enabled(&skip->scene_tree->node, true);
	}
	return node;
}

static void drag_present(struct seatop_move_tiling_event *e,
		double x, double y) {
	struct sway_container *con = e->con;
	if (!con || !con->scene_tree) {
		return;
	}
	int ix = (int)lround(x);
	int iy = (int)lround(y);
	con->drag_presentation = true;
	con->drag_x = ix;
	con->drag_y = iy;
	con->interactive_transform = true;
	blacksway_scene_node_set_enabled(&con->scene_tree->node, true);
	blacksway_scene_node_raise_to_top(&con->scene_tree->node);
	int px = 0, py = 0;
	struct blacksway_scene_tree *parent =
		con->scene_tree->node.parent;
	if (parent) {
		blacksway_scene_node_coords(&parent->node, &px, &py);
	}
	blacksway_scene_node_set_position(&con->scene_tree->node,
		ix - px, iy - py);
	con->anim_prev_x = ix;
	con->anim_prev_y = iy;
	con->anim_prev_width = con->current.width;
	con->anim_prev_height = con->current.height;
	con->anim_prev_valid = true;
}

static void lift_move(struct seatop_move_tiling_event *e) {
	if (e->lifted || !e->con) {
		return;
	}
	e->pending = false;
	e->lifted = true;
	if (!e->animation_held) {
		sway_animation_begin_interactive();
		e->animation_held = true;
	}
	struct sway_cursor *cursor = e->seat->cursor;
	double cx = cursor->cursor->x;
	double cy = cursor->cursor->y;
	if (e->con && container_is_maximized_target(e->con)) {
		struct sway_container *con = e->con;
		double fx = con->pending.width > 0 ?
			(cx - con->pending.x) / con->pending.width : 0.5;
		double fy = con->pending.height > 0 ?
			(cy - con->pending.y) / con->pending.height : 0.5;
		fx = fmin(1.0, fmax(0.0, fx));
		fy = fmin(1.0, fmax(0.0, fy));
		if (container_restore_maximized_for_move(con)) {
			e->offset_x = fx * con->pending.width;
			e->offset_y = fy * con->pending.height;
			transaction_commit_dirty();
		}
	}
	e->last_x = cx;
	e->last_y = cy;
	drag_present(e, cx - e->offset_x, cy - e->offset_y);
	cursor_set_image(cursor, "grabbing", NULL);
	update_indicator(e, NULL);
}

static void finish_drag_presentation(struct seatop_move_tiling_event *e) {
	e->pending = false;
	e->lifted = false;
	if (e->con) {
		e->con->drag_presentation = false;
		e->con->interactive_transform = false;
	}
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
	if (e->scroll_timer) {
		wl_event_source_timer_update(e->scroll_timer, 0);
	}
	e->scroll_armed = false;
	e->scroll_ws = NULL;
	e->scroll_speed = 0;
	e->scroll_moving = false;
}

static bool scrolling_metrics(struct sway_workspace *ws,
		double *out_total, double *out_max) {
	return sway_layout_scrolling_metrics(ws, out_total, out_max);
}

static void update_scrolling_target(struct seatop_move_tiling_event *e,
		struct sway_workspace *ws, double cx, double cy) {
	bool vertical = ws->layout_state.scrolling_axis ==
		SWAY_SCROLLING_VERTICAL;
	struct wlr_box view = workspace_box(ws);
	double primary_origin = vertical ? ws->y : ws->x;
	double primary_extent = vertical ? ws->height : ws->width;
	double primary = vertical ? cy : cx;
	double cross = vertical ? cx : cy;
	double gap = ws->gaps_inner > 0 ? ws->gaps_inner : 0;
	double total = 0, max_offset = 0;
	scrolling_metrics(ws, &total, &max_offset);
	double scroll = ws->layout_state.scrolling_offset;
	if (!isfinite(scroll) || scroll < 0) {
		scroll = 0;
	}
	if (scroll > max_offset) {
		scroll = max_offset;
	}

	int count = ws->tiling->length;
	struct sway_container *source_tile = top_tiling_tile(e->con);

	if (count == 0) {
		clear_target(e);
		return;
	}

	// A bounded band at the viewport's primary edges gives stable start/end
	// column targets while the strip overflows.
	if (max_offset > 1.0) {
		if (primary <= primary_origin + SCROLL_EDGE_DROP_WIDTH &&
				primary >= primary_origin - SCROLL_EDGE_DROP_WIDTH) {
			struct wlr_box hint = vertical ?
				(struct wlr_box){view.x, (int)primary_origin,
					view.width, COLUMN_HINT_WIDTH} :
				(struct wlr_box){(int)primary_origin, view.y,
					COLUMN_HINT_WIDTH, view.height};
			hint = clamp_box_to_bounds(hint, &view);
			e->target_column = 0;
			e->target_is_gap = true;
			set_target(e, ws, &ws->node,
				vertical ? WLR_EDGE_TOP : WLR_EDGE_LEFT, &hint);
			return;
		}
		double end = primary_origin + primary_extent;
		if (primary >= end - SCROLL_EDGE_DROP_WIDTH &&
				primary <= end + SCROLL_EDGE_DROP_WIDTH) {
			struct wlr_box hint = vertical ?
				(struct wlr_box){view.x, (int)end - COLUMN_HINT_WIDTH,
					view.width, COLUMN_HINT_WIDTH} :
				(struct wlr_box){(int)end - COLUMN_HINT_WIDTH, view.y,
					COLUMN_HINT_WIDTH, view.height};
			hint = clamp_box_to_bounds(hint, &view);
			e->target_column = count;
			e->target_is_gap = true;
			set_target(e, ws, &ws->node,
				vertical ? WLR_EDGE_BOTTOM : WLR_EDGE_RIGHT, &hint);
			return;
		}
	}

	for (int i = 0; i < count; ++i) {
		struct sway_container *column = ws->tiling->items[i];
		if (column == source_tile && column == e->con) {
			continue;
		}
		struct wlr_box cbox = {
			.x = (int)lround(column->pending.x),
			.y = (int)lround(column->pending.y),
			.width = (int)lround(column->pending.width),
			.height = (int)lround(column->pending.height),
		};
		if (cbox.width <= 0 || cbox.height <= 0) {
			continue;
		}
		double cstart = vertical ? cbox.y : cbox.x;
		double cextent = vertical ? cbox.height : cbox.width;
		if (cextent <= 0) {
			continue;
		}
		if (primary < cstart + cextent * 0.2 ||
				primary > cstart + cextent * 0.8) {
			continue;
		}

		int row_count = column->view ? 1 :
			(column->pending.children ? column->pending.children->length : 0);
		if (row_count <= 0) {
			row_count = 1;
		}
		int best_row = 0;
		double best_dist = fabs(cross - (vertical ? cbox.x : cbox.y));
		for (int row = 1; row <= row_count; ++row) {
			double coord;
			if (column->view) {
				coord = vertical ?
					(row <= 0 ? cbox.x : cbox.x + cbox.width) :
					(row <= 0 ? cbox.y : cbox.y + cbox.height);
			} else if (row >= row_count) {
				coord = vertical ? cbox.x + cbox.width :
					cbox.y + cbox.height;
			} else {
				struct sway_container *r =
					column->pending.children->items[row];
				coord = (vertical ? r->pending.x : r->pending.y) -
					gap / 2.0;
			}
			double dist = fabs(cross - coord);
			if (dist < best_dist) {
				best_dist = dist;
				best_row = row;
			}
		}

		struct sway_container *target_row = NULL;
		enum wlr_edges edge;
		uint32_t cross_start = vertical ? WLR_EDGE_LEFT : WLR_EDGE_TOP;
		uint32_t cross_end = vertical ? WLR_EDGE_RIGHT : WLR_EDGE_BOTTOM;
		if (best_row == 0) {
			target_row = column->view ? column :
				column->pending.children->items[0];
			edge = cross_start;
		} else if (best_row >= row_count) {
			target_row = column->view ? column :
				column->pending.children->items[row_count - 1];
			edge = cross_end;
		} else {
			target_row = column->pending.children->items[best_row];
			edge = cross_start;
		}

		double cross_start_col = vertical ? cbox.x : cbox.y;
		double cross_extent_col = vertical ? cbox.width : cbox.height;
		double hint_cross = cross_start_col;
		double hint_cross_extent = ROW_HINT_EDGE_HEIGHT;
		if (best_row == 0) {
			hint_cross = cross_start_col;
			hint_cross_extent = fmin(ROW_HINT_EDGE_HEIGHT,
				cross_extent_col);
		} else if (best_row >= row_count) {
			hint_cross_extent = fmin(ROW_HINT_EDGE_HEIGHT,
				cross_extent_col);
			hint_cross = cross_start_col + cross_extent_col -
				hint_cross_extent;
		} else {
			double boundary;
			if (vertical) {
				struct sway_container *r =
					column->pending.children->items[best_row];
				boundary = r->pending.x - gap / 2.0;
			} else {
				struct sway_container *r =
					column->pending.children->items[best_row];
				boundary = r->pending.y - gap / 2.0;
			}
			hint_cross_extent = fmin(ROW_HINT_MID_HEIGHT,
				cross_extent_col);
			hint_cross = boundary - hint_cross_extent / 2.0;
		}
		struct wlr_box hint;
		if (vertical) {
			hint = (struct wlr_box){
				.x = (int)lround(hint_cross),
				.y = cbox.y,
				.width = (int)lround(hint_cross_extent),
				.height = cbox.height,
			};
		} else {
			hint = (struct wlr_box){
				.x = cbox.x,
				.y = (int)lround(hint_cross),
				.width = cbox.width,
				.height = (int)lround(hint_cross_extent),
			};
		}
		hint = clamp_box_to_bounds(hint, &view);
		e->target_column = i;
		e->target_is_gap = false;
		set_target(e, ws, target_row ? &target_row->node : &column->node,
			edge, &hint);
		return;
	}

	// No column's central band was hit: choose the nearest gap between
	// columns. Gap indices are positions in the current workspace tiling list.
	int best_gap = 0;
	double best_dist = DBL_MAX;
	for (int gap_index = 0; gap_index <= count; ++gap_index) {
		double coord;
		if (gap_index <= 0) {
			struct sway_container *first = ws->tiling->items[0];
			double first_start = vertical ? first->pending.y :
				first->pending.x;
			coord = first_start - gap;
		} else if (gap_index >= count) {
			struct sway_container *last = ws->tiling->items[count - 1];
			double last_end = vertical ?
				last->pending.y + last->pending.height :
				last->pending.x + last->pending.width;
			coord = last_end + gap;
		} else {
			struct sway_container *next = ws->tiling->items[gap_index];
			double next_start = vertical ? next->pending.y :
				next->pending.x;
			coord = next_start - gap / 2.0;
		}
		double dist = fabs(primary - coord);
		if (dist < best_dist) {
			best_dist = dist;
			best_gap = gap_index;
		}
	}

	struct wlr_box hint;
	double hint_primary;
	double hint_extent = fmin((double)COLUMN_HINT_WIDTH,
		vertical ? view.height : view.width);
	if (count == 0) {
		hint_primary = primary_origin;
	} else if (best_gap <= 0) {
		struct sway_container *first = ws->tiling->items[0];
		double first_start = vertical ? first->pending.y : first->pending.x;
		hint_primary = first_start - gap - hint_extent;
	} else if (best_gap >= count) {
		struct sway_container *last = ws->tiling->items[count - 1];
		double last_end = vertical ?
			last->pending.y + last->pending.height :
			last->pending.x + last->pending.width;
		hint_primary = last_end + gap;
	} else {
		struct sway_container *next = ws->tiling->items[best_gap];
		double next_start = vertical ? next->pending.y : next->pending.x;
		hint_primary = next_start - gap / 2.0 - hint_extent / 2.0;
	}
	if (vertical) {
		hint = (struct wlr_box){
			.x = view.x,
			.y = (int)lround(hint_primary),
			.width = view.width,
			.height = (int)lround(hint_extent),
		};
	} else {
		hint = (struct wlr_box){
			.x = (int)lround(hint_primary),
			.y = view.y,
			.width = (int)lround(hint_extent),
			.height = view.height,
		};
	}
	hint = clamp_box_to_bounds(hint, &view);
	enum wlr_edges edge = vertical ?
		(best_gap == 0 ? WLR_EDGE_TOP : WLR_EDGE_BOTTOM) :
		(best_gap == 0 ? WLR_EDGE_LEFT : WLR_EDGE_RIGHT);
	e->target_column = best_gap;
	e->target_is_gap = true;
	set_target(e, ws, &ws->node, edge, &hint);
}

static void update_master_target(struct seatop_move_tiling_event *e,
		struct sway_workspace *ws, double cx, double cy) {
	struct wlr_box ws_box = workspace_box(ws);
	int count = ws->tiling->length;
	if (count <= 0) {
		clear_target(e);
		return;
	}
	int master_count = ws->layout_state.master_count;
	if (master_count < 1) {
		master_count = 1;
	}
	if (master_count > count) {
		master_count = count;
	}
	struct sway_container *source_tile = top_tiling_tile(e->con);
	struct sway_container *source_owned =
		source_tile && source_tile->pending.workspace == ws ?
		source_tile : NULL;

	if (source_owned && source_owned->pending.width > 0 &&
			source_owned->pending.height > 0 &&
			cx >= source_owned->pending.x &&
			cx < source_owned->pending.x + source_owned->pending.width &&
			cy >= source_owned->pending.y &&
			cy < source_owned->pending.y + source_owned->pending.height) {
		clear_target(e);
		return;
	}

	bool source_only = ws == e->source_ws &&
		workspace_num_tiling_views(ws) <= 1;
	if (source_only) {
		clear_target(e);
		return;
	}

	struct sway_container *chosen = NULL;
	for (int i = 0; i < count; ++i) {
		struct sway_container *tile = ws->tiling->items[i];
		if (tile == source_owned) {
			continue;
		}
		if (tile->pending.width <= 0 || tile->pending.height <= 0) {
			continue;
		}
		if (cx >= tile->pending.x &&
				cx < tile->pending.x + tile->pending.width &&
				cy >= tile->pending.y &&
				cy < tile->pending.y + tile->pending.height) {
			chosen = tile;
			break;
		}
	}

	if (!chosen) {
		// An empty stack area accepts the dragged window as a new stack.
		int stack_count = count - master_count;
		double gap = ws->gaps_inner > 0 ? ws->gaps_inner : 0;
		if (stack_count <= 0 && count > 0) {
			double fraction = ws->layout_state.master_fraction;
			if (fraction < 0.1 || fraction > 0.9) {
				fraction = fmin(0.9, fmax(0.1, fraction));
			}
			double usable = fmax(0, ws->width - gap);
			double master_width = round(usable * fraction);
			double stack_width = usable - master_width;
			enum sway_master_position pos =
				ws->layout_state.master_position;
			struct wlr_box stack_box = {0};
			bool in_stack = false;
			if (pos == SWAY_MASTER_LEFT) {
				stack_box = (struct wlr_box){
					.x = (int)(ws->x + master_width + gap),
					.y = (int)ws->y,
					.width = (int)stack_width,
					.height = ws->height,
				};
				in_stack = cx >= ws->x + master_width;
			} else if (pos == SWAY_MASTER_RIGHT) {
				stack_box = (struct wlr_box){
					.x = (int)ws->x,
					.y = (int)ws->y,
					.width = (int)stack_width,
					.height = ws->height,
				};
				in_stack = cx < ws->x + stack_width + gap;
			} else {
				double side = round(stack_width / 2.0);
				if (cx < ws->x + master_width) {
					stack_box = (struct wlr_box){
						.x = (int)ws->x,
						.y = (int)ws->y,
						.width = (int)side,
						.height = ws->height,
					};
					in_stack = true;
				} else {
					stack_box = (struct wlr_box){
						.x = (int)(ws->x + master_width + 2 * gap),
						.y = (int)ws->y,
						.width = (int)side,
						.height = ws->height,
					};
					in_stack = cx > ws->x + master_width + gap;
				}
			}
			if (in_stack && stack_box.width > 0) {
				stack_box = clamp_box_to_bounds(stack_box, &ws_box);
				e->target_is_gap = false;
				set_target(e, ws, &ws->node, WLR_EDGE_BOTTOM,
					&stack_box);
				return;
			}
		}

		// Otherwise pick the nearest top-level tile.
		double best_dist = DBL_MAX;
		for (int i = 0; i < count; ++i) {
			struct sway_container *tile = ws->tiling->items[i];
			if (tile == source_owned) {
				continue;
			}
			double bx = tile->pending.x;
			double by = tile->pending.y;
			double bw = tile->pending.width;
			double bh = tile->pending.height;
			if (bw <= 0 || bh <= 0) {
				continue;
			}
			double dx = 0;
			if (cx < bx) {
				dx = bx - cx;
			} else if (cx > bx + bw) {
				dx = cx - (bx + bw);
			}
			double dy = 0;
			if (cy < by) {
				dy = by - cy;
			} else if (cy > by + bh) {
				dy = cy - (by + bh);
			}
			double dist = dx * dx + dy * dy;
			if (dist < best_dist) {
				best_dist = dist;
				chosen = tile;
			}
		}
		if (!chosen) {
			clear_target(e);
			return;
		}
	}

	bool after = cy > chosen->pending.y + chosen->pending.height / 2.0;
	struct wlr_box hint = {0};
	int count_now = ws->tiling->length;
	int chosen_index = list_find(ws->tiling, chosen);
	enum sway_master_position pos = ws->layout_state.master_position;
	int area_start = 0, area_count = count_now;
	bool in_master = chosen_index >= 0 && chosen_index < master_count;
	int stack_count = count_now - master_count;
	if (in_master) {
		area_start = 0;
		area_count = master_count;
	} else if (pos == SWAY_MASTER_CENTER && stack_count > 0) {
		int left_count = (stack_count + 1) / 2;
		if (chosen_index < master_count + left_count) {
			area_start = master_count;
			area_count = left_count;
		} else {
			area_start = master_count + left_count;
			area_count = stack_count - left_count;
		}
	} else {
		area_start = master_count;
		area_count = stack_count;
	}
	int row = chosen_index - area_start;
	double gap = ws->gaps_inner > 0 ? ws->gaps_inner : 0;
	bool external = after ? (row >= area_count - 1) : (row <= 0);
	double height = fmin(external ? ROW_HINT_EDGE_HEIGHT :
		ROW_HINT_MID_HEIGHT, chosen->pending.height);
	if (height < 1) {
		height = 1;
	}
	double boundary = after ?
		chosen->pending.y + chosen->pending.height + (external ? 0 : gap / 2) :
		chosen->pending.y - (external ? 0 : gap / 2);
	double y = external ?
		(after ? chosen->pending.y + chosen->pending.height - height :
			chosen->pending.y) :
		boundary - height / 2.0;
	hint = (struct wlr_box){
		.x = (int)lround(chosen->pending.x),
		.y = (int)lround(y),
		.width = (int)lround(chosen->pending.width),
		.height = (int)lround(height),
	};
	hint = clamp_box_to_bounds(hint, &ws_box);
	e->target_column = -1;
	e->target_is_gap = false;
	set_target(e, ws, &chosen->node,
		after ? WLR_EDGE_BOTTOM : WLR_EDGE_TOP, &hint);
}

static bool split_titlebar(struct sway_node *node, struct sway_container *avoid,
		struct wlr_cursor *cursor, struct wlr_box *title_box, bool *after) {
	struct sway_node *parent_node = node_get_parent(node);
	struct sway_node *parent = parent_node ? parent_node : NULL;
	int title_height = container_titlebar_height();
	struct wlr_box box;
	int n_children, avoid_index;
	enum sway_container_layout layout =
		parent ? node_get_layout(parent) : L_NONE;
	if (layout == L_TABBED || layout == L_STACKED) {
		node_get_box(parent, &box);
		n_children = node_get_children(parent)->length;
		avoid_index = list_find(node_get_children(parent), avoid);
	} else {
		node_get_box(node, &box);
		n_children = 1;
		avoid_index = -1;
	}
	int region;
	if (layout == L_STACKED && cursor->y < box.y + title_height * n_children) {
		title_box->width = box.width;
		title_box->height = DROP_SPLIT_INDICATOR;
		title_box->x = box.x;
		int len = title_height * n_children;
		region = 2 * n_children * (int)(cursor->y - box.y) / len;
		if (avoid_index >= 0) {
			if (region == 2 * avoid_index - 1 ||
					region == 2 * avoid_index) {
				region--;
			} else if (region == 2 * avoid_index + 1 ||
					region == 2 * avoid_index + 2) {
				region++;
			}
		}
		int child_index = (region + 1) / 2;
		*after = region % 2;
		if (child_index == 0) {
			title_box->y = box.y;
		} else if (child_index == n_children) {
			title_box->y = box.y + len - DROP_SPLIT_INDICATOR;
		} else {
			title_box->y = box.y + child_index * len / n_children -
				DROP_SPLIT_INDICATOR / 2;
		}
		return true;
	} else if (layout != L_STACKED &&
			cursor->y < box.y + title_height) {
		title_box->width = DROP_SPLIT_INDICATOR;
		title_box->height = title_height;
		title_box->y = box.y;
		int len = box.width;
		region = 2 * n_children * (int)(cursor->x - box.x) / len;
		if (avoid_index >= 0) {
			if (region == 2 * avoid_index - 1 ||
					region == 2 * avoid_index) {
				region--;
			} else if (region == 2 * avoid_index + 1 ||
					region == 2 * avoid_index + 2) {
				region++;
			}
		}
		int child_index = (region + 1) / 2;
		*after = region % 2;
		if (child_index == 0) {
			title_box->x = box.x;
		} else if (child_index == n_children) {
			title_box->x = box.x + len - DROP_SPLIT_INDICATOR;
		} else {
			title_box->x = box.x + child_index * len / n_children -
				DROP_SPLIT_INDICATOR / 2;
		}
		return true;
	}
	return false;
}

static bool is_parallel(enum sway_container_layout layout,
		enum wlr_edges edge) {
	bool layout_is_horiz = layout == L_HORIZ || layout == L_TABBED;
	bool edge_is_horiz = edge == WLR_EDGE_LEFT || edge == WLR_EDGE_RIGHT;
	return layout_is_horiz == edge_is_horiz;
}

static void resize_box(struct wlr_box *box, enum wlr_edges edge,
		int thickness) {
	switch (edge) {
	case WLR_EDGE_TOP:
		box->height = thickness;
		break;
	case WLR_EDGE_LEFT:
		box->width = thickness;
		break;
	case WLR_EDGE_RIGHT:
		box->x = box->x + box->width - thickness;
		box->width = thickness;
		break;
	case WLR_EDGE_BOTTOM:
		box->y = box->y + box->height - thickness;
		box->height = thickness;
		break;
	case WLR_EDGE_NONE:
		box->x += thickness;
		box->y += thickness;
		box->width -= thickness * 2;
		box->height -= thickness * 2;
		break;
	default:
		break;
	}
}

static void update_layout_target(struct seatop_move_tiling_event *e,
		struct sway_workspace *ws, struct sway_node *node,
		struct wlr_surface *surface, double cx, double cy) {
	struct wlr_box ws_box = workspace_box(ws);
	if (node->type == N_WORKSPACE) {
		if (ws == e->source_ws && workspace_num_tiling_views(ws) <= 1) {
			clear_target(e);
			return;
		}
		e->target_column = -1;
		e->target_is_gap = false;
		set_target(e, ws, node, WLR_EDGE_NONE, &ws_box);
		return;
	}
	struct sway_container *tc = node->sway_container;
	if (container_is_floating_or_child(tc) ||
			container_is_scratchpad_hidden_or_child(tc)) {
		if (ws == e->source_ws && workspace_num_tiling_views(ws) <= 1) {
			clear_target(e);
			return;
		}
		e->target_column = -1;
		e->target_is_gap = false;
		set_target(e, ws, &ws->node, WLR_EDGE_NONE, &ws_box);
		return;
	}
	if (tc == e->con || container_has_ancestor(tc, e->con) ||
			container_has_ancestor(e->con, tc) ||
			tc->pending.workspace != ws) {
		clear_target(e);
		return;
	}
	if (ws == e->source_ws && workspace_num_tiling_views(ws) <= 1) {
		clear_target(e);
		return;
	}

	e->target_column = -1;
	e->target_is_gap = false;
	if (ws->layout_state.mode == SWAY_LAYOUT_DWINDLE) {
		struct wlr_box box = {
			.x = (int)lround(tc->pending.x),
			.y = (int)lround(tc->pending.y),
			.width = (int)lround(tc->pending.width),
			.height = (int)lround(tc->pending.height),
		};
		if (box.width <= 0 || box.height <= 0) {
			clear_target(e);
			return;
		}
		double fx = (cx - box.x) / (double)box.width;
		double fy = (cy - box.y) / (double)box.height;
		double minx = fmin(fx, 1.0 - fx);
		double miny = fmin(fy, 1.0 - fy);
		struct wlr_box hint = box;
		enum wlr_edges edge;
		if (minx <= miny) {
			if (fx <= 0.5) {
				edge = WLR_EDGE_LEFT;
				hint.width = box.width / 2;
			} else {
				edge = WLR_EDGE_RIGHT;
				hint.x = box.x + box.width / 2;
				hint.width = box.width - box.width / 2;
			}
		} else if (fy <= 0.5) {
			edge = WLR_EDGE_TOP;
			hint.height = box.height / 2;
		} else {
			edge = WLR_EDGE_BOTTOM;
			hint.y = box.y + box.height / 2;
			hint.height = box.height - box.height / 2;
		}
		set_target(e, ws, &tc->node, edge, &hint);
		return;
	}

	// Classic and other split layouts use titlebar and edge drop zones.
	struct wlr_box drop_box = {
		.x = (int)lround(tc->pending.content_x),
		.y = (int)lround(tc->pending.content_y),
		.width = (int)lround(tc->pending.content_width),
		.height = (int)lround(tc->pending.content_height),
	};
	if (!surface && split_titlebar(&tc->node, e->con, e->seat->cursor->cursor,
			&drop_box, &e->insert_after_target)) {
		e->target_node = &tc->node;
		e->target_ws = ws;
		e->target_edge = WLR_EDGE_NONE;
		e->split_target = true;
		update_indicator(e, &drop_box);
		return;
	}

	struct sway_container *walker = tc;
	int thresh_top = tc->pending.content_y + DROP_LAYOUT_BORDER;
	int thresh_bottom = tc->pending.content_y +
		tc->pending.content_height - DROP_LAYOUT_BORDER;
	int thresh_left = tc->pending.content_x + DROP_LAYOUT_BORDER;
	int thresh_right = tc->pending.content_x +
		tc->pending.content_width - DROP_LAYOUT_BORDER;
	while (walker) {
		enum wlr_edges edge = WLR_EDGE_NONE;
		enum sway_container_layout layout = container_parent_layout(walker);
		struct sway_node *parent_node = node_get_parent(&walker->node);
		struct wlr_box box = {0};
		if (parent_node) {
			node_get_box(parent_node, &box);
		}
		if (layout == L_HORIZ || layout == L_TABBED) {
			if (cy < thresh_top) {
				edge = WLR_EDGE_TOP;
				if (thresh_top < box.y) thresh_top = box.y;
				box.height = thresh_top - box.y;
			} else if (cy > thresh_bottom) {
				edge = WLR_EDGE_BOTTOM;
				if (thresh_bottom > box.y + box.height) {
					thresh_bottom = box.y + box.height;
				}
				box.height = box.y + box.height - thresh_bottom;
				box.y = thresh_bottom;
			}
		} else if (layout == L_VERT || layout == L_STACKED) {
			if (cx < thresh_left) {
				edge = WLR_EDGE_LEFT;
				if (thresh_left < box.x) thresh_left = box.x;
				box.width = thresh_left - box.x;
			} else if (cx > thresh_right) {
				edge = WLR_EDGE_RIGHT;
				if (thresh_right > box.x + box.width) {
					thresh_right = box.x + box.width;
				}
				box.width = box.x + box.width - thresh_right;
				box.x = thresh_right;
			}
		}
		if (edge) {
			struct sway_node *target = node_get_parent(&walker->node);
			if (target && (target == &e->con->node ||
					node_has_ancestor(target, &e->con->node))) {
				target = node_get_parent(&e->con->node);
			}
			if (target) {
				e->target_node = target;
				e->target_ws = ws;
				e->target_edge = edge;
				update_indicator(e, &box);
			} else {
				clear_target(e);
			}
			return;
		}
		walker = walker->pending.parent;
	}

	if (!tc->view || !tc->view->surface) {
		clear_target(e);
		return;
	}
	size_t thickness = fmin(tc->pending.content_width,
		tc->pending.content_height) * 0.3;
	size_t closest_dist = SIZE_MAX;
	size_t dist;
	enum wlr_edges edge = WLR_EDGE_NONE;
	if ((dist = llabs((long)(cy - tc->pending.y))) < closest_dist) {
		closest_dist = dist;
		edge = WLR_EDGE_TOP;
	}
	if ((dist = llabs((long)(cx - tc->pending.x))) < closest_dist) {
		closest_dist = dist;
		edge = WLR_EDGE_LEFT;
	}
	if ((dist = llabs((long)(tc->pending.x + tc->pending.width - cx))) <
			closest_dist) {
		closest_dist = dist;
		edge = WLR_EDGE_RIGHT;
	}
	if ((dist = llabs((long)(tc->pending.y + tc->pending.height - cy))) <
			closest_dist) {
		closest_dist = dist;
		edge = WLR_EDGE_BOTTOM;
	}
	if (closest_dist > thickness) {
		edge = WLR_EDGE_NONE;
	}
	drop_box = (struct wlr_box){
		.x = (int)lround(tc->pending.x),
		.y = (int)lround(tc->pending.y),
		.width = (int)lround(tc->pending.width),
		.height = (int)lround(tc->pending.height),
	};
	resize_box(&drop_box, edge, thickness > 0 ? (int)thickness : 1);
	e->target_column = -1;
	e->target_is_gap = false;
	set_target(e, ws, &tc->node, edge, &drop_box);
}

static void update_drop_target(struct seatop_move_tiling_event *e) {
	if (!e->con || !e->lifted) {
		return;
	}
	double cx = e->seat->cursor->cursor->x;
	double cy = e->seat->cursor->cursor->y;
	struct sway_workspace *ws = workspace_at_pointer(cx, cy, NULL);
	if (!ws) {
		clear_target(e);
		return;
	}
	struct wlr_surface *surface = NULL;
	double sx, sy;
	struct sway_node *node = node_at_coords_ignoring(e->seat, e->con,
		cx, cy, &surface, &sx, &sy);
	if (!node) {
		clear_target(e);
		return;
	}
	if (node->type == N_CONTAINER) {
		struct sway_container *tc = node->sway_container;
		if (container_is_floating_or_child(tc) ||
				container_is_scratchpad_hidden_or_child(tc)) {
			clear_target(e);
			return;
		}
	}
	if (ws->layout_state.mode == SWAY_LAYOUT_MASTER) {
		update_master_target(e, ws, cx, cy);
	} else if (ws->layout_state.mode == SWAY_LAYOUT_SCROLLING) {
		update_scrolling_target(e, ws, cx, cy);
	} else {
		update_layout_target(e, ws, node, surface, cx, cy);
	}
}

static void edge_scroll_cancel(struct seatop_move_tiling_event *e) {
	if (e->scroll_timer && e->scroll_armed) {
		wl_event_source_timer_update(e->scroll_timer, 0);
	}
	e->scroll_armed = false;
	e->scroll_ws = NULL;
	e->scroll_speed = 0;
	e->scroll_moving = false;
}

static int handle_scrolling_edge_scroll(void *data);

static void update_edge_scroll(struct seatop_move_tiling_event *e) {
	if (!e->lifted || !e->con || e->con->drag_presentation == false) {
		edge_scroll_cancel(e);
		return;
	}
	double cx = e->seat->cursor->cursor->x;
	double cy = e->seat->cursor->cursor->y;
	struct sway_workspace *ws = workspace_at_pointer(cx, cy, NULL);
	if (!ws || ws->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		edge_scroll_cancel(e);
		return;
	}
	bool vertical = ws->layout_state.scrolling_axis ==
		SWAY_SCROLLING_VERTICAL;
	struct wlr_box area = {0};
	workspace_get_box(ws, &area);
	double origin = vertical ? area.y : area.x;
	double extent = vertical ? area.height : area.width;
	double pos = vertical ? cy : cx;
	if (extent <= 0) {
		edge_scroll_cancel(e);
		return;
	}
	double trigger = fmin(SCROLL_EDGE_TRIGGER, extent / 2.0);
	if (trigger <= 0) {
		edge_scroll_cancel(e);
		return;
	}
	double speed = 0;
	if (pos < origin + trigger) {
		speed = -SCROLL_EDGE_MAX_SPEED *
			fmin(1.0, fmax(0.0, (origin + trigger - pos) / trigger));
	} else if (pos > origin + extent - trigger) {
		speed = SCROLL_EDGE_MAX_SPEED *
			fmin(1.0, fmax(0.0,
				(pos - (origin + extent - trigger)) / trigger));
	}
	if (speed == 0) {
		edge_scroll_cancel(e);
		return;
	}
	double max_offset = 0;
	if (!scrolling_metrics(ws, NULL, &max_offset) || max_offset <= 0) {
		edge_scroll_cancel(e);
		return;
	}
	double offset = ws->layout_state.scrolling_offset;
	if (!isfinite(offset) || offset < 0) {
		offset = 0;
	}
	if ((speed < 0 && offset <= 0) ||
			(speed > 0 && offset >= max_offset)) {
		edge_scroll_cancel(e);
		return;
	}
	bool changed = e->scroll_ws != ws ||
		(e->scroll_speed < 0) != (speed < 0);
	if (changed) {
		e->scroll_since = monotonic_msec();
		e->scroll_moving = false;
	}
	e->scroll_ws = ws;
	e->scroll_speed = speed;
	if (e->scroll_armed) {
		return;
	}
	if (!e->scroll_timer) {
		e->scroll_timer = wl_event_loop_add_timer(server.wl_event_loop,
			handle_scrolling_edge_scroll, e);
		if (!e->scroll_timer) {
			return;
		}
	}
	e->scroll_armed = true;
	wl_event_source_timer_update(e->scroll_timer, SCROLL_EDGE_DELAY_MS);
}

static int handle_scrolling_edge_scroll(void *data) {
	struct seatop_move_tiling_event *e = data;
	if (!e->seat || !e->seat->cursor || !e->con || !e->lifted) {
		edge_scroll_cancel(e);
		return 0;
	}
	update_edge_scroll(e);
	if (!e->scroll_armed || !e->scroll_ws) {
		return 0;
	}
	uint32_t now = monotonic_msec();
	uint32_t age = now - e->scroll_since;
	uint32_t elapsed = 0;
	if (!e->scroll_moving && age < SCROLL_EDGE_DELAY_MS) {
		wl_event_source_timer_update(e->scroll_timer,
			SCROLL_EDGE_DELAY_MS - age);
		return 0;
	}
	if (e->scroll_moving) {
		elapsed = age;
	} else {
		elapsed = age - SCROLL_EDGE_DELAY_MS;
	}
	if (elapsed > SCROLL_EDGE_MAX_ELAPSED_MS) {
		elapsed = SCROLL_EDGE_MAX_ELAPSED_MS;
	}
	e->scroll_moving = true;
	e->scroll_since = now;
	if (elapsed == 0) {
		wl_event_source_timer_update(e->scroll_timer,
			SCROLL_EDGE_TICK_MS);
		return 0;
	}

	struct sway_workspace *ws = e->scroll_ws;
	double max_offset = 0;
	if (!scrolling_metrics(ws, NULL, &max_offset) || max_offset <= 0) {
		edge_scroll_cancel(e);
		return 0;
	}
	double old_offset = ws->layout_state.scrolling_offset;
	if (!isfinite(old_offset) || old_offset < 0) {
		old_offset = 0;
	}
	if (old_offset > max_offset) {
		old_offset = max_offset;
	}
	double next = old_offset + e->scroll_speed *
		(double)elapsed / 1000.0;
	next = fmin(max_offset, fmax(0.0, next));
	if (fabs(next - old_offset) < 1e-6) {
		edge_scroll_cancel(e);
		return 0;
	}
	if (sway_layout_scrolling_scroll(ws, next - old_offset)) {
		transaction_commit_dirty();
	}
	update_drop_target(e);
	if (e->scroll_armed && e->scroll_ws) {
		wl_event_source_timer_update(e->scroll_timer, SCROLL_EDGE_TICK_MS);
	}
	return 0;
}

static void handle_pointer_motion_common(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	struct sway_cursor *cursor = seat->cursor;
	double cx = cursor->cursor->x;
	double cy = cursor->cursor->y;

	if (e->pending) {
		double dx = cx - e->ref_lx;
		double dy = cy - e->ref_ly;
		if (dx * dx + dy * dy < e->threshold * e->threshold) {
			return;
		}
		if (e->titlebar && e->source_ws &&
				e->source_ws->layout_state.mode == SWAY_LAYOUT_SCROLLING &&
				e->source_ws->layout_state.scrolling_title_bar_pan) {
			bool vertical = e->source_ws->layout_state.scrolling_axis ==
				SWAY_SCROLLING_VERTICAL;
			double primary = vertical ? dy : dx;
			double cross = vertical ? dx : dy;
			if (fabs(primary) > fabs(cross)) {
				struct sway_workspace *ws = e->source_ws;
				double travel = primary;
				seatop_begin_scroll_pan_travel(seat, ws, travel);
				return;
			}
		}
		lift_move(e);
	}
	if (e->lifted) {
		e->last_x = cx;
		e->last_y = cy;
		drag_present(e, cx - e->offset_x, cy - e->offset_y);
		update_drop_target(e);
		update_edge_scroll(e);
	}
}

static void handle_pointer_motion(struct sway_seat *seat,
		uint32_t time_msec) {
	handle_pointer_motion_common(seat);
}

static void finalize_move_drop(struct sway_seat *seat);

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	if (seat->cursor->pressed_button_count == 0) {
		struct seatop_move_tiling_event *e = seat->seatop_data;
		if (e->lifted) {
			finalize_move_drop(seat);
		} else {
			seatop_begin_default(seat);
		}
	}
}

static void handle_tablet_tool_tip(struct sway_seat *seat,
		struct sway_tablet_tool *tool, uint32_t time_msec,
		enum wlr_tablet_tool_tip_state state) {
	if (state == WLR_TABLET_TOOL_TIP_UP) {
		struct seatop_move_tiling_event *e = seat->seatop_data;
		if (e->lifted) {
			finalize_move_drop(seat);
		} else {
			seatop_begin_default(seat);
		}
	}
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e->target_node == &con->node) {
		e->target_node = NULL;
		hide_indicator(e);
	}
	if (e->con == con) {
		con->drag_presentation = false;
		con->interactive_transform = false;
		e->con = NULL;
		e->lifted = false;
		e->pending = false;
		edge_scroll_cancel(e);
		seatop_begin_default(seat);
	}
}

static void handle_rebase(struct sway_seat *seat, uint32_t time_msec) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e->lifted) {
		handle_pointer_motion_common(seat);
	}
}

static void handle_end(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e->scroll_timer) {
		wl_event_source_remove(e->scroll_timer);
		e->scroll_timer = NULL;
	}
	if (e->indicator_rect) {
		blacksway_scene_node_destroy(&e->indicator_rect->node);
		e->indicator_rect = NULL;
	}
	if (e->animation_held) {
		sway_animation_end_interactive();
		e->animation_held = false;
	}
	if (e->con && e->con->drag_presentation) {
		e->con->drag_presentation = false;
		e->con->interactive_transform = false;
	}
}

static void finalize_move_drop(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	struct sway_container *con = e->con;
	if (!con) {
		seatop_begin_default(seat);
		return;
	}
	struct sway_container *target = e->target_node &&
		e->target_node->type == N_CONTAINER ?
		e->target_node->sway_container : NULL;
	struct sway_workspace *new_ws = e->target_ws;
	enum wlr_edges edge = e->target_edge;
	int gap_index = e->target_column;
	bool target_is_gap = e->target_is_gap;
	bool split_target = e->split_target;
	bool insert_after = e->insert_after_target;
	struct sway_node *target_node = e->target_node;

	struct sway_workspace *old_ws = con->pending.workspace;
	finish_drag_presentation(e);
	e->drag_finished = true;

	if (!target_node || !new_ws) {
		if (old_ws) {
			arrange_workspace(old_ws);
		}
		transaction_commit_dirty();
		seatop_begin_default(seat);
		return;
	}

	if (new_ws->layout_state.mode == SWAY_LAYOUT_MASTER) {
		bool after = edge == WLR_EDGE_BOTTOM;
		bool moved = false;
		if (old_ws != new_ws) {
			struct sway_container *old_parent = con->pending.parent;
			if (con->pending.workspace) {
				container_detach(con);
			}
			if (old_parent) {
				container_reap_empty(old_parent);
			}
			moved = sway_layout_master_drop(new_ws, con, target, after);
		} else {
			moved = sway_layout_master_drop(new_ws, con, target, after);
		}
		if (old_ws) {
			arrange_workspace(old_ws);
		}
		if (new_ws != old_ws) {
			arrange_workspace(new_ws);
		}
		if (moved) {
			ipc_event_window(con, "move");
		}
		transaction_commit_dirty();
		seatop_begin_default(seat);
		return;
	}

	if (new_ws->layout_state.mode == SWAY_LAYOUT_SCROLLING) {
		bool moved = false;
		if (old_ws != new_ws) {
			struct sway_container *old_parent = con->pending.parent;
			if (con->pending.workspace) {
				container_detach(con);
			}
			if (old_parent) {
				container_reap_empty(old_parent);
			}
			moved = sway_layout_scrolling_drop(new_ws, con, target,
				edge, gap_index, target_is_gap);
		} else {
			moved = sway_layout_scrolling_drop(new_ws, con, target,
				edge, gap_index, target_is_gap);
		}
		if (old_ws) {
			arrange_workspace(old_ws);
		}
		if (new_ws != old_ws) {
			arrange_workspace(new_ws);
		}
		if (moved) {
			ipc_event_window(con, "move");
		}
		transaction_commit_dirty();
		seatop_begin_default(seat);
		return;
	}

	struct sway_container *old_parent = con->pending.parent;
	bool swap = edge == WLR_EDGE_NONE && target_node->type == N_CONTAINER &&
		!split_target && target_node != &new_ws->node;

	if (!swap) {
		container_detach(con);
	}

	if (target_node->type == N_WORKSPACE && edge == WLR_EDGE_NONE) {
		workspace_add_tiling(new_ws, con);
	} else if (split_target && target) {
		enum sway_container_layout layout = container_parent_layout(target);
		if (layout != L_TABBED && layout != L_STACKED) {
			container_split(target, L_TABBED);
		}
		container_add_sibling(target, con, insert_after);
		ipc_event_window(con, "move");
	} else if (target_node->type == N_CONTAINER && target) {
		if (swap) {
			container_swap(target, con);
		} else {
			enum sway_container_layout layout = container_parent_layout(target);
			if (edge && !is_parallel(layout, edge)) {
				enum sway_container_layout new_layout =
					edge == WLR_EDGE_TOP || edge == WLR_EDGE_BOTTOM ?
					L_VERT : L_HORIZ;
				container_split(target, new_layout);
			}
			container_add_sibling(target, con,
				edge != WLR_EDGE_TOP && edge != WLR_EDGE_LEFT);
			ipc_event_window(con, "move");
		}
	} else {
		enum sway_container_layout new_layout =
			edge == WLR_EDGE_TOP || edge == WLR_EDGE_BOTTOM ?
			L_VERT : L_HORIZ;
		workspace_split(new_ws, new_layout);
		bool after = edge != WLR_EDGE_TOP && edge != WLR_EDGE_LEFT;
		workspace_insert_tiling(new_ws, con,
			after ? new_ws->tiling->length : 0);
	}

	if (old_parent) {
		container_reap_empty(old_parent);
	}

	if (new_ws->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		con->scrolling_extent = 0;
	}

	list_t *siblings = container_get_siblings(con);
	if (siblings && siblings->length > 1) {
		int index = list_find(siblings, con);
		struct sway_container *sibling = index == 0 ?
			siblings->items[1] : siblings->items[index - 1];
		con->pending.width = sibling->pending.width;
		con->pending.height = sibling->pending.height;
		con->width_fraction = sibling->width_fraction;
		con->height_fraction = sibling->height_fraction;
	}

	if (old_ws) {
		arrange_workspace(old_ws);
	}
	if (new_ws != old_ws) {
		arrange_workspace(new_ws);
	}
	transaction_commit_dirty();
	seatop_begin_default(seat);
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_rebase,
	.tablet_tool_tip = handle_tablet_tool_tip,
	.unref = handle_unref,
	.end = handle_end,
};

static void begin_move_tiling(struct sway_seat *seat,
		struct sway_container *con, bool titlebar, bool defer) {
	seatop_end(seat);

	struct seatop_move_tiling_event *e =
		calloc(1, sizeof(struct seatop_move_tiling_event));
	if (!e) {
		return;
	}

	const float *indicator = config->border_colors.focused.indicator;
	float color[4] = {
		indicator[0] * .5,
		indicator[1] * .5,
		indicator[2] * .5,
		indicator[3] * .5,
	};
	e->indicator_rect = blacksway_scene_rect_create(seat->scene_tree, 0, 0,
		color);
	if (!e->indicator_rect) {
		free(e);
		return;
	}
	blacksway_scene_rect_set_corner_radius(e->indicator_rect, 4);
	hide_indicator(e);

	e->con = con;
	e->seat = seat;
	e->source_ws = con->pending.workspace;
	e->target_column = -1;
	e->ref_lx = seat->cursor->cursor->x;
	e->ref_ly = seat->cursor->cursor->y;
	e->offset_x = e->ref_lx - con->pending.x;
	e->offset_y = e->ref_ly - con->pending.y;
	e->last_x = e->ref_lx;
	e->last_y = e->ref_ly;
	e->titlebar = titlebar;

	struct wlr_output *wlr_output = wlr_output_layout_output_at(
		root->output_layout, e->ref_lx, e->ref_ly);
	double scale = wlr_output ? wlr_output->scale : 1.0;
	double threshold = config->tiling_drag_threshold * scale;
	if (threshold < 0) {
		threshold = 0;
	}
	e->threshold = threshold;
	bool pan_enabled = titlebar && e->source_ws &&
		e->source_ws->layout_state.mode == SWAY_LAYOUT_SCROLLING &&
		e->source_ws->layout_state.scrolling_title_bar_pan;
	e->pending = defer && (threshold > 0 || pan_enabled);

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;

	if (!e->pending) {
		lift_move(e);
	}
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
}

void seatop_begin_move_tiling_threshold(struct sway_seat *seat,
		struct sway_container *con, bool titlebar) {
	begin_move_tiling(seat, con, titlebar, true);
}

void seatop_begin_move_tiling(struct sway_seat *seat,
		struct sway_container *con) {
	begin_move_tiling(seat, con, false, false);
}
