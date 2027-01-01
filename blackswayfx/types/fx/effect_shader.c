#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "blackswayfx/types/fx/effect_shader.h"

static uint64_t hash_bytes(uint64_t hash, const char *data, size_t len) {
	for (size_t i = 0; i < len; ++i) {
		hash ^= (unsigned char)data[i];
		hash *= 1099511628211ull;
	}
	return hash;
}

uint64_t blacksway_fx_shader_hash_source(const char *source) {
	if (!source) {
		return 0xcbf29ce484222325ull;
	}
	return hash_bytes(0xcbf29ce484222325ull, source, strlen(source));
}

bool blacksway_fx_shader_name_is_valid(const char *name) {
	if (!name || !*name) {
		return false;
	}
	size_t len = strlen(name);
	if (len >= BLACKSWAY_FX_UNIFORM_NAME_MAX) {
		return false;
	}
	for (size_t i = 0; i < len; ++i) {
		unsigned char c = (unsigned char)name[i];
		if (i == 0) {
			if (!isalpha(c) && c != '_') {
				return false;
			}
		} else if (!isalnum(c) && c != '_') {
			return false;
		}
	}
	return true;
}

bool blacksway_fx_shader_uniform_name_is_valid(const char *name) {
	if (!blacksway_fx_shader_name_is_valid(name)) {
		return false;
	}
	// Keep the built-in blacksway_* namespace reserved for the FX runtime.
	if (strncmp(name, "blacksway_", 10) == 0) {
		return false;
	}
	return true;
}

static struct blacksway_fx_shader *shader_alloc(
		enum blacksway_fx_shader_kind kind, const char *name,
		const char *source) {
	if (!blacksway_fx_shader_name_is_valid(name) || !source) {
		return NULL;
	}
	struct blacksway_fx_shader *shader = calloc(1, sizeof(*shader));
	if (!shader) {
		return NULL;
	}
	shader->name = strdup(name);
	shader->source = strdup(source);
	if (!shader->name || !shader->source) {
		free(shader->name);
		free(shader->source);
		free(shader);
		return NULL;
	}
	shader->refs = 1;
	shader->kind = kind;
	shader->hash = blacksway_fx_shader_hash_source(source);
	return shader;
}

struct blacksway_fx_shader *blacksway_fx_shader_create(
		enum blacksway_fx_shader_kind kind, const char *name,
		const char *source) {
	return shader_alloc(kind, name, source);
}

void blacksway_fx_shader_ref(struct blacksway_fx_shader *shader) {
	if (shader) {
		shader->refs++;
	}
}

void blacksway_fx_shader_unref(struct blacksway_fx_shader *shader) {
	if (!shader) {
		return;
	}
	if (--shader->refs > 0) {
		return;
	}
	free(shader->name);
	free(shader->source);
	free(shader);
}

bool blacksway_fx_shader_set_source(struct blacksway_fx_shader *shader,
		const char *source) {
	if (!shader || !source) {
		return false;
	}
	char *dup = strdup(source);
	if (!dup) {
		return false;
	}
	free(shader->source);
	shader->source = dup;
	shader->hash = blacksway_fx_shader_hash_source(source);
	return true;
}

bool blacksway_fx_shader_set_uniform(struct blacksway_fx_shader *shader,
		const struct blacksway_fx_uniform *uniform) {
	if (!shader || !uniform ||
			!blacksway_fx_shader_uniform_name_is_valid(uniform->name)) {
		return false;
	}
	for (int i = 0; i < shader->uniform_count; ++i) {
		if (strcmp(shader->uniforms[i].name, uniform->name) == 0) {
			shader->uniforms[i] = *uniform;
			return true;
		}
	}
	if (shader->uniform_count >= BLACKSWAY_FX_MAX_UNIFORMS) {
		return false;
	}
	shader->uniforms[shader->uniform_count++] = *uniform;
	return true;
}
