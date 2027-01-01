#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "util.h"

static void apply_default_iterator(struct sway_container *con, void *data) {
	con->shadow_enabled = config->shadow_enabled;
}

struct cmd_results *cmd_shadows(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "shadows", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	bool value = parse_boolean(argv[0], config->shadow_enabled);
	struct sway_container *con = config->handler_context.container;
	if (con != NULL) {
		con->shadow_enabled = value;
	} else {
		config->shadow_enabled = value;
		root_for_each_container(apply_default_iterator, NULL);
	}

	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
