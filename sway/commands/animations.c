#include "sway/commands.h"
#include "sway/config.h"
#include "util.h"

struct cmd_results *cmd_animations(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "animations",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	config->animations_enabled = parse_boolean(argv[0],
		config->animations_enabled);
	return cmd_results_new(CMD_SUCCESS, NULL);
}
