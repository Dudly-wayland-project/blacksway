#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/workspace.h"
#include "util.h"

struct cmd_results *cmd_master_new_becomes_master(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "master_new_becomes_master",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool runtime = workspace && !config->reading;
	bool current = runtime ?
		workspace->layout_state.master_new_becomes_master :
		config->master_new_becomes_master;
	bool value = parse_boolean(argv[0], current);
	if (runtime) {
		workspace->layout_state.master_new_becomes_master = value;
	} else {
		config->master_new_becomes_master = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
