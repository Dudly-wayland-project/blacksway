#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/workspace.h"
#include "util.h"

struct cmd_results *cmd_scrolling_title_bar_pan(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "scrolling_title_bar_pan",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool runtime = workspace && !config->reading;
	bool current = runtime ?
		workspace->layout_state.scrolling_title_bar_pan :
		config->scrolling_title_bar_pan;
	bool value = parse_boolean(argv[0], current);
	if (runtime) {
		workspace->layout_state.scrolling_title_bar_pan = value;
	} else {
		config->scrolling_title_bar_pan = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
