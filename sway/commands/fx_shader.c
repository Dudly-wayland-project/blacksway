#include <strings.h>
#include "log.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/fx.h"

struct cmd_results *cmd_fx_shader(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "fx_shader",
			EXPECTED_EQUAL_TO, 3);
	if (error) {
		return error;
	}

	enum blacksway_fx_shader_kind kind;
	if (strcasecmp(argv[0], "window") == 0) {
		kind = BLACKSWAY_FX_SHADER_WINDOW;
	} else if (strcasecmp(argv[0], "animation") == 0) {
		kind = BLACKSWAY_FX_SHADER_ANIMATION;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Unknown fx_shader kind '%s' (expected window or animation)",
			argv[0]);
	}
	if (!blacksway_fx_shader_name_is_valid(argv[1])) {
		return cmd_results_new(CMD_INVALID,
			"Invalid fx_shader name '%s'", argv[1]);
	}
	if (argv[2][0] == '\0') {
		return cmd_results_new(CMD_INVALID,
			"fx_shader requires a non-empty path");
	}

	struct blacksway_fx_shader *shader =
		sway_fx_shader_register(kind, argv[1], argv[2]);
	if (!shader) {
		return cmd_results_new(CMD_FAILURE,
			"Unable to register fx_shader '%s'", argv[1]);
	}
	sway_log(SWAY_DEBUG, "Registered %s shader '%s' from '%s'",
		kind == BLACKSWAY_FX_SHADER_WINDOW ? "window" : "animation",
		shader->name, argv[2]);
	return cmd_results_new(CMD_SUCCESS, NULL);
}
