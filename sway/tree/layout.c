#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wlr/util/box.h>
#include <wlr/util/edges.h>
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"
#include "sway/input/cursor.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include <wlr/types/wlr_cursor.h>
#include "log.h"

static void apply_horiz_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}

	// Count the number of new windows we are resizing, and how much space
	// is currently occupied
	int new_children = 0;
	double current_width_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		current_width_fraction += child->width_fraction;
		if (child->width_fraction <= 0) {
			new_children += 1;
		}
	}

	// Calculate each width fraction
	double total_width_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child->width_fraction <= 0) {
			if (current_width_fraction <= 0) {
				child->width_fraction = 1.0;
			} else if (children->length > new_children) {
				child->width_fraction = current_width_fraction /
					(children->length - new_children);
			} else {
				child->width_fraction = current_width_fraction;
			}
		}
		total_width_fraction += child->width_fraction;
	}
	// Normalize width fractions so the sum is 1.0
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->width_fraction /= total_width_fraction;
	}

	// Calculate gap size
	double inner_gap = 0;
	struct sway_container *child = children->items[0];
	struct sway_workspace *ws = child->pending.workspace;
	if (ws) {
		inner_gap = ws->gaps_inner;
	}
	// Descendants of tabbed/stacked containers don't have gaps
	struct sway_container *temp = child;
	while (temp) {
		enum sway_container_layout layout = container_parent_layout(temp);
		if (layout == L_TABBED || layout == L_STACKED) {
			inner_gap = 0;
		}
		temp = temp->pending.parent;
	}
	double total_gap = fmin(inner_gap * (children->length - 1),
		fmax(0, parent->width - MIN_SANE_W * children->length));
	double child_total_width = parent->width - total_gap;
	inner_gap = floor(total_gap / (children->length - 1));

	// Resize windows
	sway_log(SWAY_DEBUG, "Arranging %p horizontally", parent);
	double child_x = parent->x;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->child_total_width = child_total_width;
		child->pending.x = child_x;
		child->pending.y = parent->y;
		child->pending.width = round(child->width_fraction * child_total_width);
		child->pending.height = parent->height;

		// Make last child use remaining width of parent
		if (i == children->length - 1) {
			child->pending.width = parent->x + parent->width - child->pending.x;
		}

		// Arbitrary lower bound for window size
		if (child->pending.width < 10 || child->pending.height < 10) {
			child->pending.width = 0;
			child->pending.height = 0;
		}
		child_x += child->pending.width + inner_gap;
	}
}

static void apply_vert_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}

	// Count the number of new windows we are resizing, and how much space
	// is currently occupied
	int new_children = 0;
	double current_height_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		current_height_fraction += child->height_fraction;
		if (child->height_fraction <= 0) {
			new_children += 1;
		}
	}

	// Calculate each height fraction
	double total_height_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child->height_fraction <= 0) {
			if (current_height_fraction <= 0) {
				child->height_fraction = 1.0;
			} else if (children->length > new_children) {
				child->height_fraction = current_height_fraction /
					(children->length - new_children);
			} else {
				child->height_fraction = current_height_fraction;
			}
		}
		total_height_fraction += child->height_fraction;
	}
	// Normalize height fractions so the sum is 1.0
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->height_fraction /= total_height_fraction;
	}

	// Calculate gap size
	double inner_gap = 0;
	struct sway_container *child = children->items[0];
	struct sway_workspace *ws = child->pending.workspace;
	if (ws) {
		inner_gap = ws->gaps_inner;
	}
	// Descendants of tabbed/stacked containers don't have gaps
	struct sway_container *temp = child;
	while (temp) {
		enum sway_container_layout layout = container_parent_layout(temp);
		if (layout == L_TABBED || layout == L_STACKED) {
			inner_gap = 0;
		}
		temp = temp->pending.parent;
	}
	double total_gap = fmin(inner_gap * (children->length - 1),
		fmax(0, parent->height - MIN_SANE_H * children->length));
	double child_total_height = parent->height - total_gap;
	inner_gap = floor(total_gap / (children->length - 1));

	// Resize windows
	sway_log(SWAY_DEBUG, "Arranging %p vertically", parent);
	double child_y = parent->y;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->child_total_height = child_total_height;
		child->pending.x = parent->x;
		child->pending.y = child_y;
		child->pending.width = parent->width;
		child->pending.height = round(child->height_fraction * child_total_height);

		// Make last child use remaining height of parent
		if (i == children->length - 1) {
			child->pending.height = parent->y + parent->height - child->pending.y;
		}

		// Arbitrary lower bound for window size
		if (child->pending.width < 10 || child->pending.height < 10) {
			child->pending.width = 0;
			child->pending.height = 0;
		}
		child_y += child->pending.height + inner_gap;
	}
}

static void apply_tabbed_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		int parent_offset = child->view ? 0 : container_titlebar_height();
		child->pending.x = parent->x;
		child->pending.y = parent->y + parent_offset;
		child->pending.width = parent->width;
		child->pending.height = parent->height - parent_offset;
	}
}

static void apply_stacked_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		int parent_offset = child->view ?  0 :
			container_titlebar_height() * children->length;
		child->pending.x = parent->x;
		child->pending.y = parent->y + parent_offset;
		child->pending.width = parent->width;
		child->pending.height = parent->height - parent_offset;
	}
}

void sway_layout_apply_classic(list_t *children,
		enum sway_container_layout layout, struct wlr_box *parent) {
	switch (layout) {
	case L_HORIZ:
		apply_horiz_layout(children, parent);
		break;
	case L_VERT:
		apply_vert_layout(children, parent);
		break;
	case L_TABBED:
		apply_tabbed_layout(children, parent);
		break;
	case L_STACKED:
		apply_stacked_layout(children, parent);
		break;
	case L_NONE:
		apply_horiz_layout(children, parent);
		break;
	}
}

static int master_clamped_count(const struct sway_workspace *workspace) {
	int count = workspace->tiling->length;
	int master_count = workspace->layout_state.master_count;
	if (master_count < 1) {
		master_count = 1;
	}
	if (master_count > count) {
		master_count = count;
	}
	return master_count;
}

static void apply_vertical_range(list_t *children, int start, int count,
		struct wlr_box *parent, double inner_gap) {
	if (count <= 0) {
		return;
	}
	int new_children = 0;
	double current_height_fraction = 0;
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = children->items[i];
		current_height_fraction += child->height_fraction;
		if (child->height_fraction <= 0) {
			new_children += 1;
		}
	}
	double total_height_fraction = 0;
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = children->items[i];
		if (child->height_fraction <= 0) {
			if (current_height_fraction <= 0) {
				child->height_fraction = 1.0;
			} else if (count > new_children) {
				child->height_fraction = current_height_fraction /
					(count - new_children);
			} else {
				child->height_fraction = current_height_fraction;
			}
		}
		total_height_fraction += child->height_fraction;
	}
	if (total_height_fraction <= 0) {
		for (int i = start; i < start + count; ++i) {
			struct sway_container *child = children->items[i];
			child->height_fraction = 1.0;
		}
		total_height_fraction = count;
	}
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = children->items[i];
		child->height_fraction /= total_height_fraction;
	}

	double total_gap = fmin(inner_gap * (count - 1),
		fmax(0, parent->height - MIN_SANE_H * count));
	double child_total_height = parent->height - total_gap;
	double gap = count > 1 ? floor(total_gap / (count - 1)) : 0;
	double child_y = parent->y;
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = children->items[i];
		child->child_total_height = child_total_height;
		child->pending.x = parent->x;
		child->pending.y = child_y;
		child->pending.width = parent->width;
		child->pending.height = round(child->height_fraction *
			child_total_height);
		if (i == start + count - 1) {
			child->pending.height = parent->y + parent->height -
				child->pending.y;
		}
		if (child->pending.width < 10 || child->pending.height < 10) {
			child->pending.width = 0;
			child->pending.height = 0;
		}
		child_y += child->pending.height + gap;
	}
}

static void apply_master_layout(struct sway_workspace *workspace,
		struct wlr_box *parent) {
	int count = workspace->tiling->length;
	if (count == 0) {
		return;
	}
	int master_count = master_clamped_count(workspace);
	if (master_count < 1) {
		master_count = 1;
	}
	int stack_count = count - master_count;
	double gap = workspace->gaps_inner;

	if (stack_count <= 0) {
		apply_vertical_range(workspace->tiling, 0, master_count, parent, gap);
		return;
	}

	double fraction = workspace->layout_state.master_fraction;
	if (fraction < 0.1 || fraction > 0.9) {
		fraction = fmin(0.9, fmax(0.1, fraction));
	}

	enum sway_master_position pos = workspace->layout_state.master_position;
	if (pos == SWAY_MASTER_CENTER) {
		int left_count = (stack_count + 1) / 2;
		int right_count = stack_count - left_count;
		double total_gap = fmin(gap * 2,
			fmax(0, parent->width - MIN_SANE_W * 3));
		gap = floor(total_gap / 2);
		double usable = parent->width - total_gap;
		if (left_count > 0 && right_count > 0) {
			double master_width = round(usable * fraction);
			double side_width = round((usable - master_width) / 2.0);
			struct wlr_box left_box = {
				.x = parent->x, .y = parent->y,
				.width = side_width, .height = parent->height,
			};
			struct wlr_box master_box = {
				.x = parent->x + side_width + gap, .y = parent->y,
				.width = master_width, .height = parent->height,
			};
			struct wlr_box right_box = {
				.x = master_box.x + master_width + gap, .y = parent->y,
				.width = parent->x + parent->width -
					(master_box.x + master_width + gap),
				.height = parent->height,
			};
			apply_vertical_range(workspace->tiling, master_count,
				left_count, &left_box, workspace->gaps_inner);
			apply_vertical_range(workspace->tiling, 0,
				master_count, &master_box, workspace->gaps_inner);
			apply_vertical_range(workspace->tiling,
				master_count + left_count, right_count,
				&right_box, workspace->gaps_inner);
		} else {
			double single_gap = fmin(gap,
				fmax(0, parent->width - MIN_SANE_W * 2));
			double usable_single = parent->width - single_gap;
			double master_width = round(usable_single * fraction);
			double master_x = parent->x +
				(usable_single - master_width) / 2.0;
			struct wlr_box master_box = {
				.x = master_x, .y = parent->y,
				.width = master_width, .height = parent->height,
			};
			struct wlr_box stack_box;
			if (left_count > 0) {
				stack_box = (struct wlr_box){
					.x = parent->x, .y = parent->y,
					.width = fmax(0, master_x - single_gap - parent->x),
					.height = parent->height,
				};
				apply_vertical_range(workspace->tiling, master_count,
					left_count, &stack_box, workspace->gaps_inner);
			} else {
				stack_box = (struct wlr_box){
					.x = master_x + master_width + single_gap,
					.y = parent->y,
					.width = fmax(0, parent->x + parent->width -
						(master_x + master_width + single_gap)),
					.height = parent->height,
				};
				apply_vertical_range(workspace->tiling, master_count,
					right_count, &stack_box, workspace->gaps_inner);
			}
			apply_vertical_range(workspace->tiling, 0,
				master_count, &master_box, workspace->gaps_inner);
		}
		return;
	}

	double total_gap = fmin(gap,
		fmax(0, parent->width - MIN_SANE_W * 2));
	gap = total_gap;
	double usable = parent->width - total_gap;
	double master_width = round(usable * fraction);
	double stack_width = usable - master_width;
	struct wlr_box master_box;
	struct wlr_box stack_box;
	if (pos == SWAY_MASTER_RIGHT) {
		stack_box = (struct wlr_box){
			.x = parent->x, .y = parent->y,
			.width = stack_width, .height = parent->height,
		};
		master_box = (struct wlr_box){
			.x = parent->x + stack_width + gap, .y = parent->y,
			.width = master_width, .height = parent->height,
		};
	} else {
		master_box = (struct wlr_box){
			.x = parent->x, .y = parent->y,
			.width = master_width, .height = parent->height,
		};
		stack_box = (struct wlr_box){
			.x = parent->x + master_width + gap, .y = parent->y,
			.width = stack_width, .height = parent->height,
		};
	}
	apply_vertical_range(workspace->tiling, 0, master_count,
		&master_box, workspace->gaps_inner);
	apply_vertical_range(workspace->tiling, master_count, stack_count,
		&stack_box, workspace->gaps_inner);
}

void sway_layout_apply_workspace(struct sway_workspace *workspace,
		struct wlr_box *parent) {
	switch (workspace->layout_state.mode) {
	case SWAY_LAYOUT_CLASSIC:
	case SWAY_LAYOUT_DWINDLE:
		sway_layout_apply_classic(workspace->tiling, workspace->layout,
			parent);
		break;
	case SWAY_LAYOUT_MASTER:
		apply_master_layout(workspace, parent);
		break;
	case SWAY_LAYOUT_SCROLLING:
		// The dedicated scrolling geometry engine is added in a later phase.
		sway_layout_apply_classic(workspace->tiling, L_HORIZ, parent);
		break;
	}
}

void sway_layout_state_init(struct sway_layout_state *state) {
	memset(state, 0, sizeof(*state));
	state->mode = SWAY_LAYOUT_CLASSIC;
	state->master_count = 1;
	state->master_fraction = 0.55;
	state->master_position = SWAY_MASTER_LEFT;
	state->master_new_on_top = true;
	state->dwindle_preserve_split = false;
	state->dwindle_new_toward_cursor = false;
	state->dwindle_fixed_split = false;
	state->scrolling_extent = 0.5;
	state->scrolling_offset = 0.0;
	state->classic_layout = L_NONE;
}

const char *sway_layout_mode_name(enum sway_layout_mode mode) {
	switch (mode) {
	case SWAY_LAYOUT_CLASSIC:
		return "classic";
	case SWAY_LAYOUT_DWINDLE:
		return "dwindle";
	case SWAY_LAYOUT_MASTER:
		return "master";
	case SWAY_LAYOUT_SCROLLING:
		return "scrolling";
	}
	return "unknown";
}

bool sway_layout_mode_from_name(const char *name,
		enum sway_layout_mode *out) {
	if (strcasecmp(name, "classic") == 0) {
		*out = SWAY_LAYOUT_CLASSIC;
	} else if (strcasecmp(name, "dwindle") == 0) {
		*out = SWAY_LAYOUT_DWINDLE;
	} else if (strcasecmp(name, "master") == 0) {
		*out = SWAY_LAYOUT_MASTER;
	} else if (strcasecmp(name, "scrolling") == 0) {
		*out = SWAY_LAYOUT_SCROLLING;
	} else {
		return false;
	}
	return true;
}

const char *sway_master_position_name(enum sway_master_position position) {
	switch (position) {
	case SWAY_MASTER_LEFT:
		return "left";
	case SWAY_MASTER_RIGHT:
		return "right";
	case SWAY_MASTER_CENTER:
		return "center";
	}
	return "left";
}

bool sway_master_position_from_name(const char *name,
		enum sway_master_position *out) {
	if (strcasecmp(name, "left") == 0) {
		*out = SWAY_MASTER_LEFT;
	} else if (strcasecmp(name, "right") == 0) {
		*out = SWAY_MASTER_RIGHT;
	} else if (strcasecmp(name, "center") == 0) {
		*out = SWAY_MASTER_CENTER;
	} else {
		return false;
	}
	return true;
}

enum sway_container_layout sway_layout_effective_classic_layout(
		enum sway_layout_mode mode, enum sway_container_layout classic) {
	switch (mode) {
	case SWAY_LAYOUT_CLASSIC:
	case SWAY_LAYOUT_DWINDLE:
		return classic;
	case SWAY_LAYOUT_MASTER:
	case SWAY_LAYOUT_SCROLLING:
		return L_HORIZ;
	}
	return classic;
}

static void flatten_workspace_root(struct sway_workspace *workspace) {
	if (workspace->tiling->length != 1) {
		return;
	}
	struct sway_container *root_con = workspace->tiling->items[0];
	if (root_con->view ||
			root_con->pending.fullscreen_mode != FULLSCREEN_NONE ||
			!root_con->pending.children ||
			root_con->pending.children->length == 0) {
		return;
	}
	if (workspace->fullscreen == root_con) {
		return;
	}

	while (root_con->pending.children->length) {
		struct sway_container *child = root_con->pending.children->items[0];
		container_detach(child);
		workspace_insert_tiling_direct(workspace, child,
			workspace->tiling->length);
	}
	container_begin_destroy(root_con);
}

void sway_layout_set_workspace_mode(struct sway_workspace *workspace,
		enum sway_layout_mode mode) {
	enum sway_layout_mode old_mode = workspace->layout_state.mode;
	if (old_mode == mode) {
		return;
	}

	bool old_special = old_mode == SWAY_LAYOUT_MASTER ||
		old_mode == SWAY_LAYOUT_SCROLLING;
	bool new_special = mode == SWAY_LAYOUT_MASTER ||
		mode == SWAY_LAYOUT_SCROLLING;

	if (new_special) {
		if (!old_special) {
			workspace->layout_state.classic_layout = workspace->layout;
		}
		flatten_workspace_root(workspace);
		workspace->layout = L_HORIZ;
	} else if (mode == SWAY_LAYOUT_CLASSIC && old_special) {
		enum sway_container_layout saved =
			workspace->layout_state.classic_layout;
		workspace->layout = saved == L_HORIZ || saved == L_VERT ||
			saved == L_TABBED || saved == L_STACKED ? saved : L_HORIZ;
		workspace->layout_state.classic_layout = L_NONE;
	} else if (old_special) {
		// Leaving master/scrolling for dwindle keeps the flat ordered list
		// horizontal; the saved classic layout only applies to classic mode.
		workspace->layout = L_HORIZ;
		workspace->layout_state.classic_layout = L_NONE;
	}

	workspace->layout_state.mode = mode;
	if (mode == SWAY_LAYOUT_DWINDLE) {
		workspace->layout_state.dwindle_fixed_split = false;
	}
	if (mode == SWAY_LAYOUT_MASTER && old_mode != SWAY_LAYOUT_MASTER) {
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *child = workspace->tiling->items[i];
			child->height_fraction = 0;
		}
	}
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
}


void sway_layout_prepare_workspace(struct sway_workspace *workspace,
		struct wlr_box *box) {
	if (workspace->layout_state.mode != SWAY_LAYOUT_DWINDLE ||
			workspace->layout_state.dwindle_preserve_split ||
			workspace->layout_state.dwindle_fixed_split) {
		return;
	}
	if (workspace->tiling->length <= 1 ||
			(workspace->layout != L_HORIZ && workspace->layout != L_VERT)) {
		return;
	}
	if (box->width <= 0 || box->height <= 0) {
		return;
	}
	enum sway_container_layout layout = box->width >= box->height ?
		L_HORIZ : L_VERT;
	if (layout != workspace->layout) {
		workspace->layout = layout;
		workspace_update_representation(workspace);
	}
}

void sway_layout_prepare_container(struct sway_container *container,
		struct wlr_box *box) {
	if (!container || container->view || !container->pending.children ||
			container->pending.children->length <= 1) {
		return;
	}
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace || workspace->layout_state.mode != SWAY_LAYOUT_DWINDLE ||
			workspace->layout_state.dwindle_preserve_split ||
			container->dwindle_fixed_split ||
			container_is_floating_or_child(container)) {
		return;
	}
	if (container->pending.layout != L_HORIZ &&
			container->pending.layout != L_VERT) {
		return;
	}
	if (box->width <= 0 || box->height <= 0) {
		return;
	}
	enum sway_container_layout layout = box->width >= box->height ?
		L_HORIZ : L_VERT;
	if (layout != container->pending.layout) {
		container->pending.layout = layout;
		container_update_representation(container);
	}
}

bool sway_layout_dwindle_insert(struct sway_workspace *workspace,
		struct sway_container *focused,
		struct sway_container *new_container) {
	if (!workspace || !focused || !new_container) {
		return false;
	}
	if (workspace->layout_state.mode != SWAY_LAYOUT_DWINDLE) {
		return false;
	}
	if (new_container->pending.parent ||
			new_container->pending.workspace ||
			container_is_floating_or_child(focused) ||
			focused->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return false;
	}

	struct sway_container *tile = focused;
	while (tile->pending.parent &&
			(tile->pending.parent->pending.layout == L_TABBED ||
				tile->pending.parent->pending.layout == L_STACKED)) {
		tile = tile->pending.parent;
	}
	if (tile->pending.workspace != workspace ||
			tile->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return false;
	}

	double width = tile->pending.width;
	double height = tile->pending.height;
	if (width <= 0 || height <= 0) {
		width = workspace->width;
		height = workspace->height;
	}

	enum sway_container_layout layout = width >= height ? L_HORIZ : L_VERT;
	bool new_before = false;
	if (workspace->layout_state.dwindle_new_toward_cursor) {
		struct sway_seat *seat = input_manager_current_seat();
		if (seat && seat->cursor && seat->cursor->cursor) {
			double cx = seat->cursor->cursor->x;
			double cy = seat->cursor->cursor->y;
			if (cx >= tile->pending.x &&
					cx < tile->pending.x + tile->pending.width &&
					cy >= tile->pending.y &&
					cy < tile->pending.y + tile->pending.height) {
				if (layout == L_HORIZ) {
					new_before = cx < tile->pending.x +
						tile->pending.width / 2.0;
				} else {
					new_before = cy < tile->pending.y +
						tile->pending.height / 2.0;
				}
			}
		}
	}

	struct sway_container *split = container_create(NULL);
	if (!split) {
		return false;
	}
	split->pending.layout = layout;
	split->pending.x = tile->pending.x;
	split->pending.y = tile->pending.y;
	split->pending.width = tile->pending.width;
	split->pending.height = tile->pending.height;
	split->dwindle_fixed_split =
		workspace->layout_state.dwindle_preserve_split;

	container_replace(tile, split);
	tile->width_fraction = 0;
	tile->height_fraction = 0;
	new_container->width_fraction = 0;
	new_container->height_fraction = 0;
	if (new_before) {
		container_add_child(split, new_container);
		container_add_child(split, tile);
	} else {
		container_add_child(split, tile);
		container_add_child(split, new_container);
	}
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
	return true;
}


bool sway_layout_master_insert(struct sway_workspace *workspace,
		struct sway_container *new_container) {
	if (!workspace || !new_container ||
			workspace->layout_state.mode != SWAY_LAYOUT_MASTER ||
			new_container->pending.parent ||
			new_container->pending.workspace) {
		return false;
	}
	int count = workspace->tiling->length;
	int master_count = master_clamped_count(workspace);
	int index;
	if (workspace->layout_state.master_new_becomes_master) {
		if (master_count >= 1 && count >= master_count) {
			struct sway_container *demoted =
				workspace->tiling->items[master_count - 1];
			demoted->height_fraction = 0;
		}
		index = 0;
	} else if (workspace->layout_state.master_new_on_top) {
		index = master_count > count ? count : master_count;
	} else {
		index = count;
	}
	workspace_insert_tiling_direct(workspace, new_container, index);
	return true;
}

static bool list_move_index(list_t *list, int from, int to) {
	if (from == to || from < 0 || to < 0 ||
			from >= (int)list->length || to >= (int)list->length) {
		return false;
	}
	void *item = list->items[from];
	list_del(list, from);
	list_insert(list, to, item);
	return true;
}

bool sway_layout_master_move(struct sway_workspace *workspace,
		struct sway_container *container, enum wlr_direction direction) {
	if (!workspace || !container ||
			workspace->layout_state.mode != SWAY_LAYOUT_MASTER ||
			container->pending.parent != NULL ||
			container->pending.workspace != workspace) {
		return false;
	}
	int n = workspace->tiling->length;
	int index = list_find(workspace->tiling, container);
	if (index < 0 || n <= 1) {
		return false;
	}
	int master_count = master_clamped_count(workspace);
	int stack_count = n - master_count;
	bool in_master = index < master_count;
	int start, count;
	if (in_master) {
		start = 0;
		count = master_count;
	} else if (workspace->layout_state.master_position != SWAY_MASTER_CENTER) {
		start = master_count;
		count = stack_count;
	} else {
		int left_count = (stack_count + 1) / 2;
		int stack_index = index - master_count;
		if (stack_index < left_count) {
			start = master_count;
			count = left_count;
		} else {
			start = master_count + left_count;
			count = stack_count - left_count;
		}
	}

	if (direction == WLR_DIRECTION_UP || direction == WLR_DIRECTION_DOWN) {
		int target = index + (direction == WLR_DIRECTION_UP ? -1 : 1);
		if (target < start || target >= start + count) {
			return false;
		}
		if (!list_move_index(workspace->tiling, index, target)) {
			return false;
		}
		workspace_update_representation(workspace);
		node_set_dirty(&workspace->node);
		node_set_dirty(&container->node);
		return true;
	}

	bool left = direction == WLR_DIRECTION_LEFT;
	enum sway_master_position pos = workspace->layout_state.master_position;
	if (in_master) {
		if (stack_count <= 0) {
			return false;
		}
		if (pos == SWAY_MASTER_LEFT && left) {
			return false;
		}
		if (pos == SWAY_MASTER_RIGHT && !left) {
			return false;
		}
		int target;
		if (pos == SWAY_MASTER_CENTER) {
			target = left ? master_count : n - 1;
		} else {
			target = master_count;
		}
		if (!list_move_index(workspace->tiling, index, target)) {
			return false;
		}
		container->height_fraction = 0;
	} else {
		if (pos == SWAY_MASTER_LEFT && !left) {
			return false;
		}
		if (pos == SWAY_MASTER_RIGHT && left) {
			return false;
		}
		int target = master_count - 1;
		if (!list_move_index(workspace->tiling, index, target)) {
			return false;
		}
		container->height_fraction = 0;
	}
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
	node_set_dirty(&container->node);
	return true;
}

bool sway_layout_master_resize(struct sway_workspace *workspace,
		struct sway_container *container, uint32_t axis, int amount) {
	if (!workspace || !container ||
			workspace->layout_state.mode != SWAY_LAYOUT_MASTER ||
			container->pending.parent != NULL ||
			container->pending.workspace != workspace) {
		return false;
	}
	int n = workspace->tiling->length;
	int index = list_find(workspace->tiling, container);
	if (index < 0 || n <= 0) {
		return false;
	}
	int master_count = master_clamped_count(workspace);
	bool in_master = index < master_count;
	bool horizontal = axis & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
	if (horizontal) {
		if (n <= master_count || workspace->width <= 0) {
			return false;
		}
		double fraction = workspace->layout_state.master_fraction;
		if (fraction < 0.1 || fraction > 0.9) {
			fraction = fmin(0.9, fmax(0.1, fraction));
		}
		double delta = (double)amount / workspace->width;
		if (!in_master) {
			delta = -delta;
		}
		double new_fraction = fmin(0.9, fmax(0.1, fraction + delta));
		if (fabs(new_fraction - fraction) < 1e-9) {
			return false;
		}
		workspace->layout_state.master_fraction = new_fraction;
		node_set_dirty(&workspace->node);
		return true;
	}

	int start, count;
	if (in_master) {
		start = 0;
		count = master_count;
	} else {
		int stack_count = n - master_count;
		if (workspace->layout_state.master_position == SWAY_MASTER_CENTER) {
			int left_count = (stack_count + 1) / 2;
			int stack_index = index - master_count;
			if (stack_index < left_count) {
				start = master_count;
				count = left_count;
			} else {
				start = master_count + left_count;
				count = stack_count - left_count;
			}
		} else {
			start = master_count;
			count = stack_count;
		}
	}
	if (count <= 1 || container->child_total_height <= 0) {
		return false;
	}
	int sibling_amount = ceil((double)amount / (double)(count - 1));
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = workspace->tiling->items[i];
		double change = child == container ? amount : -sibling_amount;
		if (child->pending.height + change < MIN_SANE_H) {
			return false;
		}
	}
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = workspace->tiling->items[i];
		child->height_fraction = child->child_total_height > 0 ?
			child->pending.height / child->child_total_height :
			child->height_fraction;
	}
	double amount_fraction = (double)amount / container->child_total_height;
	double sibling_amount_fraction =
		amount_fraction / (double)(count - 1);
	for (int i = start; i < start + count; ++i) {
		struct sway_container *child = workspace->tiling->items[i];
		child->height_fraction += child == container ?
			amount_fraction : -sibling_amount_fraction;
	}
	node_set_dirty(&container->node);
	node_set_dirty(&workspace->node);
	return true;
}
