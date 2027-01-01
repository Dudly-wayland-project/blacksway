#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_layout_scroll(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "layout_scroll",
		EXPECTED_AT_LEAST, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (!workspace || workspace->layout_state.mode != SWAY_LAYOUT_SCROLLING) {
		return cmd_results_new(CMD_FAILURE,
			"layout_scroll requires a scrolling workspace");
	}
	if (strcasecmp(argv[0], "column_center") == 0) {
		if (argc != 1) {
			return cmd_results_new(CMD_INVALID,
				"Expected 'layout_scroll column_center'");
		}
		struct sway_container *focused =
			config->handler_context.container;
		if (!focused) {
			return cmd_results_new(CMD_FAILURE,
				"No focused window to center");
		}
		sway_layout_scrolling_center(workspace, focused);
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	double direction = 0;
	if (strcasecmp(argv[0], "left") == 0 ||
			strcasecmp(argv[0], "up") == 0) {
		direction = -1;
	} else if (strcasecmp(argv[0], "right") == 0 ||
			strcasecmp(argv[0], "down") == 0) {
		direction = 1;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'layout_scroll left|right|up|down [<px>]' "
			"or 'layout_scroll column_center'");
	}
	double step = workspace->layout_state.scrolling_scroll_step;
	if (step < 1) {
		step = 60;
	}
	if (argc > 1) {
		errno = 0;
		char *end = NULL;
		long parsed = strtol(argv[1], &end, 10);
		if (errno != 0 || argv[1][0] == '\0' || !end || *end != '\0' ||
				parsed < 1 || parsed > 100000) {
			return cmd_results_new(CMD_INVALID,
				"Invalid scroll distance '%s'", argv[1]);
		}
		step = parsed;
	}
	sway_layout_scrolling_scroll(workspace, direction * step);
	return cmd_results_new(CMD_SUCCESS, NULL);
}
