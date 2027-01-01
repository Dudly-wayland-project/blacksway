#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_master_position(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "master_position",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	enum sway_master_position position;
	if (!sway_master_position_from_name(argv[0], &position)) {
		return cmd_results_new(CMD_INVALID,
			"Expected 'master_position left|right|center'");
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (workspace && !config->reading) {
		workspace->layout_state.master_position = position;
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *child = workspace->tiling->items[i];
			child->height_fraction = 0;
		}
		if (workspace->output) {
			arrange_workspace(workspace);
		}
	} else {
		config->master_position = position;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
