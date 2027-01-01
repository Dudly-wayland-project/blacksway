#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/fx.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"

static void apply_iterator(struct sway_container *con, void *data) {
	struct blacksway_fx_shader *shader = data;
	if (shader) {
		blacksway_fx_shader_ref(shader);
	}
	blacksway_fx_shader_unref(con->window_effect);
	con->window_effect = shader;
	container_update_window_effect(con);
}

struct cmd_results *cmd_window_effect(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "window_effect",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	struct blacksway_fx_shader *shader = NULL;
	if (strcasecmp(argv[0], "off") != 0) {
		shader = sway_fx_shader_find(argv[0]);
		if (!shader) {
			return cmd_results_new(CMD_FAILURE,
				"Unknown fx_shader '%s'", argv[0]);
		}
		if (shader->kind != BLACKSWAY_FX_SHADER_WINDOW) {
			return cmd_results_new(CMD_FAILURE,
				"fx_shader '%s' is not a window shader", argv[0]);
		}
	}

	struct sway_container *con = config->handler_context.container;
	if (con != NULL) {
		apply_iterator(con, shader);
	} else {
		config->window_effect_default = shader;
		root_for_each_container(apply_iterator, shader);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
