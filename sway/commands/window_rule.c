#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/criteria.h"
#include "list.h"
#include "log.h"
#include "stringop.h"
#include "util.h"

static bool parse_number(const char *str, double *out) {
	errno = 0;
	char *end = NULL;
	double value = strtod(str, &end);
	if (errno != 0 || str[0] == '\0' || !end || *end != '\0' ||
			!isfinite(value)) {
		return false;
	}
	*out = value;
	return true;
}

static struct cmd_results *rule_bool(struct criteria *criteria,
		int argc, char **argv) {
	if (argc != 3) {
		return cmd_results_new(CMD_INVALID,
			"window_rule %s expects yes|no", argv[1]);
	}
	bool current = criteria->window_rule_bool;
	criteria->window_rule_bool = parse_boolean(argv[2], current);
	return NULL;
}

struct cmd_results *cmd_window_rule(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "window_rule",
		EXPECTED_AT_LEAST, 3);
	if (error) {
		return error;
	}
	char *err_str = NULL;
	struct criteria *criteria = criteria_parse(argv[0], &err_str);
	if (!criteria) {
		struct cmd_results *result = cmd_results_new(CMD_INVALID,
			"%s", err_str ? err_str : "Invalid criteria");
		free(err_str);
		return result;
	}
	criteria->type = CT_WINDOW_RULE;

	const char *property = argv[1];
	if (strcmp(property, "default_floating") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_FLOATING;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_fullscreen") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_FULLSCREEN;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_maximize") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_MAXIMIZE;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_sticky") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_STICKY;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_focused") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_FOCUSED;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_scratchpad") == 0) {
		criteria->window_rule_property = WINDOW_RULE_DEFAULT_SCRATCHPAD;
		error = rule_bool(criteria, argc, argv);
	} else if (strcmp(property, "default_floating_size") == 0 ||
			strcmp(property, "default_floating_size_relative") == 0) {
		bool relative = strcmp(property,
			"default_floating_size_relative") == 0;
		if (argc != 4) {
			error = cmd_results_new(CMD_INVALID,
				"window_rule %s expects <width> <height>", property);
		} else {
			double width, height;
			if (!parse_number(argv[2], &width) ||
					!parse_number(argv[3], &height) ||
					width <= 0 || height <= 0 ||
					(relative && (width > 1.0 || height > 1.0)) ||
					(!relative && (width > 100000 || height > 100000))) {
				error = cmd_results_new(CMD_INVALID,
					"Invalid %s values '%s' '%s'",
					property, argv[2], argv[3]);
			} else {
				criteria->window_rule_property = relative ?
					WINDOW_RULE_DEFAULT_FLOATING_SIZE_RELATIVE :
					WINDOW_RULE_DEFAULT_FLOATING_SIZE;
				criteria->window_rule_value1 = width;
				criteria->window_rule_value2 = height;
			}
		}
	} else if (strcmp(property, "default_position") == 0) {
		if (argc != 3 ||
				(strcmp(argv[2], "center") != 0 &&
				 strcmp(argv[2], "cursor") != 0)) {
			error = cmd_results_new(CMD_INVALID,
				"Expected 'window_rule <criteria> default_position "
				"center|cursor'");
		} else {
			criteria->window_rule_property = WINDOW_RULE_DEFAULT_POSITION;
			criteria->window_rule_position =
				strcmp(argv[2], "cursor") == 0 ?
				WINDOW_RULE_POSITION_CURSOR :
				WINDOW_RULE_POSITION_CENTER;
		}
	} else if (strcmp(property, "default_workspace") == 0 ||
			strcmp(property, "default_output") == 0) {
		if (argc < 3) {
			error = cmd_results_new(CMD_INVALID,
				"window_rule %s expects a name", property);
		} else {
			char *value = join_args(argv + 2, argc - 2);
			if (!value || value[0] == '\0') {
				free(value);
				error = cmd_results_new(CMD_INVALID,
					"window_rule %s expects a name", property);
			} else {
				criteria->window_rule_property =
					strcmp(property, "default_workspace") == 0 ?
					WINDOW_RULE_DEFAULT_WORKSPACE :
					WINDOW_RULE_DEFAULT_OUTPUT;
				criteria->window_rule_string = value;
			}
		}
	} else if (strcmp(property, "default_scrolling_extent") == 0) {
		double extent;
		if (argc != 3 || !parse_number(argv[2], &extent) ||
				extent < 0.1 || extent > 4.0) {
			error = cmd_results_new(CMD_INVALID,
				"Invalid default_scrolling_extent '%s' "
				"(expected 0.1..4.0)", argc > 2 ? argv[2] : "");
		} else {
			criteria->window_rule_property =
				WINDOW_RULE_DEFAULT_SCROLLING_EXTENT;
			criteria->window_rule_value1 = extent;
		}
	} else {
		error = cmd_results_new(CMD_INVALID,
			"Unknown window_rule property '%s'", property);
	}

	if (error) {
		criteria_destroy(criteria);
		return error;
	}
	list_add(config->criteria, criteria);
	return cmd_results_new(CMD_SUCCESS, NULL);
}
