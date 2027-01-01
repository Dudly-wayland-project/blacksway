#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/root.h"

struct cmd_results *cmd_blur_radius(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "blur_radius",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	char *end;
	long value = strtol(argv[0], &end, 10);
	if (*argv[0] == '\0' || *end != '\0' || value < 0 || value > 10) {
		return cmd_results_new(CMD_FAILURE,
			"Invalid blur_radius value (expected 0-10)");
	}

	config->blur_data.radius = (float)value;
	if (root && root->root_scene) {
		blacksway_scene_set_blur_radius(root->root_scene, (int)value);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
