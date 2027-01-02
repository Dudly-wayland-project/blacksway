#ifndef _SWAY_TREE_LAYOUT_H
#define _SWAY_TREE_LAYOUT_H

#include <stdbool.h>
#include "list.h"
#include "sway/tree/container.h"

enum sway_layout_mode {
	SWAY_LAYOUT_CLASSIC = 0,
	SWAY_LAYOUT_DWINDLE,
	SWAY_LAYOUT_MASTER,
	SWAY_LAYOUT_SCROLLING,
};

enum sway_master_position {
	SWAY_MASTER_LEFT = 0,
	SWAY_MASTER_RIGHT,
	SWAY_MASTER_CENTER,
};

enum sway_scrolling_axis {
	SWAY_SCROLLING_HORIZONTAL = 0,
	SWAY_SCROLLING_VERTICAL,
};

struct sway_layout_state {
	enum sway_layout_mode mode;

	// Layout parameters used by the tiling layout engines.
	int master_count;
	double master_fraction;
	enum sway_master_position master_position;
	bool master_new_on_top;
	bool master_new_becomes_master;
	bool dwindle_preserve_split;
	bool dwindle_new_toward_cursor;
	bool dwindle_fixed_split;
	double scrolling_extent;
	double scrolling_offset;
	int scrolling_scroll_step;
	bool scrolling_title_bar_pan;
	enum sway_scrolling_axis scrolling_axis;

	// Classic layout saved while a master/scrolling workspace is active.
	enum sway_container_layout classic_layout;
};

struct sway_workspace;
struct wlr_box;

void sway_layout_state_init(struct sway_layout_state *state);

const char *sway_layout_mode_name(enum sway_layout_mode mode);
bool sway_layout_mode_from_name(const char *name,
		enum sway_layout_mode *out);
const char *sway_master_position_name(enum sway_master_position position);
bool sway_master_position_from_name(const char *name,
		enum sway_master_position *out);

/**
 * Return the classic container layout used for geometry while the workspace
 * uses the given layout mode. Master and scrolling currently use a horizontal
 * placeholder until their dedicated arrangement engines are added.
 */
enum sway_container_layout sway_layout_effective_classic_layout(
		enum sway_layout_mode mode, enum sway_container_layout classic);

/**
 * Change the workspace layout mode, converting the top-level tiling tree when
 * moving between classic/dwindle and master/scrolling.
 */
void sway_layout_set_workspace_mode(struct sway_workspace *workspace,
		enum sway_layout_mode mode);

/**
 * Compute pending boxes for classic container children.
 */
void sway_layout_apply_classic(list_t *children,
		enum sway_container_layout layout, struct wlr_box *parent);

/**
 * Compute pending boxes for the workspace's top-level tiling children.
 */
void sway_layout_apply_workspace(struct sway_workspace *workspace,
		struct wlr_box *parent);

/**
 * Adapt split directions for dynamic dwindle layouts before arrangement.
 */
void sway_layout_prepare_workspace(struct sway_workspace *workspace,
		struct wlr_box *box);
void sway_layout_prepare_container(struct sway_container *container,
		struct wlr_box *box);

/**
 * Insert a new tiled window into a dwindle workspace by splitting the focused
 * tile along its longer edge. Returns false when the workspace is not in
 * dwindle mode or the focused container cannot be split.
 */
bool sway_layout_dwindle_insert(struct sway_workspace *workspace,
		struct sway_container *focused,
		struct sway_container *new_container);

/**
 * Insert a new tiled window into a master workspace.
 */
bool sway_layout_master_insert(struct sway_workspace *workspace,
		struct sway_container *new_container);

/**
 * Move a top-level master workspace tile in a direction.
 */
bool sway_layout_master_move(struct sway_workspace *workspace,
		struct sway_container *container, enum wlr_direction direction);

/**
 * Resize the focused top-level master workspace tile.
 */
bool sway_layout_master_resize(struct sway_workspace *workspace,
		struct sway_container *container, uint32_t axis, int amount);

/**
 * Insert a new window as a scrolling column beside the focused column.
 */
bool sway_layout_scrolling_insert(struct sway_workspace *workspace,
		struct sway_container *focused,
		struct sway_container *new_container);

/**
 * Move a scrolling window between columns or rows.
 */
bool sway_layout_scrolling_move(struct sway_workspace *workspace,
		struct sway_container *container, enum wlr_direction direction);

/**
 * Resize the scrolling column containing the focused container.
 */
bool sway_layout_scrolling_resize(struct sway_workspace *workspace,
		struct sway_container *container, uint32_t axis, int amount);
bool sway_layout_scrolling_resize_extent(struct sway_workspace *workspace,
		struct sway_container *container, uint32_t axis, int amount,
		double max_extent);

/**
 * Adjust or center the scrolling strip and reveal the focused column.
 */
bool sway_layout_scrolling_metrics(struct sway_workspace *workspace,
		double *out_total, double *out_max_offset);
bool sway_layout_scrolling_scroll(struct sway_workspace *workspace,
		double delta);
bool sway_layout_scrolling_center(struct sway_workspace *workspace,
		struct sway_container *focused);
void sway_layout_scrolling_reveal(struct sway_workspace *workspace,
		struct sway_container *focused);

/**
 * Mouse drop helpers for master and scrolling layouts.
 */
bool sway_layout_master_drop(struct sway_workspace *workspace,
		struct sway_container *container, struct sway_container *target,
		bool after);
bool sway_layout_scrolling_drop(struct sway_workspace *workspace,
		struct sway_container *container, struct sway_container *target,
		uint32_t edge, int gap_index, bool column_drop);

#endif
