#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_scrolling_column_layout(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "scrolling_column_layout",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_container *container = config->handler_context.container;
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (!container || !workspace ||
			workspace->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		return cmd_results_new(CMD_FAILURE,
			"scrolling_column_layout requires a scrolling window");
	}
	struct sway_container *column = container;
	while (column->pending.parent) {
		column = column->pending.parent;
	}
	if (column->pending.workspace != workspace ||
			list_find(workspace->tiling, column) < 0) {
		return cmd_results_new(CMD_FAILURE, "No scrolling column found");
	}
	if (column->view || !column->pending.children ||
			column->pending.children->length < 2) {
		return cmd_results_new(CMD_FAILURE,
			"scrolling_column_layout requires a multi-window column");
	}
	bool vertical = workspace->layout_state.scrolling_axis ==
		SWAY_SCROLLING_VERTICAL;
	enum sway_container_layout stacked = vertical ? L_HORIZ : L_VERT;
	bool want_tabbed;
	if (strcasecmp(argv[0], "tabbed") == 0) {
		want_tabbed = true;
	} else if (strcasecmp(argv[0], "stacked") == 0) {
		want_tabbed = false;
	} else if (strcasecmp(argv[0], "toggle") == 0) {
		want_tabbed = column->pending.layout != L_TABBED;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'scrolling_column_layout stacked|tabbed|toggle'");
	}
	column->pending.layout = want_tabbed ? L_TABBED : stacked;
	for (int i = 0; i < column->pending.children->length; ++i) {
		struct sway_container *child =
			column->pending.children->items[i];
		child->width_fraction = 0;
		child->height_fraction = 0;
	}
	container_update_representation(column);
	node_set_dirty(&column->node);
	node_set_dirty(&workspace->node);
	if (root->fullscreen_global) {
		arrange_root();
	} else {
		arrange_workspace(workspace);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
