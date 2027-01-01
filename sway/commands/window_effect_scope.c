#include <string.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/fx.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"

static void scope_flags(enum sway_window_effect_scope scope, bool *titlebar,
		bool *border, bool *shadow, bool *popups) {
	bool all = scope == SWAY_WINDOW_EFFECT_SCOPE_ALL;
	*titlebar = all;
	*border = all;
	*shadow = all;
	*popups = true;
}

static void apply_iterator(struct sway_container *con, void *data) {
	(void)data;
	con->window_effect_include_titlebar =
		config->window_effect_include_titlebar;
	con->window_effect_include_border =
		config->window_effect_include_border;
	con->window_effect_include_shadow =
		config->window_effect_include_shadow;
	con->window_effect_include_popups =
		config->window_effect_include_popups;
	container_update_window_effect(con);
}

struct cmd_results *cmd_window_effect_scope(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "window_effect_scope",
			EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	enum sway_window_effect_scope scope;
	if (strcmp(argv[0], "all") == 0) {
		scope = SWAY_WINDOW_EFFECT_SCOPE_ALL;
	} else if (strcmp(argv[0], "content") == 0) {
		scope = SWAY_WINDOW_EFFECT_SCOPE_CONTENT;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Invalid window_effect_scope '%s' (expected all or content)",
			argv[0]);
	}

	struct sway_container *con = config->handler_context.container;
	if (con != NULL) {
		scope_flags(scope, &con->window_effect_include_titlebar,
			&con->window_effect_include_border,
			&con->window_effect_include_shadow,
			&con->window_effect_include_popups);
		container_update_window_effect(con);
	} else {
		config->window_effect_scope = scope;
		scope_flags(scope, &config->window_effect_include_titlebar,
			&config->window_effect_include_border,
			&config->window_effect_include_shadow,
			&config->window_effect_include_popups);
		root_for_each_container(apply_iterator, NULL);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
