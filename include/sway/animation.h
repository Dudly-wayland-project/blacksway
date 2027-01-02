#ifndef _SWAY_ANIMATION_H
#define _SWAY_ANIMATION_H

#include <stdbool.h>
#include <stdint.h>

struct sway_container;
struct sway_workspace;
struct sway_layer_surface;
struct sway_output;
struct blacksway_fx_shader;
struct blacksway_scene_effect;
struct sway_animation;

enum sway_animation_event {
	SWAY_ANIM_WINDOWS_OPEN,
	SWAY_ANIM_WINDOWS_CLOSE,
	// Reserved for later phases; interfaces and slots are kept compatible.
	SWAY_ANIM_WINDOWS_MOVE,
	SWAY_ANIM_WINDOWS_RESIZE,
	SWAY_ANIM_WORKSPACES,
	SWAY_ANIM_LAYERS,
	SWAY_ANIM_SCRATCHPAD,
};

enum sway_animation_style {
	SWAY_ANIM_STYLE_POPIN,
	SWAY_ANIM_STYLE_ZOOM,
	SWAY_ANIM_STYLE_SLIDE,
	SWAY_ANIM_STYLE_FADE,
	SWAY_ANIM_STYLE_NONE,
};

enum sway_animation_easing {
	SWAY_ANIM_EASE_LINEAR,
	SWAY_ANIM_EASE_IN_SINE,
	SWAY_ANIM_EASE_OUT_SINE,
	SWAY_ANIM_EASE_IN_OUT_SINE,
	SWAY_ANIM_EASE_IN_QUAD,
	SWAY_ANIM_EASE_OUT_QUAD,
	SWAY_ANIM_EASE_IN_OUT_QUAD,
	SWAY_ANIM_EASE_IN_CUBIC,
	SWAY_ANIM_EASE_OUT_CUBIC,
	SWAY_ANIM_EASE_IN_OUT_CUBIC,
	SWAY_ANIM_EASE_IN_QUART,
	SWAY_ANIM_EASE_OUT_QUART,
	SWAY_ANIM_EASE_IN_OUT_QUART,
	SWAY_ANIM_EASE_IN_QUINT,
	SWAY_ANIM_EASE_OUT_QUINT,
	SWAY_ANIM_EASE_IN_OUT_QUINT,
	SWAY_ANIM_EASE_IN_EXPO,
	SWAY_ANIM_EASE_OUT_EXPO,
	SWAY_ANIM_EASE_IN_OUT_EXPO,
	SWAY_ANIM_EASE_IN_CIRC,
	SWAY_ANIM_EASE_OUT_CIRC,
	SWAY_ANIM_EASE_IN_OUT_CIRC,
	SWAY_ANIM_EASE_IN_BACK,
	SWAY_ANIM_EASE_OUT_BACK,
	SWAY_ANIM_EASE_IN_OUT_BACK,
	SWAY_ANIM_EASE_IN_ELASTIC,
	SWAY_ANIM_EASE_OUT_ELASTIC,
	SWAY_ANIM_EASE_IN_OUT_ELASTIC,
	SWAY_ANIM_EASE_IN_BOUNCE,
	SWAY_ANIM_EASE_OUT_BOUNCE,
	SWAY_ANIM_EASE_IN_OUT_BOUNCE,
	SWAY_ANIM_EASE_SNAPPY,
	SWAY_ANIM_EASE_SPRING,
};

struct sway_animation_curve {
	enum sway_animation_easing easing;
	double damping;
	double stiffness;
};

struct sway_animation_config {
	bool enabled;
	enum sway_animation_style style;
	double scale;
	int duration_ms;
	struct sway_animation_curve curve;
	struct blacksway_fx_shader *shader;
};

void sway_animation_config_defaults_open(struct sway_animation_config *cfg);
void sway_animation_config_defaults_close(struct sway_animation_config *cfg);
void sway_animation_config_defaults_move(struct sway_animation_config *cfg);
void sway_animation_config_defaults_resize(struct sway_animation_config *cfg);
void sway_animation_config_defaults_workspace(struct sway_animation_config *cfg);
void sway_animation_config_defaults_layer(struct sway_animation_config *cfg);
void sway_animation_config_defaults_scratchpad(struct sway_animation_config *cfg);
void sway_animation_config_copy(struct sway_animation_config *dst,
		const struct sway_animation_config *src);
void sway_animation_config_clear(struct sway_animation_config *cfg);
void sway_animation_config_set_shader(struct sway_animation_config *cfg,
		struct blacksway_fx_shader *shader);

bool sway_animation_parse_style(const char *value,
		enum sway_animation_style *style);
bool sway_animation_parse_curve(const char *value,
		struct sway_animation_curve *curve);
double sway_animation_evaluate(const struct sway_animation_curve *curve,
		double linear);
double sway_animation_curve_duration_ms(const struct sway_animation_curve *curve,
		int fallback_ms);

void sway_animation_begin_interactive(void);
void sway_animation_end_interactive(void);

void sway_animation_init(void);
void sway_animation_finish(void);
bool sway_animation_trace_enabled(void);
bool sway_animation_active(void);
/*
 * Advance only animations assigned to this output, sampling motion at the
 * output's latest vblank rather than at event-loop dispatch time. Returns
 * whether the output had any animation state to update.
 */
bool sway_animation_tick(struct sway_output *output, double *sample_ms);
void sway_animation_output_disabled(struct sway_output *output);
void sway_animation_start_open(struct sway_container *con);
void sway_animation_start_close(struct sway_container *con);
void sway_animation_cancel_open(struct sway_container *con);
void sway_animation_cancel_geometry(struct sway_container *con);
void sway_animation_container_arranged(struct sway_container *con,
		int width, int height);
void sway_animation_start_scratchpad_show(struct sway_container *con);
void sway_animation_start_scratchpad_hide(struct sway_container *con);
void sway_animation_workspace_switch(struct sway_workspace *workspace);
struct sway_layer_surface;
void sway_animation_start_layer(struct sway_layer_surface *surface,
		bool closing);
void sway_animation_cancel_effect(struct blacksway_scene_effect *effect);

#endif
