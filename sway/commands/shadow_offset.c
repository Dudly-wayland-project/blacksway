#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"

struct cmd_results *cmd_shadow_offset(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "shadow_offset", EXPECTED_EQUAL_TO, 2))) {
		return error;
	}

	char *end_x;
	float x = strtof(argv[0], &end_x);
	if (*argv[0] == '\0' || *end_x != '\0' || isnan(x) ||
			isinf(x) || x < -99.9f || x > 99.9f) {
		return cmd_results_new(CMD_INVALID, "Invalid shadow_offset x");
	}
	char *end_y;
	float y = strtof(argv[1], &end_y);
	if (*argv[1] == '\0' || *end_y != '\0' || isnan(y) ||
			isinf(y) || y < -99.9f || y > 99.9f) {
		return cmd_results_new(CMD_INVALID, "Invalid shadow_offset y");
	}

	config->shadow_offset_x = x;
	config->shadow_offset_y = y;
	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
