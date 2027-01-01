#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "list.h"
#include "log.h"
#include "stringop.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/layer_criteria.h"
#include "util.h"

#define LAYER_CRITERIA_MAX_CORNER_RADIUS 500

static struct layer_criteria *layer_criteria_for_namespace_private(
		const char *namespace, int *index) {
	*index = -1;
	if (!config->layer_criteria) {
		return NULL;
	}
	for (int i = 0; i < config->layer_criteria->length; ++i) {
		struct layer_criteria *existing = config->layer_criteria->items[i];
		if (strcmp(namespace, existing->namespace) == 0) {
			*index = i;
			return existing;
		}
	}
	return NULL;
}

static void init_criteria_effects(struct layer_criteria *criteria) {
	criteria->corner_radius = 0;
	criteria->blur_enabled = false;
	criteria->blur_xray = false;
	criteria->blur_ignore_transparent = false;
	criteria->shadow_enabled = false;
}

static void copy_criteria_effects(struct layer_criteria *dst,
		const struct layer_criteria *src) {
	dst->corner_radius = src->corner_radius;
	dst->blur_enabled = src->blur_enabled;
	dst->blur_xray = src->blur_xray;
	dst->blur_ignore_transparent = src->blur_ignore_transparent;
	dst->shadow_enabled = src->shadow_enabled;
}

static bool parse_bool_arg(int argc, char **argv, const char *effect,
		bool current, bool *out) {
	if (argc < 2) {
		sway_log(SWAY_ERROR, "layer_effects %s requires a boolean argument",
			effect);
		return false;
	}
	*out = parse_boolean(argv[1], current);
	return true;
}

static bool parse_radius_arg(int argc, char **argv, int *out) {
	if (argc < 2) {
		sway_log(SWAY_ERROR,
			"layer_effects corner_radius requires a value");
		return false;
	}
	errno = 0;
	char *end;
	long value = strtol(argv[1], &end, 10);
	if (errno != 0 || argv[1][0] == '\0' || *end != '\0' ||
			value < 0 || value > LAYER_CRITERIA_MAX_CORNER_RADIUS) {
		sway_log(SWAY_ERROR,
			"Invalid layer_effects corner_radius size! Got \"%s\"",
			argv[1]);
		return false;
	}
	*out = (int)value;
	return true;
}

static bool layer_criteria_parse(struct layer_criteria *criteria,
		const char *cmdlist) {
	char *head = strdup(cmdlist);
	if (!head) {
		sway_log(SWAY_ERROR, "Unable to allocate layer effects command");
		return false;
	}
	char *cursor = head;
	char matched_delim = ';';
	bool ok = true;

	while (cursor && *cursor) {
		char *cmd = argsep(&cursor, ";,", &matched_delim);
		if (!cmd) {
			break;
		}
		while (isspace((unsigned char)*cmd)) {
			cmd++;
		}
		size_t len = strlen(cmd);
		while (len > 0 && isspace((unsigned char)cmd[len - 1])) {
			cmd[--len] = '\0';
		}
		if (len == 0) {
			continue;
		}

		sway_log(SWAY_INFO, "Handling layer effect '%s'", cmd);
		int argc = 0;
		char **argv = split_args(cmd, &argc);
		if (!argv || argc == 0) {
			free_argv(argc, argv);
			continue;
		}

		if (strcmp(argv[0], "reset") == 0) {
			init_criteria_effects(criteria);
		} else if (strcmp(argv[0], "blur") == 0) {
			ok = parse_bool_arg(argc, argv, "blur",
				criteria->blur_enabled, &criteria->blur_enabled);
		} else if (strcmp(argv[0], "blur_xray") == 0) {
			ok = parse_bool_arg(argc, argv, "blur_xray",
				criteria->blur_xray, &criteria->blur_xray);
		} else if (strcmp(argv[0], "blur_ignore_transparent") == 0) {
			ok = parse_bool_arg(argc, argv, "blur_ignore_transparent",
				criteria->blur_ignore_transparent,
				&criteria->blur_ignore_transparent);
		} else if (strcmp(argv[0], "shadows") == 0) {
			ok = parse_bool_arg(argc, argv, "shadows",
				criteria->shadow_enabled, &criteria->shadow_enabled);
		} else if (strcmp(argv[0], "corner_radius") == 0) {
			ok = parse_radius_arg(argc, argv, &criteria->corner_radius);
		} else {
			sway_log(SWAY_ERROR, "Invalid layer_effects effect! Got \"%s\"",
				cmd);
			ok = false;
		}
		free_argv(argc, argv);
		if (!ok) {
			break;
		}
	}

	free(head);
	return ok;
}

struct layer_criteria *layer_criteria_add(const char *namespace,
		const char *cmdlist) {
	struct layer_criteria *criteria = calloc(1, sizeof(*criteria));
	if (!criteria) {
		sway_log(SWAY_ERROR, "Could not allocate new layer_criteria");
		return NULL;
	}
	init_criteria_effects(criteria);

	int existing_index;
	struct layer_criteria *existing =
		layer_criteria_for_namespace_private(namespace, &existing_index);
	if (existing) {
		copy_criteria_effects(criteria, existing);
	}

	criteria->namespace = strdup(namespace);
	criteria->cmdlist = strdup(cmdlist);
	if (!criteria->namespace || !criteria->cmdlist) {
		layer_criteria_destroy(criteria);
		return NULL;
	}

	if (!layer_criteria_parse(criteria, cmdlist)) {
		layer_criteria_destroy(criteria);
		return NULL;
	}

	if (existing) {
		list_del(config->layer_criteria, existing_index);
		layer_criteria_destroy(existing);
	}
	list_add(config->layer_criteria, criteria);
	return criteria;
}

struct layer_criteria *layer_criteria_for_namespace(const char *namespace) {
	int index;
	return layer_criteria_for_namespace_private(namespace, &index);
}

void layer_criteria_destroy(struct layer_criteria *criteria) {
	if (!criteria) {
		return;
	}
	free(criteria->namespace);
	free(criteria->cmdlist);
	free(criteria);
}
