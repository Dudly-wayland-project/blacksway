#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/fx.h"
#include "util.h"

static bool parse_uniform_type(const char *name,
		enum blacksway_fx_uniform_type *type, int *count) {
	if (strcmp(name, "float") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_FLOAT;
		*count = 1;
	} else if (strcmp(name, "vec2") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_VEC2;
		*count = 2;
	} else if (strcmp(name, "vec3") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_VEC3;
		*count = 3;
	} else if (strcmp(name, "vec4") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_VEC4;
		*count = 4;
	} else if (strcmp(name, "int") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_INT;
		*count = 1;
	} else if (strcmp(name, "bool") == 0) {
		*type = BLACKSWAY_FX_UNIFORM_BOOL;
		*count = 1;
	} else {
		return false;
	}
	return true;
}

static bool parse_bool_uniform(const char *value, bool *out) {
	if (strcasecmp(value, "true") == 0 ||
			strcasecmp(value, "yes") == 0 ||
			strcasecmp(value, "on") == 0 ||
			strcasecmp(value, "enable") == 0 ||
			strcasecmp(value, "1") == 0) {
		*out = true;
		return true;
	}
	if (strcasecmp(value, "false") == 0 ||
			strcasecmp(value, "no") == 0 ||
			strcasecmp(value, "off") == 0 ||
			strcasecmp(value, "disable") == 0 ||
			strcasecmp(value, "0") == 0) {
		*out = false;
		return true;
	}
	return false;
}

struct cmd_results *cmd_fx_uniform(int argc, char **argv) {
	struct cmd_results *error = checkarg(argc, "fx_uniform",
			EXPECTED_AT_LEAST, 4);
	if (error) {
		return error;
	}

	const char *shader_name = argv[0];
	const char *uniform_name = argv[1];
	enum blacksway_fx_uniform_type type;
	int expected_values = 0;
	if (!parse_uniform_type(argv[2], &type, &expected_values)) {
		return cmd_results_new(CMD_INVALID,
			"Invalid fx_uniform type '%s'", argv[2]);
	}
	if (argc - 3 != expected_values) {
		return cmd_results_new(CMD_INVALID,
			"fx_uniform type '%s' expects %d value%s, got %d",
			argv[2], expected_values, expected_values == 1 ? "" : "s",
			argc - 3);
	}
	if (!blacksway_fx_shader_uniform_name_is_valid(uniform_name)) {
		return cmd_results_new(CMD_INVALID,
			"Invalid fx_uniform name '%s'", uniform_name);
	}

	struct blacksway_fx_uniform uniform = {0};
	snprintf(uniform.name, sizeof(uniform.name), "%s", uniform_name);
	uniform.type = type;

	if (type == BLACKSWAY_FX_UNIFORM_FLOAT ||
			type == BLACKSWAY_FX_UNIFORM_VEC2 ||
			type == BLACKSWAY_FX_UNIFORM_VEC3 ||
			type == BLACKSWAY_FX_UNIFORM_VEC4) {
		for (int i = 0; i < expected_values; ++i) {
			float value = parse_float(argv[3 + i]);
			if (isnan(value) || isinf(value)) {
				return cmd_results_new(CMD_INVALID,
					"Invalid float value '%s'", argv[3 + i]);
			}
			uniform.value.f[i] = value;
		}
	} else if (type == BLACKSWAY_FX_UNIFORM_INT) {
		errno = 0;
		char *end = NULL;
		long value = strtol(argv[3], &end, 10);
		if (errno != 0 || argv[3][0] == '\0' || !end || *end != '\0' ||
				value < INT_MIN || value > INT_MAX) {
			return cmd_results_new(CMD_INVALID,
				"Invalid int value '%s'", argv[3]);
		}
		uniform.value.i = (int)value;
	} else {
		bool value = false;
		if (!parse_bool_uniform(argv[3], &value)) {
			return cmd_results_new(CMD_INVALID,
				"Invalid bool value '%s'", argv[3]);
		}
		uniform.value.b = value;
	}

	if (!sway_fx_set_uniform(shader_name, &uniform)) {
		if (!sway_fx_shader_find(shader_name)) {
			return cmd_results_new(CMD_FAILURE,
				"Unknown fx_shader '%s'", shader_name);
		}
		return cmd_results_new(CMD_FAILURE,
			"Unable to set uniform '%s' (limit %d uniforms per shader)",
			uniform_name, BLACKSWAY_FX_MAX_UNIFORMS);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
