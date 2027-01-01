#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/render/interface.h>
#include <wlr/util/log.h>
#include "render/egl.h"
#include "render/fx_renderer/shaders.h"
#include "render/fx_renderer/fx_renderer.h"
#include "blackswayfx/types/fx/effect_shader.h"
#include "common_vert_src.h"

static bool compile_shader_with_log(GLenum type, const char *src,
		const char *debug_name, GLuint *out) {
	GLuint shader = glCreateShader(type);
	if (!shader) {
		return false;
	}
	glShaderSource(shader, 1, &src, NULL);
	glCompileShader(shader);
	GLint ok = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (ok != GL_TRUE) {
		GLint len = 0;
		glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
		char *log = NULL;
		if (len > 1) {
			log = calloc(1, (size_t)len);
			if (log) {
				glGetShaderInfoLog(shader, len, NULL, log);
			}
		}
		wlr_log(WLR_ERROR, "Effect shader '%s' failed to compile: %s",
			debug_name ? debug_name : "(unnamed)", log ? log : "(no log)");
		free(log);
		glDeleteShader(shader);
		return false;
	}
	*out = shader;
	return true;
}

static GLuint link_custom_program(const char *frag_src, const char *debug_name) {
	GLuint vert = 0, frag = 0, prog = 0;
	if (!compile_shader_with_log(GL_VERTEX_SHADER, common_vert_src,
			debug_name, &vert)) {
		return 0;
	}
	if (!compile_shader_with_log(GL_FRAGMENT_SHADER, frag_src,
			debug_name, &frag)) {
		glDeleteShader(vert);
		return 0;
	}
	prog = glCreateProgram();
	if (!prog) {
		glDeleteShader(vert);
		glDeleteShader(frag);
		return 0;
	}
	glAttachShader(prog, vert);
	glAttachShader(prog, frag);
	glLinkProgram(prog);
	glDetachShader(prog, vert);
	glDetachShader(prog, frag);
	glDeleteShader(vert);
	glDeleteShader(frag);
	GLint ok = GL_FALSE;
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (ok != GL_TRUE) {
		GLint len = 0;
		glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
		char *log = NULL;
		if (len > 1) {
			log = calloc(1, (size_t)len);
			if (log) {
				glGetProgramInfoLog(prog, len, NULL, log);
			}
		}
		wlr_log(WLR_ERROR, "Effect shader '%s' failed to link: %s",
			debug_name ? debug_name : "(unnamed)", log ? log : "(no log)");
		free(log);
		glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

static char *build_fragment_source(const char *user_source,
		enum blacksway_fx_shader_kind kind) {
	static const char prefix[] =
		"#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
		"precision highp float;\n"
		"#else\n"
		"precision mediump float;\n"
		"#endif\n"
		"varying vec2 v_texcoord;\n"
		"uniform sampler2D blacksway_texture;\n"
		"uniform float alpha;\n"
		"uniform vec2 blacksway_size;\n"
		"uniform float blacksway_scale;\n"
		"uniform float blacksway_time;\n"
		"vec4 blacksway_sample(vec2 uv) {\n"
		"\treturn texture2D(blacksway_texture, uv);\n"
		"}\n";
	static const char anim_prefix[] =
		"uniform float blacksway_progress;\n"
		"uniform float blacksway_linear_progress;\n"
		"uniform float blacksway_direction;\n"
		"uniform vec4 blacksway_random_seed;\n"
		"#define blacksway_clamped_progress clamp(blacksway_progress, 0.0, 1.0)\n";
	static const char line_directive[] = "#line 1\n";
	static const char window_suffix[] =
		"\n"
		"void main() {\n"
		"\tgl_FragColor = window(v_texcoord) * alpha;\n"
		"}\n";
	static const char animation_suffix[] =
		"\n"
		"void main() {\n"
		"\tgl_FragColor = animation(v_texcoord) * alpha;\n"
		"}\n";

	size_t prefix_len = sizeof(prefix) - 1;
	size_t anim_len = kind == BLACKSWAY_FX_SHADER_ANIMATION ?
		sizeof(anim_prefix) - 1 : 0;
	size_t line_len = sizeof(line_directive) - 1;
	size_t user_len = strlen(user_source);
	size_t suffix_len = kind == BLACKSWAY_FX_SHADER_ANIMATION ?
		sizeof(animation_suffix) - 1 : sizeof(window_suffix) - 1;
	size_t total = prefix_len + anim_len + line_len + user_len +
		suffix_len + 1;
	if (total > BLACKSWAY_FX_MAX_SHADER_SIZE + 4096) {
		return NULL;
	}
	char *src = malloc(total);
	if (!src) {
		return NULL;
	}
	size_t off = 0;
	memcpy(src + off, prefix, prefix_len); off += prefix_len;
	if (anim_len > 0) {
		memcpy(src + off, anim_prefix, anim_len); off += anim_len;
	}
	memcpy(src + off, line_directive, line_len); off += line_len;
	memcpy(src + off, user_source, user_len); off += user_len;
	if (kind == BLACKSWAY_FX_SHADER_ANIMATION) {
		memcpy(src + off, animation_suffix, suffix_len);
	} else {
		memcpy(src + off, window_suffix, suffix_len);
	}
	src[total - 1] = '\0';
	return src;
}

static struct fx_custom_shader *custom_shader_compile(
		struct fx_renderer *renderer,
		const struct blacksway_fx_shader *definition) {
	struct fx_custom_shader *cs = calloc(1, sizeof(*cs));
	if (!cs) {
		return NULL;
	}
	cs->hash = definition->hash;
	cs->kind = definition->kind;
	cs->source = strdup(definition->source);
	cs->name = strdup(definition->name);
	if (!cs->source || !cs->name) {
		free(cs->source);
		free(cs->name);
		free(cs);
		return NULL;
	}
	wl_list_insert(&renderer->custom_shaders, &cs->link);

	char *frag_src = build_fragment_source(cs->source, cs->kind);
	if (!frag_src) {
		wlr_log(WLR_ERROR,
			"Effect shader '%s' is too large", cs->name);
		cs->failed = true;
		return cs;
	}
	cs->program = link_custom_program(frag_src, cs->name);
	free(frag_src);
	if (!cs->program) {
		cs->failed = true;
		return cs;
	}

	cs->proj = glGetUniformLocation(cs->program, "proj");
	cs->tex_proj = glGetUniformLocation(cs->program, "tex_proj");
	cs->tex = glGetUniformLocation(cs->program, "blacksway_texture");
	cs->alpha = glGetUniformLocation(cs->program, "alpha");
	cs->size = glGetUniformLocation(cs->program, "blacksway_size");
	cs->scale = glGetUniformLocation(cs->program, "blacksway_scale");
	cs->time = glGetUniformLocation(cs->program, "blacksway_time");
	cs->progress = glGetUniformLocation(cs->program, "blacksway_progress");
	cs->linear_progress =
		glGetUniformLocation(cs->program, "blacksway_linear_progress");
	cs->direction = glGetUniformLocation(cs->program, "blacksway_direction");
	cs->random_seed =
		glGetUniformLocation(cs->program, "blacksway_random_seed");
	cs->pos_attrib = glGetAttribLocation(cs->program, "pos");

	GLint active_count = 0;
	glGetProgramiv(cs->program, GL_ACTIVE_UNIFORMS, &active_count);
	if (active_count > FX_CUSTOM_SHADER_MAX_ACTIVE_UNIFORMS) {
		active_count = FX_CUSTOM_SHADER_MAX_ACTIVE_UNIFORMS;
	}
	for (GLint i = 0; i < active_count; ++i) {
		char name[128];
		GLsizei len = 0;
		GLint size = 0;
		GLenum type = 0;
		glGetActiveUniform(cs->program, (GLuint)i, sizeof(name),
			&len, &size, &type, name);
		if (len <= 0) {
			continue;
		}
		name[len < (GLsizei)sizeof(name) ? len : (GLsizei)sizeof(name) - 1] = '\0';
		char *bracket = strchr(name, '[');
		if (bracket) {
			*bracket = '\0';
		}
		struct fx_custom_shader_uniform *u =
			&cs->active_uniforms[cs->active_uniform_count];
		snprintf(u->name, sizeof(u->name), "%.*s",
			(int)sizeof(u->name) - 1, name);
		u->type = type;
		u->location = glGetUniformLocation(cs->program, name);
		cs->active_uniform_count++;
	}
	return cs;
}

struct fx_custom_shader *fx_custom_shader_get(struct fx_renderer *renderer,
		const struct blacksway_fx_shader *shader) {
	if (!renderer || !shader) {
		return NULL;
	}
	struct fx_custom_shader *cs;
	wl_list_for_each(cs, &renderer->custom_shaders, link) {
		if (cs->hash == shader->hash && cs->kind == shader->kind &&
				strcmp(cs->source, shader->source) == 0) {
			return cs;
		}
	}
	return custom_shader_compile(renderer, shader);
}

void fx_custom_shaders_destroy(struct fx_renderer *renderer) {
	struct fx_custom_shader *cs, *tmp;
	wl_list_for_each_safe(cs, tmp, &renderer->custom_shaders, link) {
		wl_list_remove(&cs->link);
		if (cs->program) {
			glDeleteProgram(cs->program);
		}
		free(cs->source);
		free(cs->name);
		free(cs);
	}
}

bool blacksway_fx_renderer_precompile_shader(struct wlr_renderer *renderer,
		const struct blacksway_fx_shader *shader) {
	if (!renderer || !shader) {
		return false;
	}
	if (!wlr_renderer_is_fx(renderer)) {
		wlr_log(WLR_ERROR,
			"Cannot compile effect shader '%s' with a non-FX renderer",
			shader->name);
		return false;
	}
	struct fx_renderer *fx_renderer = fx_get_renderer(renderer);
	struct wlr_egl_context prev_ctx = {0};
	if (!wlr_egl_make_current(fx_renderer->egl, &prev_ctx)) {
		return false;
	}
	struct fx_custom_shader *cs =
		fx_custom_shader_get(fx_renderer, shader);
	wlr_egl_restore_context(&prev_ctx);
	return cs && !cs->failed;
}

