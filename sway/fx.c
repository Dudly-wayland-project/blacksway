#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "log.h"
#include "sway/config.h"
#include "sway/fx.h"
#include "sway/server.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/scene_descriptor.h"

struct blacksway_fx_shader *sway_fx_shader_find(const char *name) {
	if (!config || !config->fx_shaders || !name) {
		return NULL;
	}
	for (int i = 0; i < config->fx_shaders->length; ++i) {
		struct blacksway_fx_shader *shader = config->fx_shaders->items[i];
		if (strcmp(shader->name, name) == 0) {
			return shader;
		}
	}
	return NULL;
}

static char *expand_home_path(const char *path) {
	if (!path) {
		return NULL;
	}
	if (path[0] == '~' && path[1] == '/') {
		const char *home = getenv("HOME");
		if (!home || !*home) {
			sway_log(SWAY_ERROR, "fx_shader: cannot expand '~': HOME is unset");
			return NULL;
		}
		size_t len = strlen(home) + strlen(path) + 1;
		char *out = malloc(len);
		if (!out) {
			return NULL;
		}
		snprintf(out, len, "%s%s", home, path + 1);
		return out;
	}
	if (path[0] == '~') {
		sway_log(SWAY_ERROR, "fx_shader: unsupported '~' path '%s'", path);
		return NULL;
	}
	if (path[0] == '/' || path[0] == '.' || !config || !config->reading ||
			!config->current_config_path) {
		return strdup(path);
	}
	char *config_dup = strdup(config->current_config_path);
	if (!config_dup) {
		return NULL;
	}
	char *dir = dirname(config_dup);
	size_t len = strlen(dir) + strlen(path) + 2;
	char *out = malloc(len);
	if (out) {
		snprintf(out, len, "%s/%s", dir, path);
	}
	free(config_dup);
	return out;
}

static char *read_shader_source(const char *path, const char *name) {
	char *full = expand_home_path(path);
	if (!full) {
		return NULL;
	}
	FILE *f = fopen(full, "rb");
	if (!f) {
		sway_log(SWAY_ERROR, "fx_shader '%s': unable to open '%s': %s",
			name, full, strerror(errno));
		free(full);
		return NULL;
	}
	struct stat st;
	if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
		sway_log(SWAY_ERROR, "fx_shader '%s': '%s' is not a regular file",
			name, full);
		fclose(f);
		free(full);
		return NULL;
	}
	if (st.st_size < 0 ||
			(uint64_t)st.st_size > BLACKSWAY_FX_MAX_SHADER_SIZE) {
		sway_log(SWAY_ERROR,
			"fx_shader '%s': '%s' exceeds the %u byte limit",
			name, full, BLACKSWAY_FX_MAX_SHADER_SIZE);
		fclose(f);
		free(full);
		return NULL;
	}
	size_t size = (size_t)st.st_size;
	char *source = malloc(size + 1);
	if (!source) {
		fclose(f);
		free(full);
		return NULL;
	}
	size_t got = fread(source, 1, size, f);
	bool read_error = ferror(f);
	fclose(f);
	if (got != size || read_error) {
		sway_log(SWAY_ERROR, "fx_shader '%s': failed to read '%s'",
			name, full);
		free(source);
		free(full);
		return NULL;
	}
	source[size] = '\0';
	if (memchr(source, '\0', size) != NULL) {
		sway_log(SWAY_ERROR,
			"fx_shader '%s': '%s' contains NUL bytes", name, full);
		free(source);
		free(full);
		return NULL;
	}
	free(full);
	return source;
}

static void mark_iterator(struct sway_container *con, void *data) {
	struct blacksway_fx_shader *shader = data;
	if (con->window_effect == shader && con->effect) {
		blacksway_scene_effect_invalidate(con->effect);
	}
}

void sway_fx_mark_shader_containers_dirty(struct blacksway_fx_shader *shader) {
	if (root) {
		root_for_each_container(mark_iterator, shader);
	}
}

struct blacksway_fx_shader *sway_fx_shader_register(
		enum blacksway_fx_shader_kind kind, const char *name,
		const char *path) {
	if (!config || !config->fx_shaders ||
			!blacksway_fx_shader_name_is_valid(name) || !path || !*path) {
		return NULL;
	}
	struct blacksway_fx_shader *existing = sway_fx_shader_find(name);
	if (existing && existing->kind != kind) {
		sway_log(SWAY_ERROR,
			"fx_shader: name '%s' is already used by another shader kind",
			name);
		return NULL;
	}

	char *source = read_shader_source(path, name);
	bool read_failed = source == NULL;
	if (read_failed) {
		source = strdup("");
		if (!source) {
			return NULL;
		}
	}

	struct blacksway_fx_shader *shader = existing;
	if (shader) {
		if (!blacksway_fx_shader_set_source(shader, source)) {
			free(source);
			return NULL;
		}
	} else {
		shader = blacksway_fx_shader_create(kind, name, source);
		if (!shader) {
			free(source);
			return NULL;
		}
		list_add(config->fx_shaders, shader);
	}
	free(source);

	if (!read_failed && server.renderer != NULL) {
		blacksway_fx_renderer_precompile_shader(server.renderer, shader);
	}
	sway_fx_mark_shader_containers_dirty(shader);
	return shader;
}

bool sway_fx_set_uniform(const char *shader_name,
		const struct blacksway_fx_uniform *uniform) {
	struct blacksway_fx_shader *shader = sway_fx_shader_find(shader_name);
	if (!shader) {
		return false;
	}
	if (!blacksway_fx_shader_set_uniform(shader, uniform)) {
		return false;
	}
	sway_fx_mark_shader_containers_dirty(shader);
	return true;
}


void sway_fx_update_popups(struct sway_container *con) {
	if (!root || !root->layers.popup || !con || !con->effect) {
		return;
	}
	struct blacksway_scene_node *node;
	wl_list_for_each(node, &root->layers.popup->children, link) {
		struct sway_popup_desc *desc = scene_descriptor_try_get(node,
			SWAY_SCENE_DESC_POPUP);
		if (!desc || !desc->view || desc->view->container != con) {
			continue;
		}
		if (con->window_effect_include_popups) {
			blacksway_scene_effect_add_extra(con->effect, node,
				BLACKSWAY_SCENE_EFFECT_PART_POPUPS);
		} else {
			blacksway_scene_effect_remove_extra(con->effect, node);
		}
	}
}
