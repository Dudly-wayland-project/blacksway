#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"

struct cmd_results *cmd_shadow_blur_radius(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "shadow_blur_radius",
			EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	char *end;
	long value = strtol(argv[0], &end, 10);
	if (*argv[0] == '\0' || *end != '\0' || value < 0 || value > 200) {
		return cmd_results_new(CMD_FAILURE, "Invalid shadow_blur_radius value");
	}

	config->shadow_blur_radius = (int)value;
	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
