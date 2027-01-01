#ifndef BLACKSWAYFX_TYPES_FX_EFFECT_SHADER_H
#define BLACKSWAYFX_TYPES_FX_EFFECT_SHADER_H

#include <stdbool.h>
#include <stdint.h>

struct wlr_renderer;

#define BLACKSWAY_FX_MAX_UNIFORMS 32
#define BLACKSWAY_FX_UNIFORM_NAME_MAX 64
#define BLACKSWAY_FX_MAX_SHADER_SIZE (256u * 1024u)

enum blacksway_fx_shader_kind {
	BLACKSWAY_FX_SHADER_WINDOW,
	BLACKSWAY_FX_SHADER_ANIMATION,
};

enum blacksway_fx_uniform_type {
	BLACKSWAY_FX_UNIFORM_FLOAT,
	BLACKSWAY_FX_UNIFORM_VEC2,
	BLACKSWAY_FX_UNIFORM_VEC3,
	BLACKSWAY_FX_UNIFORM_VEC4,
	BLACKSWAY_FX_UNIFORM_INT,
	BLACKSWAY_FX_UNIFORM_BOOL,
};

struct blacksway_fx_uniform {
	char name[BLACKSWAY_FX_UNIFORM_NAME_MAX];
	enum blacksway_fx_uniform_type type;
	union {
		float f[4];
		int i;
		bool b;
	} value;
};

struct blacksway_fx_shader {
	int refs;
	enum blacksway_fx_shader_kind kind;
	char *name;
	char *source;
	uint64_t hash;
	int uniform_count;
	struct blacksway_fx_uniform uniforms[BLACKSWAY_FX_MAX_UNIFORMS];
};

struct blacksway_fx_shader *blacksway_fx_shader_create(
	enum blacksway_fx_shader_kind kind, const char *name, const char *source);
void blacksway_fx_shader_ref(struct blacksway_fx_shader *shader);
void blacksway_fx_shader_unref(struct blacksway_fx_shader *shader);
bool blacksway_fx_shader_set_source(struct blacksway_fx_shader *shader,
		const char *source);
bool blacksway_fx_shader_set_uniform(struct blacksway_fx_shader *shader,
		const struct blacksway_fx_uniform *uniform);
bool blacksway_fx_shader_name_is_valid(const char *name);
bool blacksway_fx_shader_uniform_name_is_valid(const char *name);
uint64_t blacksway_fx_shader_hash_source(const char *source);

/**
 * Compile and cache the shader for the given renderer ahead of first use.
 * Compilation failures are logged and leave the shader in a failed state; the
 * renderer falls back to normal rendering for effects using it.
 */
bool blacksway_fx_renderer_precompile_shader(struct wlr_renderer *renderer,
		const struct blacksway_fx_shader *shader);

#endif
