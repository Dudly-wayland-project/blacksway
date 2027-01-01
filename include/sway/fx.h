#ifndef _SWAY_FX_H
#define _SWAY_FX_H

#include <stdbool.h>
#include "blackswayfx/types/fx/effect_shader.h"

enum sway_window_effect_scope {
	SWAY_WINDOW_EFFECT_SCOPE_CONTENT,
	SWAY_WINDOW_EFFECT_SCOPE_ALL,
};

struct blacksway_fx_shader *sway_fx_shader_find(const char *name);
struct blacksway_fx_shader *sway_fx_shader_register(
		enum blacksway_fx_shader_kind kind, const char *name,
		const char *path);
bool sway_fx_set_uniform(const char *shader_name,
		const struct blacksway_fx_uniform *uniform);
void sway_fx_mark_shader_containers_dirty(struct blacksway_fx_shader *shader);

struct sway_container;
void sway_fx_update_popups(struct sway_container *con);

#endif
