#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_scrolling_axis(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "scrolling_axis",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	enum sway_scrolling_axis axis;
	if (strcasecmp(argv[0], "horizontal") == 0) {
		axis = SWAY_SCROLLING_HORIZONTAL;
	} else if (strcasecmp(argv[0], "vertical") == 0) {
		axis = SWAY_SCROLLING_VERTICAL;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'scrolling_axis horizontal|vertical'");
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (workspace && !config->reading) {
		workspace->layout_state.scrolling_axis = axis;
		if (workspace->layout_state.mode == SWAY_LAYOUT_SCROLLING) {
			workspace->layout = axis == SWAY_SCROLLING_VERTICAL ?
				L_VERT : L_HORIZ;
			enum sway_container_layout inner = axis ==
				SWAY_SCROLLING_VERTICAL ? L_HORIZ : L_VERT;
			for (int i = 0; i < workspace->tiling->length; ++i) {
				struct sway_container *column =
					workspace->tiling->items[i];
				if (!column->view && column->pending.children &&
						column->pending.children->length > 1 &&
						(column->pending.layout == L_VERT ||
						 column->pending.layout == L_HORIZ)) {
					column->pending.layout = inner;
					for (int j = 0;
							j < column->pending.children->length; ++j) {
						struct sway_container *child =
							column->pending.children->items[j];
						child->width_fraction = 0;
						child->height_fraction = 0;
					}
					container_update_representation(column);
				}
			}
			workspace->layout_state.scrolling_offset = 0;
			if (workspace->output) {
				arrange_workspace(workspace);
			}
			node_set_dirty(&workspace->node);
		}
	} else {
		config->scrolling_axis = axis;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
