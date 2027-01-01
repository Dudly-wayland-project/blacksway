#include <errno.h>
#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_scrolling_scroll_step(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "scrolling_scroll_step",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	errno = 0;
	char *end = NULL;
	long value = strtol(argv[0], &end, 10);
	if (errno != 0 || argv[0][0] == '\0' || !end || *end != '\0' ||
			value < 1 || value > 1000) {
		return cmd_results_new(CMD_INVALID,
			"Invalid scrolling_scroll_step '%s' (expected 1..1000)",
			argv[0]);
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (workspace && !config->reading) {
		workspace->layout_state.scrolling_scroll_step = (int)value;
	} else {
		config->scrolling_scroll_step = (int)value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
