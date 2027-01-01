#include <string.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "util.h"

struct cmd_results *cmd_shadow_color(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "shadow_color", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	uint32_t color;
	if (!parse_color(argv[0], &color)) {
		return cmd_results_new(CMD_INVALID, "Invalid shadow_color %s", argv[0]);
	}
	bool colors_equal = memcmp(config->shadow_color,
		config->shadow_inactive_color, sizeof(config->shadow_color)) == 0;
	color_to_rgba(config->shadow_color, color);
	if (colors_equal) {
		color_to_rgba(config->shadow_inactive_color, color);
	}
	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
