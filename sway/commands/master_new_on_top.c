#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/workspace.h"
#include "util.h"

struct cmd_results *cmd_master_new_on_top(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "master_new_on_top",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool runtime = workspace && !config->reading;
	bool current = runtime ? workspace->layout_state.master_new_on_top :
		config->master_new_on_top;
	bool value = parse_boolean(argv[0], current);
	if (runtime) {
		workspace->layout_state.master_new_on_top = value;
	} else {
		config->master_new_on_top = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
