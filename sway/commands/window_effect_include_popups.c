#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "util.h"

static void apply_iterator(struct sway_container *con, void *data) {
	(void)data;
	con->window_effect_include_popups = config->window_effect_include_popups;
	container_update_window_effect(con);
}

struct cmd_results *cmd_window_effect_include_popups(int argc,
		char **argv) {
	struct cmd_results *error = checkarg(argc,
		"window_effect_include_popups", EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	struct sway_container *con = config->handler_context.container;
	bool current = con ? con->window_effect_include_popups :
		config->window_effect_include_popups;
	bool value = parse_boolean(argv[0], current);
	if (con != NULL) {
		con->window_effect_include_popups = value;
		container_update_window_effect(con);
	} else {
		config->window_effect_include_popups = value;
		root_for_each_container(apply_iterator, NULL);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
