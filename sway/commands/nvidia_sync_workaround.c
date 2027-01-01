#include <blackswayfx/render/fx_renderer/fx_renderer.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/server.h"
#include "util.h"

struct cmd_results *cmd_nvidia_sync_workaround(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "nvidia_sync_workaround",
			EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	config->nvidia_sync_workaround = parse_boolean(argv[0],
		config->nvidia_sync_workaround);
	if (server.renderer != NULL) {
		blacksway_fx_renderer_set_nvidia_sync_workaround(server.renderer,
			config->nvidia_sync_workaround);
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
