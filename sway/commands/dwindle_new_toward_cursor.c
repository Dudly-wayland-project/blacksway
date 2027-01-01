#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/workspace.h"
#include "util.h"

struct cmd_results *cmd_dwindle_new_toward_cursor(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc,
		"dwindle_new_toward_cursor", EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool current = workspace && !config->reading ?
		workspace->layout_state.dwindle_new_toward_cursor :
		config->dwindle_new_toward_cursor;
	bool value = parse_boolean(argv[0], current);
	config->dwindle_new_toward_cursor = value;
	if (workspace && !config->reading) {
		workspace->layout_state.dwindle_new_toward_cursor = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
