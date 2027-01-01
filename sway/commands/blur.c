#include "sway/commands.h"
#include "sway/config.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "util.h"

static void apply_blur_iterator(struct sway_container *con, void *data) {
	con->blur_enabled = config->blur_enabled;
}

static void mark_blur_dirty(void) {
	struct sway_output *output;
	wl_list_for_each(output, &root->all_outputs, link) {
		if (output->layers.blur_layer) {
			blacksway_scene_optimized_blur_mark_dirty(
				output->layers.blur_layer);
		}
	}
}

struct cmd_results *cmd_blur(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "blur", EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}

	struct sway_container *con = config->handler_context.container;
	bool value = parse_boolean(argv[0], config->blur_enabled);

	if (con == NULL) {
		config->blur_enabled = value;
		root_for_each_container(apply_blur_iterator, NULL);
		arrange_root();
	} else {
		con->blur_enabled = value;
		arrange_container(con);
		output_configure_scene(NULL, &con->scene_tree->node, false, NULL);
	}

	mark_blur_dirty();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
