#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/input/seat.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"

struct cmd_results *cmd_scrolling_tab(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "scrolling_tab",
		EXPECTED_EQUAL_TO, 1);
	if (error) {
		return error;
	}
	bool next;
	if (strcasecmp(argv[0], "next") == 0) {
		next = true;
	} else if (strcasecmp(argv[0], "prev") == 0) {
		next = false;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'scrolling_tab next|prev'");
	}
	struct sway_container *container = config->handler_context.container;
	struct sway_workspace *workspace = config->handler_context.workspace;
	struct sway_seat *seat = config->handler_context.seat;
	if (!container || !workspace || !seat) {
		return cmd_results_new(CMD_FAILURE,
			"scrolling_tab requires a scrolling window");
	}
	struct sway_container *column = container;
	while (column->pending.parent) {
		column = column->pending.parent;
	}
	if (column->view || column->pending.layout != L_TABBED ||
			!column->pending.children ||
			column->pending.children->length < 2) {
		return cmd_results_new(CMD_FAILURE,
			"No focused tab group in the scrolling column");
	}
	struct sway_container *current = container;
	while (current->pending.parent && current->pending.parent != column) {
		current = current->pending.parent;
	}
	int index = list_find(column->pending.children, current);
	if (index < 0) {
		return cmd_results_new(CMD_FAILURE, "No focused tab found");
	}
	int count = column->pending.children->length;
	int target = index + (next ? 1 : -1);
	if (target < 0) {
		target = count - 1;
	} else if (target >= count) {
		target = 0;
	}
	struct sway_container *tab = column->pending.children->items[target];
	struct sway_container *view = seat_get_focus_inactive_view(seat,
		&tab->node);
	if (view) {
		seat_set_focus_container(seat, view);
	}
	node_set_dirty(&column->node);
	transaction_commit_dirty();
	return cmd_results_new(CMD_SUCCESS, NULL);
}
