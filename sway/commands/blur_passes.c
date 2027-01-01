#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/root.h"

struct cmd_results *cmd_blur_passes(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "blur_passes",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	char *end;
	long value = strtol(argv[0], &end, 10);
	if (*argv[0] == '\0' || *end != '\0' || value < 0 || value > 10) {
		return cmd_results_new(CMD_FAILURE,
			"Invalid blur_passes value (expected 0-10)");
	}

	config->blur_data.num_passes = (int)value;
	if (root && root->root_scene) {
		blacksway_scene_set_blur_num_passes(root->root_scene, (int)value);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
