#include <math.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/root.h"
#include "util.h"

struct cmd_results *cmd_blur_saturation(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "blur_saturation",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	float value = parse_float(argv[0]);
	if (isnan(value) || value < 0.0f || value > 2.0f) {
		return cmd_results_new(CMD_FAILURE,
			"Invalid blur_saturation value (expected 0-2)");
	}

	config->blur_data.saturation = value;
	if (root && root->root_scene) {
		blacksway_scene_set_blur_saturation(root->root_scene, value);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
