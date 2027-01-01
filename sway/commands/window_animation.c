#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/animation.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/fx.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "util.h"

enum animation_target {
	ANIM_TARGET_OPEN,
	ANIM_TARGET_CLOSE,
	ANIM_TARGET_MOVE,
	ANIM_TARGET_RESIZE,
	ANIM_TARGET_SCRATCHPAD,
	ANIM_TARGET_WORKSPACE,
	ANIM_TARGET_LAYER,
};

enum animation_field {
	ANIM_FIELD_ENABLED,
	ANIM_FIELD_STYLE,
	ANIM_FIELD_SCALE,
	ANIM_FIELD_DURATION,
	ANIM_FIELD_CURVE,
	ANIM_FIELD_SHADER,
};

struct animation_apply_data {
	enum animation_target target;
	enum animation_field field;
};

static struct sway_animation_config *config_animation_config(
		enum animation_target target) {
	switch (target) {
	case ANIM_TARGET_OPEN:
		return &config->window_animation_open;
	case ANIM_TARGET_CLOSE:
		return &config->window_animation_close;
	case ANIM_TARGET_MOVE:
		return &config->window_animation_move;
	case ANIM_TARGET_RESIZE:
		return &config->window_animation_resize;
	case ANIM_TARGET_SCRATCHPAD:
		return &config->window_animation_scratchpad;
	case ANIM_TARGET_WORKSPACE:
		return &config->window_animation_workspace;
	case ANIM_TARGET_LAYER:
		return &config->window_animation_layer;
	}
	return NULL;
}

static struct sway_animation_config *container_animation_config(
		struct sway_container *con, enum animation_target target) {
	if (!con) {
		return NULL;
	}
	switch (target) {
	case ANIM_TARGET_OPEN:
		return &con->window_animation_open;
	case ANIM_TARGET_CLOSE:
		return &con->window_animation_close;
	case ANIM_TARGET_MOVE:
		return &con->window_animation_move;
	case ANIM_TARGET_RESIZE:
		return &con->window_animation_resize;
	case ANIM_TARGET_SCRATCHPAD:
		return &con->window_animation_scratchpad;
	case ANIM_TARGET_WORKSPACE:
	case ANIM_TARGET_LAYER:
		return NULL;
	}
	return NULL;
}

static bool target_is_per_window(enum animation_target target) {
	return target != ANIM_TARGET_WORKSPACE &&
		target != ANIM_TARGET_LAYER;
}

static void apply_field_iterator(struct sway_container *con, void *data) {
	struct animation_apply_data *apply = data;
	if (!target_is_per_window(apply->target)) {
		return;
	}
	struct sway_animation_config *cfg =
		container_animation_config(con, apply->target);
	const struct sway_animation_config *src =
		config_animation_config(apply->target);
	if (!cfg || !src) {
		return;
	}
	switch (apply->field) {
	case ANIM_FIELD_ENABLED:
		cfg->enabled = src->enabled;
		break;
	case ANIM_FIELD_STYLE:
		cfg->style = src->style;
		break;
	case ANIM_FIELD_SCALE:
		cfg->scale = src->scale;
		break;
	case ANIM_FIELD_DURATION:
		cfg->duration_ms = src->duration_ms;
		break;
	case ANIM_FIELD_CURVE:
		cfg->curve = src->curve;
		break;
	case ANIM_FIELD_SHADER:
		sway_animation_config_set_shader(cfg, src->shader);
		break;
	}
}

static void apply_global(enum animation_target target,
		enum animation_field field) {
	if (!target_is_per_window(target)) {
		return;
	}
	struct animation_apply_data data = {
		.target = target,
		.field = field,
	};
	root_for_each_container(apply_field_iterator, &data);
}

struct cmd_results *cmd_window_animation(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "window_animation",
			EXPECTED_AT_LEAST, 3);
	if (error) {
		return error;
	}
	enum animation_target target;
	if (strcmp(argv[0], "open") == 0) {
		target = ANIM_TARGET_OPEN;
	} else if (strcmp(argv[0], "close") == 0) {
		target = ANIM_TARGET_CLOSE;
	} else if (strcmp(argv[0], "move") == 0) {
		target = ANIM_TARGET_MOVE;
	} else if (strcmp(argv[0], "resize") == 0) {
		target = ANIM_TARGET_RESIZE;
	} else if (strcmp(argv[0], "scratchpad") == 0) {
		target = ANIM_TARGET_SCRATCHPAD;
	} else if (strcmp(argv[0], "workspace") == 0) {
		target = ANIM_TARGET_WORKSPACE;
	} else if (strcmp(argv[0], "layer") == 0) {
		target = ANIM_TARGET_LAYER;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Invalid window_animation target '%s'", argv[0]);
	}
	if (argc != 3) {
		return cmd_results_new(CMD_INVALID,
			"window_animation %s %s expects one value",
			argv[0], argv[1]);
	}

	struct sway_container *con = config->handler_context.container;
	struct sway_animation_config *target_cfg =
		container_animation_config(con, target);
	if (!target_cfg) {
		target_cfg = config_animation_config(target);
	}

	enum animation_field field;
	if (strcmp(argv[1], "enabled") == 0) {
		field = ANIM_FIELD_ENABLED;
		target_cfg->enabled = parse_boolean(argv[2],
			target_cfg->enabled);
	} else if (strcmp(argv[1], "style") == 0) {
		field = ANIM_FIELD_STYLE;
		if (!sway_animation_parse_style(argv[2], &target_cfg->style)) {
			return cmd_results_new(CMD_INVALID,
				"Invalid animation style '%s'", argv[2]);
		}
	} else if (strcmp(argv[1], "scale") == 0) {
		field = ANIM_FIELD_SCALE;
		float value = parse_float(argv[2]);
		if (isnan(value) || isinf(value) || value < 0.0f ||
				value > 1.0f) {
			return cmd_results_new(CMD_INVALID,
				"Invalid animation scale '%s' (expected 0..1)",
				argv[2]);
		}
		target_cfg->scale = value;
	} else if (strcmp(argv[1], "duration_ms") == 0) {
		field = ANIM_FIELD_DURATION;
		errno = 0;
		char *end = NULL;
		long value = strtol(argv[2], &end, 10);
		if (errno != 0 || argv[2][0] == '\0' || !end || *end != '\0' ||
				value < 1 || value > 10000) {
			return cmd_results_new(CMD_INVALID,
				"Invalid animation duration_ms '%s'", argv[2]);
		}
		target_cfg->duration_ms = (int)value;
	} else if (strcmp(argv[1], "curve") == 0) {
		field = ANIM_FIELD_CURVE;
		if (!sway_animation_parse_curve(argv[2],
				&target_cfg->curve)) {
			return cmd_results_new(CMD_INVALID,
				"Invalid animation curve '%s'", argv[2]);
		}
	} else if (strcmp(argv[1], "shader") == 0) {
		field = ANIM_FIELD_SHADER;
		struct blacksway_fx_shader *shader = NULL;
		if (strcasecmp(argv[2], "off") != 0) {
			shader = sway_fx_shader_find(argv[2]);
			if (!shader) {
				return cmd_results_new(CMD_FAILURE,
					"Unknown fx_shader '%s'", argv[2]);
			}
			if (shader->kind != BLACKSWAY_FX_SHADER_ANIMATION) {
				return cmd_results_new(CMD_FAILURE,
					"fx_shader '%s' is not an animation shader",
					argv[2]);
			}
		}
		sway_animation_config_set_shader(target_cfg, shader);
	} else {
		return cmd_results_new(CMD_INVALID,
			"Unknown window_animation property '%s'", argv[1]);
	}

	if (!container_animation_config(con, target)) {
		apply_global(target, field);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
