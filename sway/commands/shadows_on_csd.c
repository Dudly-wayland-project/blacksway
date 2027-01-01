#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "util.h"

struct cmd_results *cmd_shadows_on_csd(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "shadows_on_csd", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	config->shadows_on_csd_enabled = parse_boolean(argv[0],
		config->shadows_on_csd_enabled);
	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
