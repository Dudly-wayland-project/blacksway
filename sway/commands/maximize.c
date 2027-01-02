#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/maximize.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "util.h"

// maximize [enable|disable|toggle]
struct cmd_results *cmd_maximize(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "maximize", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	if (!root->outputs->length) {
		return cmd_results_new(CMD_FAILURE,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *container = config->handler_context.container;
	if (!container) {
		// No focused window: successfully do nothing.
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	if (container_is_fullscreen_or_child(container)) {
		// Fullscreen owns the geometry; toggling under it would capture the
		// wrong restore state and leave maximize inverted after exiting.
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	if (container_is_scratchpad_hidden_or_child(container)) {
		return cmd_results_new(CMD_SUCCESS, NULL);
	}

	bool currently_maximized = container_is_maximized_target(container);
	bool enable = !currently_maximized;
	if (argc >= 1) {
		enable = parse_boolean(argv[0], currently_maximized);
	}

	if (!container_set_maximized(container, enable)) {
		return cmd_results_new(CMD_FAILURE,
				"Cannot maximize this container");
	}
	arrange_root();

	struct sway_workspace *ws = container->pending.workspace;
	if (ws && ws->layout_state.mode == SWAY_LAYOUT_SCROLLING &&
			!container_is_floating_or_child(container)) {
		sway_layout_scrolling_reveal(ws, container);
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
