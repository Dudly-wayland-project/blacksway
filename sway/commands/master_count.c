#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_master_count(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "master_count",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	bool runtime = workspace && !config->reading;
	int current = runtime ? workspace->layout_state.master_count :
		config->master_count;
	int value;
	if (strcasecmp(argv[0], "increase") == 0) {
		value = current + 1;
	} else if (strcasecmp(argv[0], "decrease") == 0) {
		value = current > 1 ? current - 1 : 1;
	} else {
		errno = 0;
		char *end = NULL;
		long parsed = strtol(argv[0], &end, 10);
		if (errno != 0 || argv[0][0] == '\0' || !end || *end != '\0' ||
				parsed < 1 || parsed > 1024) {
			return cmd_results_new(CMD_INVALID,
				"Invalid master_count '%s' (expected 1..1024)", argv[0]);
		}
		value = (int)parsed;
	}
	if (value > 1024) {
		value = 1024;
	}
	if (runtime) {
		int n = workspace->tiling->length;
		int old_master_count = workspace->layout_state.master_count;
		if (old_master_count < 1) {
			old_master_count = 1;
		}
		if (old_master_count > n) {
			old_master_count = n;
		}
		int new_master_count = value;
		if (new_master_count > n) {
			new_master_count = n;
		}
		if (old_master_count > new_master_count) {
			for (int i = new_master_count; i < old_master_count; ++i) {
				struct sway_container *child = workspace->tiling->items[i];
				child->height_fraction = 0;
			}
		} else if (new_master_count > old_master_count) {
			for (int i = old_master_count; i < new_master_count; ++i) {
				struct sway_container *child = workspace->tiling->items[i];
				child->height_fraction = 0;
			}
		}
		workspace->layout_state.master_count = value;
		if (workspace->output) {
			arrange_workspace(workspace);
		}
	} else {
		config->master_count = value;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
