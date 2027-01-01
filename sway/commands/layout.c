#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"
#include "log.h"

static enum sway_container_layout parse_layout_string(char *s) {
	if (strcasecmp(s, "splith") == 0) {
		return L_HORIZ;
	} else if (strcasecmp(s, "splitv") == 0) {
		return L_VERT;
	} else if (strcasecmp(s, "tabbed") == 0) {
		return L_TABBED;
	} else if (strcasecmp(s, "stacking") == 0) {
		return L_STACKED;
	}
	return L_NONE;
}

static const char expected_syntax[] =
	"Expected 'layout default|tabbed|stacking|splitv|splith|"
	"classic|master|dwindle|scrolling' or "
	"'layout toggle [split|all]' or "
	"'layout toggle [split|tabbed|stacking|splitv|splith|master|dwindle|scrolling] ...'";

static enum sway_container_layout toggle_split_layout(
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	if (layout == L_HORIZ) {
		return L_VERT;
	} else if (layout == L_VERT) {
		return L_HORIZ;
	} else if (prev_split_layout != L_NONE) {
		return prev_split_layout;
	} else if (config->default_orientation != L_NONE) {
		return config->default_orientation;
	} else if (output->height > output->width) {
		return L_VERT;
	}
	return L_HORIZ;
}

static enum sway_container_layout get_layout_toggle(int argc, char **argv,
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	// "layout toggle"
	if (argc == 1) {
		return toggle_split_layout(layout, prev_split_layout, output);
	}

	if (argc == 2) {
		// "layout toggle split" (same as "layout toggle")
		if (strcasecmp(argv[1], "split") == 0) {
			return toggle_split_layout(layout, prev_split_layout, output);
		}
		// "layout toggle all"
		if (strcasecmp(argv[1], "all") == 0) {
			return layout == L_HORIZ ? L_VERT :
				layout == L_VERT ? L_STACKED :
				layout == L_STACKED ? L_TABBED : L_HORIZ;
		}
		return L_NONE;
	}

	enum sway_container_layout parsed;
	int curr = 1;
	for (; curr < argc; curr++) {
		parsed = parse_layout_string(argv[curr]);
		if (parsed == layout || (strcmp(argv[curr], "split") == 0 &&
				 (layout == L_VERT || layout == L_HORIZ))) {
			break;
		}
	}
	for (int i = curr + 1; i != curr; ++i) {
		// cycle round to find next valid layout
		if (i >= argc) {
			i = 1;
		}
		parsed = parse_layout_string(argv[i]);
		if (parsed != L_NONE) {
			return parsed;
		}
		if (strcmp(argv[i], "split") == 0) {
			return toggle_split_layout(layout, prev_split_layout, output);
		}
		// invalid layout strings are silently ignored
	}
	return L_NONE;
}

static enum sway_container_layout get_layout(int argc, char **argv,
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	// Check if assigned directly
	enum sway_container_layout parsed = parse_layout_string(argv[0]);
	if (parsed != L_NONE) {
		return parsed;
	}

	if (strcasecmp(argv[0], "default") == 0) {
		return prev_split_layout;
	}

	if (strcasecmp(argv[0], "toggle") == 0) {
		return get_layout_toggle(argc, argv, layout, prev_split_layout, output);
	}

	return L_NONE;
}

static void arrange_for_layout_change(struct sway_workspace *workspace) {
	if (root->fullscreen_global) {
		arrange_root();
	} else {
		arrange_workspace(workspace);
	}
}

static struct cmd_results *set_workspace_layout_mode(
		struct sway_workspace *workspace, enum sway_layout_mode mode) {
	if (workspace->layout_state.mode == mode) {
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	sway_layout_set_workspace_mode(workspace, mode);
	arrange_for_layout_change(workspace);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static bool is_workspace_mode_toggle(int argc, char **argv) {
	if (argc < 2 || strcasecmp(argv[0], "toggle") != 0) {
		return false;
	}
	for (int i = 1; i < argc; ++i) {
		enum sway_layout_mode mode;
		if (!sway_layout_mode_from_name(argv[i], &mode)) {
			return false;
		}
	}
	return true;
}

static enum sway_layout_mode next_workspace_mode(int argc, char **argv,
		enum sway_layout_mode current) {
	int current_index = -1;
	for (int i = 1; i < argc; ++i) {
		enum sway_layout_mode mode;
		if (sway_layout_mode_from_name(argv[i], &mode) &&
				mode == current) {
			current_index = i;
			break;
		}
	}
	int next_index = current_index == -1 ? 1 :
		current_index + 1 < argc ? current_index + 1 : 1;
	enum sway_layout_mode next = SWAY_LAYOUT_CLASSIC;
	sway_layout_mode_from_name(argv[next_index], &next);
	return next;
}

struct cmd_results *cmd_layout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "layout", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *container = config->handler_context.container;
	struct sway_workspace *workspace = config->handler_context.workspace;

	enum sway_layout_mode workspace_mode;
	if (argc == 1 &&
			sway_layout_mode_from_name(argv[0], &workspace_mode)) {
		return set_workspace_layout_mode(workspace, workspace_mode);
	}
	if (is_workspace_mode_toggle(argc, argv)) {
		enum sway_layout_mode next = next_workspace_mode(argc, argv,
			workspace->layout_state.mode);
		return set_workspace_layout_mode(workspace, next);
	}

	if (container && container_is_floating(container)) {
		return cmd_results_new(CMD_FAILURE,
				"Unable to change layout of floating windows");
	}

	// Operate on parent container, like i3.
	if (container) {
		container = container->pending.parent;
		// If parent has only a singe child operate on its parent and
		// flatten once, like i3
		if (container && container->pending.children->length == 1) {
			// Also check grandparent to avoid restricting layouts
			struct sway_container *parent = container->pending.parent;
			if (parent && parent->pending.children->length == 1) {
				struct sway_container *child = container->pending.children->items[0];
				struct sway_container *parent = container->pending.parent;
				container_replace(container, child);
				container_begin_destroy(container);
				container = parent;
			}
		}
	}

	// We could be working with a container OR a workspace. These are different
	// structures, so we set up pointers to they layouts so we can refer them in
	// an abstract way.
	enum sway_container_layout new_layout = L_NONE;
	enum sway_container_layout old_layout = L_NONE;
	if (container) {
		old_layout = container->pending.layout;
		new_layout = get_layout(argc, argv,
				container->pending.layout, container->prev_split_layout,
				container->pending.workspace->output);
	} else {
		old_layout = workspace->layout;
		new_layout = get_layout(argc, argv,
				workspace->layout, workspace->prev_split_layout,
				workspace->output);
	}
	if (new_layout == L_NONE) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	if (new_layout != old_layout ||
			(!container && workspace->layout_state.mode != SWAY_LAYOUT_CLASSIC)) {
		if (container) {
			if (old_layout != L_TABBED && old_layout != L_STACKED) {
				container->prev_split_layout = old_layout;
			}
			container->pending.layout = new_layout;
			if (workspace->layout_state.mode == SWAY_LAYOUT_DWINDLE) {
				container->dwindle_fixed_split = true;
			}
			container_update_representation(container);
		} else if (workspace->layout_state.mode == SWAY_LAYOUT_DWINDLE &&
				(new_layout == L_HORIZ || new_layout == L_VERT)) {
			enum sway_container_layout current = workspace->layout;
			if (current != L_TABBED && current != L_STACKED) {
				workspace->prev_split_layout = current;
			}
			workspace->layout = new_layout;
			workspace->layout_state.dwindle_fixed_split = true;
			workspace_update_representation(workspace);
		} else {
			if (workspace->layout_state.mode != SWAY_LAYOUT_CLASSIC) {
				sway_layout_set_workspace_mode(workspace,
					SWAY_LAYOUT_CLASSIC);
			}
			if (config->handler_context.container) {
				// i3 avoids changing workspace layouts with a new container
				// https://github.com/i3/i3/blob/3cd1c45eba6de073bc4300eebb4e1cc1a0c4479a/src/con.c#L1817
				container = workspace_wrap_children(workspace);
				container->pending.layout = new_layout;
				container_update_representation(container);
			} else {
				enum sway_container_layout current = workspace->layout;
				if (current != L_TABBED && current != L_STACKED) {
					workspace->prev_split_layout = current;
				}
				workspace->layout = new_layout;
				workspace_update_representation(workspace);
			}
		}
		arrange_for_layout_change(workspace);
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
