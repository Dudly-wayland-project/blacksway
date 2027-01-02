#include <string.h>
#include "log.h"
#include "stringop.h"
#include "sway/commands.h"
#include "sway/layer_criteria.h"
#include "sway/layers.h"
#include "sway/output.h"
#include "sway/scene_descriptor.h"
#include "sway/tree/arrange.h"
#include "sway/tree/root.h"

struct cmd_results *cmd_layer_effects(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "layer_effects",
			EXPECTED_AT_LEAST, 2);
	if (error) {
		return error;
	}

	char *cmdlist = join_args(argv + 1, argc - 1);
	if (!cmdlist) {
		return cmd_results_new(CMD_FAILURE,
			"Unable to allocate layer_effects command");
	}
	struct layer_criteria *criteria =
		layer_criteria_add(argv[0], cmdlist);
	free(cmdlist);
	if (!criteria) {
		return cmd_results_new(CMD_INVALID, "Invalid layer_effects command");
	}

	sway_log(SWAY_DEBUG, "layer_effect: '%s' '%s' added",
		criteria->namespace, criteria->cmdlist);

	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		struct blacksway_scene_tree *layers[] = {
			output->layers.shell_background,
			output->layers.shell_bottom,
			output->layers.shell_overlay,
			output->layers.shell_top,
		};
		size_t nlayers = sizeof(layers) / sizeof(layers[0]);
		for (size_t j = 0; j < nlayers; ++j) {
			struct blacksway_scene_node *node;
			wl_list_for_each_reverse(node, &layers[j]->children, link) {
				struct sway_layer_surface *surface =
					scene_descriptor_try_get(node,
						SWAY_SCENE_DESC_LAYER_SHELL);
				if (!surface || !surface->layer_surface) {
					continue;
				}
				if (surface->layer_surface->current.layer <
						ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM) {
					continue;
				}
				struct layer_criteria merged;
				if (layer_criteria_for_namespace(
						surface->layer_surface->namespace,
						&merged)) {
					layer_apply_criteria(surface, &merged);
				} else {
					layer_apply_criteria(surface, NULL);
				}
			}
		}
		arrange_layers(output);
		if (output->layers.blur_layer) {
			blacksway_scene_optimized_blur_mark_dirty(
				output->layers.blur_layer);
		}
	}
	// Apply corner radii/effects to existing buffers immediately so the
	// command causes visible damage even when only rounding changed.
	output_configure_scene(NULL, &root->root_scene->tree.node, false, NULL);

	return cmd_results_new(CMD_SUCCESS, NULL);
}
