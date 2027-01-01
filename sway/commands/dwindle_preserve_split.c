#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/workspace.h"
#include "util.h"

struct cmd_results *cmd_dwindle_preserve_split(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "dwindle_preserve_split",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool current = workspace && !config->reading ?
		workspace->layout_state.dwindle_preserve_split :
		config->dwindle_preserve_split;
	bool value = parse_boolean(argv[0], current);
	config->dwindle_preserve_split = value;
	if (workspace && !config->reading) {
		workspace->layout_state.dwindle_preserve_split = value;
		if (workspace->output) {
			arrange_workspace(workspace);
		}
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
