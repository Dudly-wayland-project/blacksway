#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"

#define SWAY_CORNER_RADIUS_MAX 500

static void apply_default_iterator(struct sway_container *con, void *data) {
	con->corner_radius = config->corner_radius;
}

struct cmd_results *cmd_corner_radius(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "corner_radius", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	char *end;
	long value = strtol(argv[0], &end, 10);
	if (*argv[0] == '\0' || *end != '\0' || value < 0 ||
			value > SWAY_CORNER_RADIUS_MAX) {
		return cmd_results_new(CMD_FAILURE, "Invalid corner_radius value");
	}

	struct sway_container *con = config->handler_context.container;
	if (con != NULL) {
		con->corner_radius = (int)value;
	} else {
		config->corner_radius = (int)value;
		root_for_each_container(apply_default_iterator, NULL);
	}

	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
