#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_master_fraction(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "master_fraction",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	errno = 0;
	char *end = NULL;
	double value = strtod(argv[0], &end);
	if (errno != 0 || argv[0][0] == '\0' || !end || *end != '\0' ||
			!isfinite(value) || value < 0.1 || value > 0.9) {
		return cmd_results_new(CMD_INVALID,
			"Invalid master_fraction '%s' (expected 0.1..0.9)", argv[0]);
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (workspace && !config->reading) {
		workspace->layout_state.master_fraction = value;
		if (workspace->output) {
			arrange_workspace(workspace);
		}
	} else {
		config->master_fraction = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
