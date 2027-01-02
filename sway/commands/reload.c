#include <string.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/config_watcher.h"
#include "sway/ipc-server.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/view.h"
#include "list.h"
#include "log.h"

static struct wl_event_source *reload_idle;

static void title_bar_update_iterator(struct sway_container *con, void *data) {
	container_update_title_bar(con);
}

static void do_reload(void *data) {
	reload_idle = NULL;
	// store bar ids to check against new bars for barconfig_update events
	list_t *bar_ids = create_list();
	for (int i = 0; i < config->bars->length; ++i) {
		struct bar_config *bar = config->bars->items[i];
		list_add(bar_ids, strdup(bar->id));
	}

	const char *path = NULL;
	if (config->user_config_path) {
		path = config->current_config_path;
	}

	if (!load_main_config(path, true, false)) {
		sway_log(SWAY_ERROR, "Error(s) reloading config");
		list_free_items_and_destroy(bar_ids);
		return;
	}

	sway_config_watcher_refresh();

	ipc_event_workspace(NULL, NULL, "reload");

	load_swaybars();

	for (int i = 0; i < config->bars->length; ++i) {
		struct bar_config *bar = config->bars->items[i];
		for (int j = 0; j < bar_ids->length; ++j) {
			if (strcmp(bar->id, bar_ids->items[j]) == 0) {
				ipc_event_barconfig_update(bar);
				break;
			}
		}
	}
	list_free_items_and_destroy(bar_ids);

	root_for_each_container(title_bar_update_iterator, NULL);

	arrange_root();
}

bool sway_config_reload_request(void) {
	if (reload_idle) {
		return true;
	}

	const char *path = NULL;
	if (config->user_config_path) {
		path = config->current_config_path;
	}

	if (!load_main_config(path, true, true)) {
		return false;
	}

	// The reload command frees a lot of stuff, so to avoid use-after-frees
	// we schedule the reload to happen using an idle event.
	reload_idle = wl_event_loop_add_idle(server.wl_event_loop, do_reload, NULL);
	if (!reload_idle) {
		sway_log(SWAY_ERROR, "Unable to schedule config reload");
		return false;
	}
	return true;
}

struct cmd_results *cmd_reload(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "reload", EXPECTED_EQUAL_TO, 0))) {
		return error;
	}

	if (!sway_config_reload_request()) {
		return cmd_results_new(CMD_FAILURE, "Error(s) reloading config.");
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
