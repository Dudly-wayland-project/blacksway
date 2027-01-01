#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/tree/layout.h"

struct cmd_results *cmd_workspace_layout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_layout", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	enum sway_layout_mode mode;
	if (sway_layout_mode_from_name(argv[0], &mode) &&
			mode != SWAY_LAYOUT_CLASSIC) {
		config->default_layout_mode = mode;
		config->default_layout = L_NONE;
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	if (strcasecmp(argv[0], "default") == 0) {
		config->default_layout_mode = SWAY_LAYOUT_CLASSIC;
		config->default_layout = L_NONE;
	} else if (strcasecmp(argv[0], "stacking") == 0) {
		config->default_layout_mode = SWAY_LAYOUT_CLASSIC;
		config->default_layout = L_STACKED;
	} else if (strcasecmp(argv[0], "tabbed") == 0) {
		config->default_layout_mode = SWAY_LAYOUT_CLASSIC;
		config->default_layout = L_TABBED;
	} else {
		return cmd_results_new(CMD_INVALID,
				"Expected 'workspace_layout "
				"<default|stacking|tabbed|master|dwindle|scrolling>'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
