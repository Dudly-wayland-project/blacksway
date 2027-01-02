#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/util/log.h>
#include <wlr/util/box.h>
#include <wlr/types/wlr_output.h>
#include "list.h"
#include "log.h"
#include "util.h"
#include "sway/animation.h"
#include "sway/animation_time.h"
#include "sway/config.h"
#include "sway/scene_descriptor.h"
#include "sway/sway_text_node.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/output.h"
#include "sway/layers.h"
#include "blackswayfx/types/fx/effect_shader.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct sway_animation {
	struct wl_list link; // global animations
	struct wl_list output_link; // sway_output.animations or unassigned
	enum sway_animation_event event;
	bool close;
	struct sway_container *container; // open only
	struct blacksway_scene_effect *effect;
	struct blacksway_scene_node *owned_node; // close snapshot only
	struct blacksway_scene_blur *owned_blur; // close snapshot blur clone
	struct blacksway_scene_blur *live_blur; // layer live animation blur
	struct blacksway_fx_shader *window_shader; // close snapshot ref
	struct sway_animation_config config;
	double start_ms;
	double last_sample_ms;
	double duration_ms;
	float random_seed[4];
	uint32_t workspace_id;
	struct sway_output *output; // owning output, or NULL if unassigned
	bool workspace_visible;
	double move_dx, move_dy;
	double resize_sx, resize_sy;
	double slide_x, slide_y;
	bool custom_slide;
};

static struct wl_list animations;
static struct wl_list unassigned_animations;
static bool animations_initialized;
static uint64_t next_animation_id = 1;
static unsigned interactive_geometry_depth;

bool sway_animation_trace_enabled(void) {
	static int cached = -1;
	if (cached < 0) {
		const char *value = getenv("SWAY_ANIMATION_TRACE");
		cached = value != NULL && parse_boolean(value, false) ? 1 : 0;
	}
	return cached == 1;
}

bool sway_animation_active(void) {
	return animations_initialized && !wl_list_empty(&animations);
}

void sway_animation_begin_interactive(void) {
	interactive_geometry_depth++;
}

void sway_animation_end_interactive(void) {
	if (interactive_geometry_depth > 0) {
		interactive_geometry_depth--;
	}
}

static double now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

/*
 * Motion is sampled on the output's vblank grid. Frame dispatch can be late
 * (event-loop work, another output, a previous slow frame); using wall-clock
 * dispatch time directly turns that delay into an uneven motion step.
 */
static double animation_output_sample_ms(struct sway_output *output,
		double fallback_ms) {
	if (!output || !output->wlr_output) {
		return fallback_ms;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return sway_animation_vblank_ms(&output->last_presentation,
		output->refresh_nsec, &now, fallback_ms);
}

static struct sway_output *animation_container_output(
		struct sway_container *con) {
	if (!con) {
		return NULL;
	}
	struct sway_workspace *ws = con->current.workspace;
	if (!ws) {
		ws = con->pending.workspace;
	}
	return ws ? ws->output : NULL;
}

static void animation_set_output(struct sway_animation *anim,
		struct sway_output *output) {
	wl_list_remove(&anim->output_link);
	anim->output = output;
	if (output) {
		wl_list_insert(&output->animations, &anim->output_link);
	} else {
		wl_list_insert(&unassigned_animations, &anim->output_link);
	}
}

static double clampd(double v, double lo, double hi) {
	if (v < lo) {
		return lo;
	}
	if (v > hi) {
		return hi;
	}
	return v;
}

void sway_animation_config_defaults_open(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_POPIN,
		.scale = 0.5,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 900.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_close(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_POPIN,
		.scale = 0.8,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 1400.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_move(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_NONE,
		.scale = 1.0,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 800.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_resize(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_NONE,
		.scale = 1.0,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 900.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_workspace(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_SLIDE,
		.scale = 1.0,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 800.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_layer(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = false,
		.style = SWAY_ANIM_STYLE_FADE,
		.scale = 1.0,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_OUT_CUBIC,
			.damping = 0.75,
			.stiffness = 100.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_defaults_scratchpad(struct sway_animation_config *cfg) {
	*cfg = (struct sway_animation_config){
		.enabled = true,
		.style = SWAY_ANIM_STYLE_FADE,
		.scale = 1.0,
		.duration_ms = 250,
		.curve = {
			.easing = SWAY_ANIM_EASE_SPRING,
			.damping = 1.0,
			.stiffness = 800.0,
		},
		.shader = NULL,
	};
}

void sway_animation_config_copy(struct sway_animation_config *dst,
		const struct sway_animation_config *src) {
	*dst = *src;
	if (dst->shader) {
		blacksway_fx_shader_ref(dst->shader);
	}
}

void sway_animation_config_clear(struct sway_animation_config *cfg) {
	if (!cfg) {
		return;
	}
	blacksway_fx_shader_unref(cfg->shader);
	cfg->shader = NULL;
}

void sway_animation_config_set_shader(struct sway_animation_config *cfg,
		struct blacksway_fx_shader *shader) {
	if (!cfg || cfg->shader == shader) {
		return;
	}
	if (shader) {
		blacksway_fx_shader_ref(shader);
	}
	blacksway_fx_shader_unref(cfg->shader);
	cfg->shader = shader;
}

static double spring_solve(double from, double to, double velocity,
		double elapsed_s, double damping, double stiffness,
		double *out_velocity) {
	if (!isfinite(from) || !isfinite(to) || !isfinite(velocity)) {
		if (out_velocity) {
			*out_velocity = 0.0;
		}
		return to;
	}
	if (elapsed_s <= 0.0) {
		if (out_velocity) {
			*out_velocity = velocity;
		}
		return from;
	}
	double mass = 1.0;
	double stiff = stiffness > 1e-4 ? stiffness : 100.0;
	double zeta = damping >= 0.0 && isfinite(damping) ? damping : 0.75;
	double w0 = sqrt(stiff / mass);
	double beta = zeta * w0;
	double x0 = from - to;
	double v0 = velocity;
	double t = elapsed_s;
	double env = exp(-beta * t);
	double pos_offset = 0.0;
	double vel = 0.0;
	if (fabs(zeta - 1.0) < 1e-5) {
		pos_offset = env * (x0 + (v0 + w0 * x0) * t);
		vel = env * (v0 - (v0 + w0 * x0) * w0 * t);
	} else if (zeta < 1.0) {
		double wd = w0 * sqrt(1.0 - zeta * zeta);
		double sin_val = sin(wd * t);
		double cos_val = cos(wd * t);
		double c2 = (v0 + beta * x0) / wd;
		pos_offset = env * (x0 * cos_val + c2 * sin_val);
		vel = env * ((v0 * cos_val) - (x0 * wd + beta * c2) * sin_val);
	} else {
		double wd = w0 * sqrt(zeta * zeta - 1.0);
		double sinh_val = sinh(wd * t);
		double cosh_val = cosh(wd * t);
		double c2 = (v0 + beta * x0) / wd;
		pos_offset = env * (x0 * cosh_val + c2 * sinh_val);
		vel = env * (v0 * cosh_val + (x0 * wd - beta * c2) * sinh_val);
	}
	if (fabs(pos_offset) < 1e-4 && fabs(vel) < 1e-4) {
		if (out_velocity) {
			*out_velocity = 0.0;
		}
		return to;
	}
	if (out_velocity) {
		*out_velocity = vel;
	}
	return to + pos_offset;
}

static double spring_duration_ms(double damping, double stiffness) {
	const double eps = 1e-4;
	const double max_s = 10.0;
	double stiff = stiffness > 1e-4 ? stiffness : 100.0;
	double remaining = sqrt(1.0 / stiff);
	while (remaining < max_s) {
		double v = 0.0;
		double pos = spring_solve(0.0, 1.0, 0.0, remaining, damping,
			stiffness, &v);
		double energy = hypot(1.0 - pos, v / sqrt(stiff));
		if (energy <= eps) {
			break;
		}
		remaining *= 2.0;
	}
	if (remaining > max_s) {
		remaining = max_s;
	}
	double v = 0.0;
	double pos = spring_solve(0.0, 1.0, 0.0, remaining, damping,
		stiffness, &v);
	if (hypot(1.0 - pos, v / sqrt(stiff)) > eps) {
		return 10000.0;
	}
	double low = 0.0, high = remaining;
	for (int i = 0; i < 40; ++i) {
		double mid = 0.5 * (low + high);
		double mv = 0.0;
		double mp = spring_solve(0.0, 1.0, 0.0, mid, damping,
			stiffness, &mv);
		if (hypot(1.0 - mp, mv / sqrt(stiff)) > eps) {
			low = mid;
		} else {
			high = mid;
		}
	}
	double ms = ceil(high * 1000.0);
	if (ms < 1.0) {
		ms = 1.0;
	}
	if (ms > 10000.0) {
		ms = 10000.0;
	}
	return ms;
}

static double ease_out_bounce(double t) {
	const double n1 = 7.5625;
	const double d1 = 2.75;
	if (t < 1.0 / d1) {
		return n1 * t * t;
	}
	if (t < 2.0 / d1) {
		t -= 1.5 / d1;
		return n1 * t * t + 0.75;
	}
	if (t < 2.5 / d1) {
		t -= 2.25 / d1;
		return n1 * t * t + 0.9375;
	}
	t -= 2.625 / d1;
	return n1 * t * t + 0.984375;
}

double sway_animation_evaluate(const struct sway_animation_curve *curve,
		double progress) {
	double linear = clampd(progress, 0.0, 1.0);
	switch (curve->easing) {
	case SWAY_ANIM_EASE_LINEAR:
		return linear;
	case SWAY_ANIM_EASE_IN_SINE:
		return 1.0 - cos((linear * M_PI) / 2.0);
	case SWAY_ANIM_EASE_OUT_SINE:
		return sin((linear * M_PI) / 2.0);
	case SWAY_ANIM_EASE_IN_OUT_SINE:
		return -(cos(M_PI * linear) - 1.0) / 2.0;
	case SWAY_ANIM_EASE_IN_QUAD:
		return linear * linear;
	case SWAY_ANIM_EASE_OUT_QUAD: {
		double r = 1.0 - linear;
		return 1.0 - r * r;
	}
	case SWAY_ANIM_EASE_IN_OUT_QUAD:
		return linear < 0.5 ? 2.0 * linear * linear :
			1.0 - pow(-2.0 * linear + 2.0, 2.0) / 2.0;
	case SWAY_ANIM_EASE_IN_CUBIC:
		return linear * linear * linear;
	case SWAY_ANIM_EASE_OUT_CUBIC: {
		double r = 1.0 - linear;
		return 1.0 - r * r * r;
	}
	case SWAY_ANIM_EASE_IN_OUT_CUBIC:
		return linear < 0.5 ? 4.0 * linear * linear * linear :
			1.0 - pow(-2.0 * linear + 2.0, 3.0) / 2.0;
	case SWAY_ANIM_EASE_IN_QUART:
		return pow(linear, 4.0);
	case SWAY_ANIM_EASE_OUT_QUART: {
		double r = 1.0 - linear;
		return 1.0 - pow(r, 4.0);
	}
	case SWAY_ANIM_EASE_IN_OUT_QUART:
		return linear < 0.5 ? 8.0 * pow(linear, 4.0) :
			1.0 - pow(-2.0 * linear + 2.0, 4.0) / 2.0;
	case SWAY_ANIM_EASE_IN_QUINT:
		return pow(linear, 5.0);
	case SWAY_ANIM_EASE_OUT_QUINT: {
		double r = 1.0 - linear;
		return 1.0 - pow(r, 5.0);
	}
	case SWAY_ANIM_EASE_IN_OUT_QUINT:
		return linear < 0.5 ? 16.0 * pow(linear, 5.0) :
			1.0 - pow(-2.0 * linear + 2.0, 5.0) / 2.0;
	case SWAY_ANIM_EASE_IN_EXPO:
		return linear <= 0.0 ? 0.0 : pow(2.0, 10.0 * linear - 10.0);
	case SWAY_ANIM_EASE_OUT_EXPO:
		return linear >= 1.0 ? 1.0 : 1.0 - pow(2.0, -10.0 * linear);
	case SWAY_ANIM_EASE_IN_OUT_EXPO:
		if (linear <= 0.0) {
			return 0.0;
		}
		if (linear >= 1.0) {
			return 1.0;
		}
		return linear < 0.5 ? pow(2.0, 20.0 * linear - 10.0) / 2.0 :
			(2.0 - pow(2.0, -20.0 * linear + 10.0)) / 2.0;
	case SWAY_ANIM_EASE_IN_CIRC:
		return 1.0 - sqrt(1.0 - pow(linear, 2.0));
	case SWAY_ANIM_EASE_OUT_CIRC:
		return sqrt(1.0 - pow(linear - 1.0, 2.0));
	case SWAY_ANIM_EASE_IN_OUT_CIRC:
		return linear < 0.5 ?
			(1.0 - sqrt(1.0 - pow(2.0 * linear, 2.0))) / 2.0 :
			(sqrt(1.0 - pow(-2.0 * linear + 2.0, 2.0)) + 1.0) / 2.0;
	case SWAY_ANIM_EASE_IN_BACK: {
		const double c1 = 1.70158;
		const double c3 = c1 + 1.0;
		return c3 * linear * linear * linear - c1 * linear * linear;
	}
	case SWAY_ANIM_EASE_OUT_BACK: {
		const double c1 = 1.70158;
		const double c3 = c1 + 1.0;
		double t = linear - 1.0;
		return 1.0 + c3 * t * t * t + c1 * t * t;
	}
	case SWAY_ANIM_EASE_IN_OUT_BACK: {
		const double c1 = 1.70158 * 1.525;
		const double c2 = c1 + 1.0;
		return linear < 0.5 ?
			(pow(2.0 * linear, 2.0) * ((c2 + 1.0) * 2.0 * linear - c2)) / 2.0 :
			(pow(2.0 * linear - 2.0, 2.0) *
				((c2 + 1.0) * (2.0 * linear - 2.0) + c2) + 2.0) / 2.0;
	}
	case SWAY_ANIM_EASE_IN_ELASTIC: {
		const double c4 = (2.0 * M_PI) / 3.0;
		if (linear <= 0.0) {
			return 0.0;
		}
		if (linear >= 1.0) {
			return 1.0;
		}
		return -pow(2.0, 10.0 * linear - 10.0) *
			sin((linear * 10.0 - 10.75) * c4);
	}
	case SWAY_ANIM_EASE_OUT_ELASTIC: {
		const double c4 = (2.0 * M_PI) / 3.0;
		if (linear <= 0.0) {
			return 0.0;
		}
		if (linear >= 1.0) {
			return 1.0;
		}
		return pow(2.0, -10.0 * linear) *
			sin((linear * 10.0 - 0.75) * c4) + 1.0;
	}
	case SWAY_ANIM_EASE_IN_OUT_ELASTIC: {
		const double c5 = (2.0 * M_PI) / 4.5;
		if (linear <= 0.0) {
			return 0.0;
		}
		if (linear >= 1.0) {
			return 1.0;
		}
		return linear < 0.5 ?
			-(pow(2.0, 20.0 * linear - 10.0) *
				sin((20.0 * linear - 11.125) * c5)) / 2.0 :
			(pow(2.0, -20.0 * linear + 10.0) *
				sin((20.0 * linear - 11.125) * c5)) / 2.0 + 1.0;
	}
	case SWAY_ANIM_EASE_IN_BOUNCE:
		return 1.0 - ease_out_bounce(1.0 - linear);
	case SWAY_ANIM_EASE_OUT_BOUNCE:
		return ease_out_bounce(linear);
	case SWAY_ANIM_EASE_IN_OUT_BOUNCE:
		return linear < 0.5 ?
			(1.0 - ease_out_bounce(1.0 - 2.0 * linear)) / 2.0 :
			(1.0 + ease_out_bounce(2.0 * linear - 1.0)) / 2.0;
	case SWAY_ANIM_EASE_SNAPPY:
		// Approximate umbriel's snappy cubic-bezier(0.05, 0.9, 0.1, 1.05)
		// with a smooth ease-out curve.
		return sway_animation_evaluate(&(struct sway_animation_curve){
			.easing = SWAY_ANIM_EASE_OUT_CUBIC }, linear);
	case SWAY_ANIM_EASE_SPRING: {
		double duration_ms = spring_duration_ms(curve->damping,
			curve->stiffness);
		double seconds = linear * duration_ms / 1000.0;
		return spring_solve(0.0, 1.0, 0.0, seconds, curve->damping,
			curve->stiffness, NULL);
	}
	}
	return linear;
}

double sway_animation_curve_duration_ms(const struct sway_animation_curve *curve,
		int fallback_ms) {
	if (curve->easing == SWAY_ANIM_EASE_SPRING) {
		return spring_duration_ms(curve->damping, curve->stiffness);
	}
	if (fallback_ms < 1) {
		fallback_ms = 1;
	}
	return (double)fallback_ms;
}

bool sway_animation_parse_style(const char *value,
		enum sway_animation_style *style) {
	if (strcmp(value, "popin") == 0) {
		*style = SWAY_ANIM_STYLE_POPIN;
	} else if (strcmp(value, "zoom") == 0) {
		*style = SWAY_ANIM_STYLE_ZOOM;
	} else if (strcmp(value, "slide") == 0) {
		*style = SWAY_ANIM_STYLE_SLIDE;
	} else if (strcmp(value, "fade") == 0) {
		*style = SWAY_ANIM_STYLE_FADE;
	} else if (strcmp(value, "none") == 0) {
		*style = SWAY_ANIM_STYLE_NONE;
	} else {
		return false;
	}
	return true;
}

static void normalize_curve_name(const char *input, char *out, size_t out_size) {
	size_t j = 0;
	for (size_t i = 0; input[i] && j + 1 < out_size; ++i) {
		char c = input[i];
		if (c == '_' || c == '-' || c == ' ') {
			continue;
		}
		if (c >= 'A' && c <= 'Z') {
			c = (char)(c - 'A' + 'a');
		}
		out[j++] = c;
	}
	out[j] = '\0';
}

bool sway_animation_parse_curve(const char *value,
		struct sway_animation_curve *curve) {
	if (!value || !*value) {
		return false;
	}
	if (strncmp(value, "spring:", 7) == 0) {
		char *end = NULL;
		double damping = strtod(value + 7, &end);
		if (end == value + 7 || (*end != ',' && *end != ':')) {
			return false;
		}
		char *end2 = NULL;
		double stiffness = strtod(end + 1, &end2);
		if (end2 == end + 1 || *end2 != '\0' ||
				!isfinite(damping) || !isfinite(stiffness) ||
				damping < 0.0 || damping > 100.0 ||
				stiffness <= 0.0 || stiffness > 100000.0) {
			return false;
		}
		curve->easing = SWAY_ANIM_EASE_SPRING;
		curve->damping = damping;
		curve->stiffness = stiffness;
		return true;
	}
	char name[64];
	normalize_curve_name(value, name, sizeof(name));
	struct {
		const char *name;
		enum sway_animation_easing easing;
	} map[] = {
		{"linear", SWAY_ANIM_EASE_LINEAR},
		{"easeinsine", SWAY_ANIM_EASE_IN_SINE},
		{"easeoutsine", SWAY_ANIM_EASE_OUT_SINE},
		{"easeinoutsine", SWAY_ANIM_EASE_IN_OUT_SINE},
		{"easeinquad", SWAY_ANIM_EASE_IN_QUAD},
		{"easeoutquad", SWAY_ANIM_EASE_OUT_QUAD},
		{"easeinoutquad", SWAY_ANIM_EASE_IN_OUT_QUAD},
		{"quad", SWAY_ANIM_EASE_OUT_QUAD},
		{"easeincubic", SWAY_ANIM_EASE_IN_CUBIC},
		{"easeoutcubic", SWAY_ANIM_EASE_OUT_CUBIC},
		{"easeinoutcubic", SWAY_ANIM_EASE_IN_OUT_CUBIC},
		{"cubic", SWAY_ANIM_EASE_OUT_CUBIC},
		{"ease", SWAY_ANIM_EASE_OUT_CUBIC},
		{"easein", SWAY_ANIM_EASE_IN_CUBIC},
		{"easeout", SWAY_ANIM_EASE_OUT_CUBIC},
		{"easeinout", SWAY_ANIM_EASE_IN_OUT_CUBIC},
		{"easeinquart", SWAY_ANIM_EASE_IN_QUART},
		{"easeoutquart", SWAY_ANIM_EASE_OUT_QUART},
		{"easeinoutquart", SWAY_ANIM_EASE_IN_OUT_QUART},
		{"quart", SWAY_ANIM_EASE_OUT_QUART},
		{"easeinquint", SWAY_ANIM_EASE_IN_QUINT},
		{"easeoutquint", SWAY_ANIM_EASE_OUT_QUINT},
		{"easeinoutquint", SWAY_ANIM_EASE_IN_OUT_QUINT},
		{"quint", SWAY_ANIM_EASE_OUT_QUINT},
		{"easeinexpo", SWAY_ANIM_EASE_IN_EXPO},
		{"easeoutexpo", SWAY_ANIM_EASE_OUT_EXPO},
		{"easeinoutexpo", SWAY_ANIM_EASE_IN_OUT_EXPO},
		{"expo", SWAY_ANIM_EASE_OUT_EXPO},
		{"easeincirc", SWAY_ANIM_EASE_IN_CIRC},
		{"easeoutcirc", SWAY_ANIM_EASE_OUT_CIRC},
		{"easeinoutcirc", SWAY_ANIM_EASE_IN_OUT_CIRC},
		{"circ", SWAY_ANIM_EASE_OUT_CIRC},
		{"easeinback", SWAY_ANIM_EASE_IN_BACK},
		{"easeoutback", SWAY_ANIM_EASE_OUT_BACK},
		{"easeinoutback", SWAY_ANIM_EASE_IN_OUT_BACK},
		{"back", SWAY_ANIM_EASE_OUT_BACK},
		{"overshoot", SWAY_ANIM_EASE_OUT_BACK},
		{"easeinelastic", SWAY_ANIM_EASE_IN_ELASTIC},
		{"easeoutelastic", SWAY_ANIM_EASE_OUT_ELASTIC},
		{"easeinoutelastic", SWAY_ANIM_EASE_IN_OUT_ELASTIC},
		{"elastic", SWAY_ANIM_EASE_OUT_ELASTIC},
		{"easeinbounce", SWAY_ANIM_EASE_IN_BOUNCE},
		{"easeoutbounce", SWAY_ANIM_EASE_OUT_BOUNCE},
		{"easeinoutbounce", SWAY_ANIM_EASE_IN_OUT_BOUNCE},
		{"bounce", SWAY_ANIM_EASE_OUT_BOUNCE},
		{"snappy", SWAY_ANIM_EASE_SNAPPY},
		{"default", SWAY_ANIM_EASE_SNAPPY},
		{"defaultspring", SWAY_ANIM_EASE_SPRING},
		{"bouncy", SWAY_ANIM_EASE_SPRING},
		{"smooth", SWAY_ANIM_EASE_SPRING},
		{"stiff", SWAY_ANIM_EASE_SPRING},
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
		if (strcmp(name, map[i].name) == 0) {
			curve->easing = map[i].easing;
			curve->damping = 0.75;
			curve->stiffness = 100.0;
			if (strcmp(name, "defaultspring") == 0) {
				curve->damping = 0.75;
				curve->stiffness = 100.0;
			} else if (strcmp(name, "bouncy") == 0) {
				curve->damping = 0.5;
				curve->stiffness = 120.0;
			} else if (strcmp(name, "smooth") == 0) {
				curve->damping = 0.9;
				curve->stiffness = 90.0;
			} else if (strcmp(name, "stiff") == 0) {
				curve->damping = 0.8;
				curve->stiffness = 200.0;
			}
			return true;
		}
	}
	return false;
}

static void fill_scene_animation(struct sway_animation *anim, double now,
		struct blacksway_scene_animation *out) {
	double linear = (now - anim->start_ms) / anim->duration_ms;
	if (linear < 0.0) {
		linear = 0.0;
	}
	if (linear > 1.0) {
		linear = 1.0;
	}
	double eased = sway_animation_evaluate(&anim->config.curve, linear);
	double clamped = clampd(eased, 0.0, 1.0);
	*out = (struct blacksway_scene_animation){
		.active = true,
		.shader = anim->config.shader,
		.progress = (float)eased,
		.linear_progress = (float)linear,
		.direction = anim->close ? -1.0f : 1.0f,
		.time = (float)(now / 1000.0),
		.opacity = 1.0f,
		.scale_x = 1.0f,
		.scale_y = 1.0f,
	};
	memcpy(out->random_seed, anim->random_seed, sizeof(out->random_seed));

	if (anim->event == SWAY_ANIM_WINDOWS_MOVE ||
			anim->event == SWAY_ANIM_WINDOWS_RESIZE) {
		double scale_x = anim->resize_sx +
			(1.0 - anim->resize_sx) * clamped;
		double scale_y = anim->resize_sy +
			(1.0 - anim->resize_sy) * clamped;
		if (!isfinite(scale_x) || scale_x <= 0.0) {
			scale_x = 1.0;
		}
		if (!isfinite(scale_y) || scale_y <= 0.0) {
			scale_y = 1.0;
		}
		out->scale_x = (float)scale_x;
		out->scale_y = (float)scale_y;
		out->offset_x = (float)(anim->move_dx * (1.0 - clamped));
		out->offset_y = (float)(anim->move_dy * (1.0 - clamped));
		out->opacity = 1.0f;
		return;
	}

	if (anim->event == SWAY_ANIM_WORKSPACES && anim->custom_slide &&
			anim->config.style == SWAY_ANIM_STYLE_SLIDE) {
		if (anim->close) {
			out->offset_x = (float)(anim->slide_x * clamped);
			out->offset_y = (float)(anim->slide_y * clamped);
		} else {
			out->offset_x = (float)(anim->slide_x * (1.0 - clamped));
			out->offset_y = (float)(anim->slide_y * (1.0 - clamped));
		}
		out->opacity = 1.0f;
		return;
	}

	if (anim->config.style == SWAY_ANIM_STYLE_NONE &&
			anim->config.shader == NULL) {
		out->opacity = 1.0f;
		return;
	}
	if (!anim->close) {
		double scale_from = 1.0;
		if (anim->config.style == SWAY_ANIM_STYLE_POPIN) {
			scale_from = clampd(anim->config.scale, 0.0, 1.0);
		} else if (anim->config.style == SWAY_ANIM_STYLE_ZOOM) {
			scale_from = 0.5;
		}
		double opacity = anim->config.style == SWAY_ANIM_STYLE_SLIDE ?
			sqrt(clamped) : clamped;
		if (anim->config.style == SWAY_ANIM_STYLE_NONE) {
			opacity = 1.0;
			scale_from = 1.0;
		}
		out->opacity = (float)opacity;
		double scale = scale_from + (1.0 - scale_from) * clamped;
		out->scale_x = (float)scale;
		out->scale_y = (float)scale;
		out->offset_y = anim->config.style == SWAY_ANIM_STYLE_SLIDE ?
			(float)(60.0 * (1.0 - clamped)) : 0.0f;
		out->offset_x = 0.0f;
	} else {
		double raw = clampd(1.0 - eased, 0.0, 1.0);
		double close_progress = clampd(eased, 0.0, 1.0);
		double shrink_to = 1.0;
		if (anim->config.style == SWAY_ANIM_STYLE_POPIN) {
			shrink_to = clampd(anim->config.scale, 0.1, 1.0);
		} else if (anim->config.style == SWAY_ANIM_STYLE_ZOOM) {
			shrink_to = 0.5;
		}
		out->opacity = (float)(anim->config.style == SWAY_ANIM_STYLE_SLIDE ?
			sqrt(raw) : raw);
		double scale = 1.0 + (shrink_to - 1.0) * close_progress;
		out->scale_x = (float)scale;
		out->scale_y = (float)scale;
		out->offset_y = anim->config.style == SWAY_ANIM_STYLE_SLIDE ?
			(float)(80.0 * eased) : 0.0f;
		out->offset_x = 0.0f;
	}
}

static void animation_apply(struct sway_animation *anim, double now) {
	if (!anim->effect) {
		return;
	}
	// Different outputs can tick the same shared effect at interleaved
	// vblanks. Never move the animation backwards when an older sample arrives
	// after a newer one.
	if (now < anim->last_sample_ms) {
		now = anim->last_sample_ms;
	}
	anim->last_sample_ms = now;
	struct blacksway_scene_animation scene_anim;
	fill_scene_animation(anim, now, &scene_anim);
	blacksway_scene_effect_set_animation(anim->effect, &scene_anim);
	struct blacksway_scene_blur *blur = anim->close ?
		anim->owned_blur :
		(anim->container ? anim->container->blur : anim->live_blur);
	if (blur) {
		blacksway_scene_blur_set_animation(blur, &scene_anim);
	}
}

static void animation_unlink_free(struct sway_animation *anim) {
	wl_list_remove(&anim->link);
	wl_list_remove(&anim->output_link);
	sway_animation_config_clear(&anim->config);
	free(anim);
}

static void animation_finish(struct sway_animation *anim) {
	if (!anim->close) {
		if (anim->container) {
			if (anim->event == SWAY_ANIM_WINDOWS_MOVE ||
					anim->event == SWAY_ANIM_WINDOWS_RESIZE) {
				if (anim->container->geometry_animation == anim) {
					anim->container->geometry_animation = NULL;
				}
			} else if (anim->container->open_animation == anim) {
				anim->container->open_animation = NULL;
			}
		}
		if (anim->effect) {
			blacksway_scene_effect_set_animation(anim->effect, NULL);
		}
		if (anim->container && anim->container->blur) {
			blacksway_scene_blur_set_animation(
				anim->container->blur, NULL);
		} else if (anim->live_blur) {
			blacksway_scene_blur_set_animation(anim->live_blur, NULL);
		}
		anim->effect = NULL;
		anim->live_blur = NULL;
		animation_unlink_free(anim);
		return;
	}
	struct blacksway_scene_node *owned = anim->owned_node;
	struct blacksway_scene_blur *owned_blur = anim->owned_blur;
	struct blacksway_fx_shader *window_shader = anim->window_shader;
	anim->effect = NULL;
	anim->owned_node = NULL;
	anim->owned_blur = NULL;
	anim->window_shader = NULL;
	if (owned_blur) {
		blacksway_scene_node_destroy(&owned_blur->node);
	}
	if (owned) {
		blacksway_scene_node_destroy(owned);
	}
	blacksway_fx_shader_unref(window_shader);
	animation_unlink_free(anim);
}

void sway_animation_init(void) {
	if (animations_initialized) {
		return;
	}
	wl_list_init(&animations);
	wl_list_init(&unassigned_animations);
	animations_initialized = true;
}

void sway_animation_finish(void) {
	if (!animations_initialized) {
		return;
	}
	struct sway_animation *anim, *tmp;
	wl_list_for_each_safe(anim, tmp, &animations, link) {
		if (!anim->close && anim->container) {
			if (anim->container->open_animation == anim) {
				anim->container->open_animation = NULL;
			}
			if (anim->container->geometry_animation == anim) {
				anim->container->geometry_animation = NULL;
			}
		}
		if (anim->close && anim->owned_node) {
			if (anim->owned_blur) {
				blacksway_scene_node_destroy(&anim->owned_blur->node);
			}
			blacksway_scene_node_destroy(anim->owned_node);
			blacksway_fx_shader_unref(anim->window_shader);
		}
		animation_unlink_free(anim);
	}
	wl_list_init(&animations);
}

void sway_animation_cancel_open(struct sway_container *con) {
	if (!con || !con->open_animation || !animations_initialized) {
		return;
	}
	animation_finish(con->open_animation);
}

void sway_animation_cancel_geometry(struct sway_container *con) {
	if (!con || !con->geometry_animation || !animations_initialized) {
		return;
	}
	animation_finish(con->geometry_animation);
}

void sway_animation_cancel_effect(struct blacksway_scene_effect *effect) {
	if (!effect || !animations_initialized) {
		return;
	}
	struct sway_animation *anim, *tmp;
	wl_list_for_each_safe(anim, tmp, &animations, link) {
		if (!anim->close && anim->effect == effect) {
			animation_finish(anim);
		}
	}
}

static void animation_tick_list(struct sway_output *output,
		struct wl_list *list, double sample, bool *matched, bool *remaining,
		size_t *active, size_t *applied, size_t *finished) {
	struct sway_animation *anim, *tmp;
	wl_list_for_each_safe(anim, tmp, list, output_link) {
		*matched = true;
		(*active)++;
		double now = sample < anim->last_sample_ms ?
			anim->last_sample_ms : sample;
		double elapsed = now - anim->start_ms;
		if (anim->close && anim->event == SWAY_ANIM_WINDOWS_CLOSE &&
				anim->workspace_id != 0 && anim->output &&
				anim->owned_node) {
			struct sway_workspace *active_ws =
				anim->output->current.active_workspace;
			bool visible = active_ws &&
				(uint32_t)active_ws->node.id == anim->workspace_id;
			if (visible != anim->workspace_visible) {
				anim->workspace_visible = visible;
				blacksway_scene_node_set_enabled(anim->owned_node,
					visible);
			}
		}
		if (elapsed >= anim->duration_ms) {
			animation_finish(anim);
			(*finished)++;
		} else {
			animation_apply(anim, now);
			(*applied)++;
			*remaining = true;
		}
	}
}

bool sway_animation_tick(struct sway_output *output, double *sample_ms) {
	if (sample_ms) {
		*sample_ms = 0.0;
	}
	if (!animations_initialized || !output) {
		return false;
	}
	bool first_output = !root || root->outputs->length == 0 ||
		root->outputs->items[0] == output;
	if (!first_output && wl_list_empty(&output->animations) &&
			wl_list_empty(&unassigned_animations)) {
		return false;
	}
	if (first_output && wl_list_empty(&output->animations) &&
			wl_list_empty(&unassigned_animations) &&
			wl_list_empty(&animations)) {
		return false;
	}
	double dispatch_ms = now_ms();
	double sample = animation_output_sample_ms(output, dispatch_ms);
	bool matched = false;
	bool remaining = false;
	size_t active = 0;
	size_t applied = 0;
	size_t finished = 0;
	animation_tick_list(output, &output->animations, sample,
		&matched, &remaining, &active, &applied, &finished);
	if (first_output) {
		animation_tick_list(output, &unassigned_animations, sample,
			&matched, &remaining, &active, &applied, &finished);
	}
	if (!matched) {
		return false;
	}
	if (sample_ms) {
		*sample_ms = sample;
	}
	if (sway_animation_trace_enabled()) {
		sway_log(SWAY_INFO, "ANIMTRACE tick output=%s sample=%.3f "
			"dispatch=%.3f active=%zu applied=%zu finished=%zu",
			output->wlr_output ? output->wlr_output->name : "?",
			sample, dispatch_ms, active, applied, finished);
	}
	// Schedule only the output that owns the remaining animations. Other
	// outputs get frames when their own animations start or their scene is
	// damaged; an animation here must not wake every monitor.
	if (remaining && output->enabled && output->wlr_output) {
		wlr_output_schedule_frame(output->wlr_output);
	}
	return true;
}

void sway_animation_output_disabled(struct sway_output *output) {
	if (!animations_initialized || !output) {
		return;
	}
	struct sway_animation *anim, *tmp;
	wl_list_for_each_safe(anim, tmp, &output->animations, output_link) {
		animation_finish(anim);
	}
}

static struct sway_animation *animation_create(
		struct sway_container *con, struct blacksway_scene_effect *effect,
		enum sway_animation_event event, bool close,
		const struct sway_animation_config *cfg) {
	struct sway_animation *anim = calloc(1, sizeof(*anim));
	if (!anim) {
		return NULL;
	}
	anim->event = event;
	anim->close = close;
	anim->container = con;
	anim->effect = effect;
	wl_list_init(&anim->output_link);
	animation_set_output(anim, animation_container_output(con));
	sway_animation_config_copy(&anim->config, cfg);
	anim->start_ms = now_ms();
	anim->last_sample_ms = anim->start_ms;
	anim->duration_ms = sway_animation_curve_duration_ms(
		&anim->config.curve, anim->config.duration_ms);
	uint64_t id = next_animation_id++;
	anim->random_seed[0] = (float)((id * 2654435761u) & 0xFFFF) / 65535.0f;
	anim->random_seed[1] = (float)((id * 40503u) & 0xFFFF) / 65535.0f;
	anim->random_seed[2] = (float)((id * 69069u) & 0xFFFF) / 65535.0f;
	anim->random_seed[3] = (float)((id * 1103515245u) & 0xFFFF) / 65535.0f;
	wl_list_insert(&animations, &anim->link);
	return anim;
}

static bool animation_config_has_effect(const struct sway_animation_config *cfg) {
	return cfg->enabled &&
		(cfg->style != SWAY_ANIM_STYLE_NONE || cfg->shader != NULL);
}

static void start_live_animation(struct sway_container *con,
		struct blacksway_scene_effect *effect,
		enum sway_animation_event event,
		const struct sway_animation_config *cfg,
		double slide_x, double slide_y, bool custom_slide) {
	struct sway_animation *anim = animation_create(con, effect, event,
		false, cfg);
	if (!anim) {
		return;
	}
	anim->slide_x = slide_x;
	anim->slide_y = slide_y;
	anim->custom_slide = custom_slide;
	if (con) {
		con->open_animation = anim;
	} else {
		blacksway_scene_effect_set_animation(effect, NULL);
	}
	animation_apply(anim, anim->start_ms);
}

void sway_animation_start_open(struct sway_container *con) {
	if (!animations_initialized || !con || !con->effect ||
			!config->animations_enabled) {
		return;
	}
	const struct sway_animation_config *cfg =
		&con->window_animation_open;
	if (!animation_config_has_effect(cfg)) {
		return;
	}
	sway_animation_cancel_open(con);
	sway_animation_cancel_geometry(con);
	start_live_animation(con, con->effect, SWAY_ANIM_WINDOWS_OPEN, cfg,
		0.0, 0.0, false);
}

void sway_animation_start_scratchpad_show(struct sway_container *con) {
	if (!animations_initialized || !con || !con->effect ||
			!config->animations_enabled) {
		return;
	}
	const struct sway_animation_config *cfg =
		&con->window_animation_scratchpad;
	if (!animation_config_has_effect(cfg)) {
		return;
	}
	sway_animation_cancel_open(con);
	sway_animation_cancel_geometry(con);
	start_live_animation(con, con->effect, SWAY_ANIM_SCRATCHPAD, cfg,
		0.0, 0.0, false);
}

void sway_animation_container_arranged(struct sway_container *con,
		int width, int height) {
	if (!animations_initialized || !con || !con->view || !con->effect) {
		return;
	}
	int gx = 0, gy = 0;
	if (!blacksway_scene_node_coords(&con->scene_tree->node, &gx, &gy)) {
		return;
	}
	if (!con->anim_prev_valid) {
		con->anim_prev_x = gx;
		con->anim_prev_y = gy;
		con->anim_prev_width = width;
		con->anim_prev_height = height;
		con->anim_prev_valid = true;
		return;
	}
	double old_x = con->anim_prev_x;
	double old_y = con->anim_prev_y;
	double dx = old_x - gx;
	double dy = old_y - gy;
	int old_w = con->anim_prev_width;
	int old_h = con->anim_prev_height;
	con->anim_prev_x = gx;
	con->anim_prev_y = gy;
	con->anim_prev_width = width;
	con->anim_prev_height = height;

	if (interactive_geometry_depth > 0 || con->interactive_transform ||
			con->drag_presentation) {
		sway_animation_cancel_geometry(con);
		return;
	}
	if (!config || !config->animations_enabled || con->open_animation ||
			con->current.fullscreen_mode != FULLSCREEN_NONE ||
			con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return;
	}
	bool moved = fabs(dx) >= 1.0 || fabs(dy) >= 1.0;
	bool resized = width > 0 && height > 0 &&
		(old_w != width || old_h != height);
	bool animate_move = moved && con->window_animation_move.enabled;
	bool animate_resize = resized && con->window_animation_resize.enabled;
	/* Scaling is centered on the new bounds, so a combined move+resize
	 * animation must translate by the change in center, not by the change in
	 * top-left. For a same-size move these are equal; for a centered resize
	 * such as scrolling-column maximize the top-left delta would double-count
	 * the scaling and pin one edge to its final position. */
	double center_dx = (old_x + old_w / 2.0) -
		(gx + width / 2.0);
	double center_dy = (old_y + old_h / 2.0) -
		(gy + height / 2.0);
	if (!animate_move && !animate_resize) {
		return;
	}
	const struct sway_animation_config *cfg = animate_move ?
		&con->window_animation_move : &con->window_animation_resize;
	sway_animation_cancel_geometry(con);
	struct sway_animation *anim = animation_create(con, con->effect,
		animate_resize ? SWAY_ANIM_WINDOWS_RESIZE :
		SWAY_ANIM_WINDOWS_MOVE, false, cfg);
	if (!anim) {
		return;
	}
	anim->event = animate_move ? SWAY_ANIM_WINDOWS_MOVE :
		SWAY_ANIM_WINDOWS_RESIZE;
	/* Without a resize animation the scale is fixed at 1, so a move must use
	 * the top-left delta; with scaling active it must use the center delta. */
	double move_offset_x = animate_resize ? center_dx : dx;
	double move_offset_y = animate_resize ? center_dy : dy;
	anim->move_dx = animate_move ? move_offset_x : 0.0;
	anim->move_dy = animate_move ? move_offset_y : 0.0;
	anim->resize_sx = animate_resize && width > 0 ?
		(double)old_w / (double)width : 1.0;
	anim->resize_sy = animate_resize && height > 0 ?
		(double)old_h / (double)height : 1.0;
	con->geometry_animation = anim;
	animation_apply(anim, anim->start_ms);
}

// --- close snapshot cloning ------------------------------------------------

static bool clone_point_accepts_input(struct blacksway_scene_buffer *buffer,
		double *sx, double *sy) {
	(void)buffer;
	(void)sx;
	(void)sy;
	return false;
}

static struct blacksway_scene_node *clone_node(
		struct blacksway_scene_node *src,
		struct blacksway_scene_tree *dst_parent, bool *any) {
	if (!src || !src->enabled) {
		return NULL;
	}
	switch (src->type) {
	case BLACKSWAY_SCENE_NODE_TREE: {
		struct blacksway_scene_tree *src_tree =
			blacksway_scene_tree_from_node(src);
		struct blacksway_scene_tree *dst =
			blacksway_scene_tree_create(dst_parent);
		if (!dst) {
			return NULL;
		}
		blacksway_scene_node_set_position(&dst->node, src->x, src->y);
		blacksway_scene_node_set_effect_part(&dst->node, src->effect_part);
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &src_tree->children, link) {
			clone_node(child, dst, any);
		}
		*any = true;
		return &dst->node;
	}
	case BLACKSWAY_SCENE_NODE_EFFECT: {
		struct blacksway_scene_effect *src_effect =
			blacksway_scene_effect_from_node(src);
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &src_effect->tree.children, link) {
			clone_node(child, dst_parent, any);
		}
		return NULL;
	}
	case BLACKSWAY_SCENE_NODE_RECT: {
		struct blacksway_scene_rect *src_rect =
			blacksway_scene_rect_from_node(src);
		struct blacksway_scene_rect *dst = blacksway_scene_rect_create(
			dst_parent, src_rect->width, src_rect->height,
			(float[4]){0, 0, 0, 1});
		if (!dst) {
			return NULL;
		}
		if (src_rect->fill.type == FILL_SOLID_COLOR) {
			blacksway_scene_rect_set_color(dst,
				src_rect->fill.solid_color);
		} else {
			blacksway_scene_rect_set_gradient(dst, src_rect->fill.gradient);
		}
		blacksway_scene_rect_set_corner_radii(dst, src_rect->corners);
		blacksway_scene_rect_set_clipped_region(dst,
			src_rect->clipped_region);
		dst->accepts_input = false;
		blacksway_scene_node_set_position(&dst->node, src->x, src->y);
		blacksway_scene_node_set_effect_part(&dst->node,
			src->effect_part);
		*any = true;
		return &dst->node;
	}
	case BLACKSWAY_SCENE_NODE_SHADOW: {
		struct blacksway_scene_shadow *src_shadow =
			blacksway_scene_shadow_from_node(src);
		struct blacksway_scene_shadow *dst =
			blacksway_scene_shadow_create(dst_parent,
				src_shadow->width, src_shadow->height,
				src_shadow->corner_radius, src_shadow->blur_sigma,
				src_shadow->color);
		if (!dst) {
			return NULL;
		}
		blacksway_scene_shadow_set_clipped_region(dst,
			src_shadow->clipped_region);
		blacksway_scene_node_set_position(&dst->node, src->x, src->y);
		blacksway_scene_node_set_effect_part(&dst->node,
			src->effect_part);
		*any = true;
		return &dst->node;
	}
	case BLACKSWAY_SCENE_NODE_BUFFER: {
		struct blacksway_scene_buffer *src_buf =
			blacksway_scene_buffer_from_node(src);
		if (!src_buf->buffer) {
			return NULL;
		}
		struct blacksway_scene_buffer *dst =
			blacksway_scene_buffer_create(dst_parent, NULL);
		if (!dst) {
			return NULL;
		}
		if (src_buf->dst_width > 0 && src_buf->dst_height > 0) {
			blacksway_scene_buffer_set_dest_size(dst,
				src_buf->dst_width, src_buf->dst_height);
		}
		blacksway_scene_buffer_set_source_box(dst, &src_buf->src_box);
		blacksway_scene_buffer_set_transform(dst, src_buf->transform);
		blacksway_scene_buffer_set_filter_mode(dst, src_buf->filter_mode);
		blacksway_scene_buffer_set_transfer_function(dst,
			src_buf->transfer_function);
		blacksway_scene_buffer_set_primaries(dst, src_buf->primaries);
		blacksway_scene_buffer_set_color_encoding(dst,
			src_buf->color_encoding);
		blacksway_scene_buffer_set_color_range(dst,
			src_buf->color_range);
		blacksway_scene_buffer_set_opacity(dst, src_buf->opacity);
		blacksway_scene_buffer_set_corner_radii(dst, src_buf->corners);
		blacksway_scene_buffer_set_opaque_region(dst,
			&src_buf->opaque_region);
		blacksway_scene_buffer_set_buffer(dst, src_buf->buffer);
		dst->point_accepts_input = clone_point_accepts_input;
		blacksway_scene_node_set_position(&dst->node, src->x, src->y);
		blacksway_scene_node_set_effect_part(&dst->node,
			src->effect_part);
		scene_descriptor_assign(&dst->node,
			SWAY_SCENE_DESC_SAVED_BUFFER, dst_parent);
		*any = true;
		return &dst->node;
	}
	case BLACKSWAY_SCENE_NODE_BLUR:
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:
		return NULL;
	}
	return NULL;
}

static void start_container_snapshot(struct sway_container *con,
		const struct sway_animation_config *cfg,
		enum sway_animation_event event,
		double slide_x, double slide_y, bool custom_slide) {
	if (!animations_initialized || !con || !con->effect) {
		return;
	}
	if (!config->animations_enabled || !animation_config_has_effect(cfg)) {
		return;
	}
	if (!root || !root->layers.animations) {
		return;
	}

	bool fullscreen_like = false;
	int source_x = 0, source_y = 0;
	int width = con->effect->width;
	int height = con->effect->height;
	struct blacksway_scene_node *content_root =
		&con->view->scene_tree->node;
	if (con->view && con->view->scene_tree &&
			con->view->scene_tree->node.parent != con->content_tree) {
		fullscreen_like = true;
		if (!blacksway_scene_node_coords(content_root,
				&source_x, &source_y)) {
			return;
		}
		width = con->current.width > 0 ? (int)con->current.width :
			con->current.content_width;
		height = con->current.height > 0 ? (int)con->current.height :
			con->current.content_height;
	} else if (!blacksway_scene_node_coords(&con->effect->tree.node,
			&source_x, &source_y)) {
		return;
	}
	if (width <= 0 || height <= 0) {
		width = con->current.width;
		height = con->current.height;
	}
	if (width <= 0 || height <= 0) {
		return;
	}

	struct blacksway_scene_effect *snapshot =
		blacksway_scene_effect_create(root->layers.animations,
			width, height);
	if (!snapshot) {
		return;
	}
	blacksway_scene_node_set_position(&snapshot->tree.node,
		source_x, source_y);
	blacksway_scene_effect_set_include_parts(snapshot,
		BLACKSWAY_SCENE_EFFECT_PART_ALL);

	bool any = false;
	if (fullscreen_like) {
		clone_node(content_root, &snapshot->tree, &any);
	} else {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &con->effect->tree.children, link) {
			clone_node(child, &snapshot->tree, &any);
		}
	}
	struct blacksway_scene_effect_extra *extra;
	wl_list_for_each(extra, &con->effect->extra_nodes, link) {
		if (!extra->node) {
			continue;
		}
		int px = 0, py = 0;
		blacksway_scene_node_coords(extra->node, &px, &py);
		struct blacksway_scene_node *cloned =
			clone_node(extra->node, &snapshot->tree, &any);
		if (cloned) {
			blacksway_scene_node_set_position(cloned,
				px - source_x, py - source_y);
			blacksway_scene_node_set_effect_part(cloned,
				BLACKSWAY_SCENE_EFFECT_PART_POPUPS);
		}
	}
	if (!any) {
		blacksway_scene_node_destroy(&snapshot->tree.node);
		return;
	}

	struct blacksway_scene_blur *blur_clone = NULL;
	if (!fullscreen_like && con->blur && con->blur->node.enabled &&
			con->blur->width > 0 && con->blur->height > 0 &&
			blacksway_scene_blur_get_transparency_mask_source(
				con->blur) == NULL) {
		int bx = 0, by = 0;
		if (blacksway_scene_node_coords(&con->blur->node, &bx, &by)) {
			blur_clone = blacksway_scene_blur_create(
				root->layers.animations,
				con->blur->width, con->blur->height);
			if (blur_clone) {
				blacksway_scene_blur_set_corner_radii(blur_clone,
					con->blur->corners);
				blacksway_scene_blur_set_clipped_region(blur_clone,
					con->blur->clipped_region);
				if (con->blur->region_set) {
					blacksway_scene_blur_set_region(blur_clone,
						&con->blur->region);
				}
				blacksway_scene_blur_set_alpha(blur_clone,
					con->blur->alpha);
				blacksway_scene_blur_set_strength(blur_clone,
					con->blur->strength);
				blacksway_scene_blur_set_should_only_blur_bottom_layer(
					blur_clone,
					con->blur->should_only_blur_bottom_layer);
				blacksway_scene_blur_set_ignore_alpha_threshold(
					blur_clone,
					con->blur->ignore_alpha_threshold);
				blacksway_scene_blur_set_effects(blur_clone,
					con->blur->noise, con->blur->saturation);
				blacksway_scene_node_set_position(
					&blur_clone->node, bx, by);
				blacksway_scene_node_lower_to_bottom(
					&blur_clone->node);
			}
		}
	}

	struct sway_animation *anim = animation_create(NULL, snapshot,
		event, true, cfg);
	if (!anim) {
		if (blur_clone) {
			blacksway_scene_node_destroy(&blur_clone->node);
		}
		blacksway_scene_node_destroy(&snapshot->tree.node);
		return;
	}
	anim->owned_blur = blur_clone;
	animation_set_output(anim, animation_container_output(con));
	if (event == SWAY_ANIM_WINDOWS_CLOSE && con->current.workspace) {
		anim->workspace_id = con->current.workspace->node.id;
	}
	anim->workspace_visible = true;
	anim->slide_x = slide_x;
	anim->slide_y = slide_y;
	anim->custom_slide = custom_slide;
	anim->owned_node = &snapshot->tree.node;
	anim->window_shader = con->window_effect;
	if (anim->window_shader) {
		blacksway_fx_shader_ref(anim->window_shader);
	}
	blacksway_scene_effect_set_shader(snapshot, anim->window_shader);
	blacksway_scene_effect_autosize(snapshot);
	animation_apply(anim, anim->start_ms);
}

void sway_animation_start_close(struct sway_container *con) {
	if (!con || !animations_initialized) {
		return;
	}
	sway_animation_cancel_open(con);
	sway_animation_cancel_geometry(con);
	start_container_snapshot(con, &con->window_animation_close,
		SWAY_ANIM_WINDOWS_CLOSE, 0.0, 0.0, false);
}

void sway_animation_start_scratchpad_hide(struct sway_container *con) {
	if (!con || !animations_initialized) {
		return;
	}
	sway_animation_cancel_open(con);
	sway_animation_cancel_geometry(con);
	start_container_snapshot(con, &con->window_animation_scratchpad,
		SWAY_ANIM_SCRATCHPAD, 0.0, 0.0, false);
}

static void start_workspace_container_anim(struct sway_container *con,
		bool closing, const struct sway_animation_config *cfg,
		double slide_x, double slide_y) {
	if (!con) {
		return;
	}
	if (con->view) {
		sway_animation_cancel_open(con);
		sway_animation_cancel_geometry(con);
		if (closing) {
			start_container_snapshot(con, cfg, SWAY_ANIM_WORKSPACES,
				slide_x, slide_y, true);
		} else {
			start_live_animation(con, con->effect, SWAY_ANIM_WORKSPACES,
				cfg, slide_x, slide_y, true);
		}
		return;
	}
	list_t *children = con->current.children;
	if (!children) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		start_workspace_container_anim(children->items[i], closing,
			cfg, slide_x, slide_y);
	}
}

void sway_animation_workspace_switch(struct sway_workspace *workspace) {
	if (!animations_initialized || !workspace || !config ||
			!config->animations_enabled) {
		return;
	}
	const struct sway_animation_config *cfg =
		&config->window_animation_workspace;
	if (!animation_config_has_effect(cfg)) {
		return;
	}
	struct sway_output *output = workspace->output;
	if (!output) {
		return;
	}
	struct sway_workspace *old = output_get_active_workspace(output);
	if (!old || old == workspace) {
		return;
	}
	int old_idx = -1, new_idx = -1;
	for (int i = 0; i < output->workspaces->length; ++i) {
		if (output->workspaces->items[i] == old) {
			old_idx = i;
		}
		if (output->workspaces->items[i] == workspace) {
			new_idx = i;
		}
	}
	int dir = (new_idx >= 0 && old_idx >= 0 && new_idx < old_idx) ? -1 : 1;
	double width = output->width > 0 ? output->width : 1280.0;

	for (int i = 0; i < old->tiling->length; ++i) {
		start_workspace_container_anim(old->tiling->items[i], true, cfg,
			-dir * width, 0.0);
	}
	for (int i = 0; i < old->floating->length; ++i) {
		start_workspace_container_anim(old->floating->items[i], true, cfg,
			-dir * width, 0.0);
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		start_workspace_container_anim(workspace->tiling->items[i], false,
			cfg, dir * width, 0.0);
	}
	for (int i = 0; i < workspace->floating->length; ++i) {
		start_workspace_container_anim(workspace->floating->items[i], false,
			cfg, dir * width, 0.0);
	}
}

void sway_animation_start_layer(struct sway_layer_surface *surface,
		bool closing) {
	if (!animations_initialized || !surface || !surface->effect ||
			!config || !config->animations_enabled) {
		return;
	}
	const struct sway_animation_config *cfg =
		&config->window_animation_layer;
	if (!animation_config_has_effect(cfg)) {
		return;
	}
	struct blacksway_scene_effect *effect = surface->effect;
	sway_animation_cancel_effect(effect);
	int width = surface->layer_surface->surface->current.width;
	int height = surface->layer_surface->surface->current.height;
	if (width <= 0 || height <= 0) {
		return;
	}
	if (!closing) {
		blacksway_scene_effect_set_size(effect, width, height);
		blacksway_scene_effect_autosize(effect);
		struct sway_animation *anim = animation_create(NULL, effect,
			SWAY_ANIM_LAYERS, false, cfg);
		if (anim) {
			animation_set_output(anim, surface->output);
			anim->live_blur = surface->blur_node;
			animation_apply(anim, anim->start_ms);
		}
		return;
	}
	if (!root || !root->layers.animations) {
		return;
	}
	int source_x = 0, source_y = 0;
	if (!blacksway_scene_node_coords(&effect->tree.node,
			&source_x, &source_y)) {
		return;
	}
	struct blacksway_scene_effect *snapshot =
		blacksway_scene_effect_create(root->layers.animations,
			width, height);
	if (!snapshot) {
		return;
	}
	blacksway_scene_node_set_position(&snapshot->tree.node,
		source_x, source_y);
	blacksway_scene_effect_set_include_parts(snapshot,
		BLACKSWAY_SCENE_EFFECT_PART_ALL);
	bool any = false;
	struct blacksway_scene_node *child;
	wl_list_for_each(child, &effect->tree.children, link) {
		clone_node(child, &snapshot->tree, &any);
	}
	if (!any) {
		blacksway_scene_node_destroy(&snapshot->tree.node);
		return;
	}
	struct blacksway_scene_blur *blur_clone = NULL;
	if (surface->blur_node && surface->blur_node->node.enabled &&
			surface->blur_node->width > 0 &&
			surface->blur_node->height > 0 &&
			blacksway_scene_blur_get_transparency_mask_source(
				surface->blur_node) == NULL) {
		int bx = 0, by = 0;
		if (blacksway_scene_node_coords(&surface->blur_node->node,
				&bx, &by)) {
			blur_clone = blacksway_scene_blur_create(
				root->layers.animations,
				surface->blur_node->width,
				surface->blur_node->height);
			if (blur_clone) {
				blacksway_scene_blur_set_corner_radii(blur_clone,
					surface->blur_node->corners);
				blacksway_scene_blur_set_clipped_region(blur_clone,
					surface->blur_node->clipped_region);
				if (surface->blur_node->region_set) {
					blacksway_scene_blur_set_region(blur_clone,
						&surface->blur_node->region);
				}
				blacksway_scene_blur_set_alpha(blur_clone,
					surface->blur_node->alpha);
				blacksway_scene_blur_set_strength(blur_clone,
					surface->blur_node->strength);
				blacksway_scene_blur_set_should_only_blur_bottom_layer(
					blur_clone,
					surface->blur_node->should_only_blur_bottom_layer);
				blacksway_scene_blur_set_ignore_alpha_threshold(
					blur_clone,
					surface->blur_node->ignore_alpha_threshold);
				blacksway_scene_blur_set_effects(blur_clone,
					surface->blur_node->noise,
					surface->blur_node->saturation);
				blacksway_scene_node_set_position(
					&blur_clone->node, bx, by);
				blacksway_scene_node_lower_to_bottom(
					&blur_clone->node);
			}
		}
	}
	struct sway_animation *anim = animation_create(NULL, snapshot,
		SWAY_ANIM_LAYERS, true, cfg);
	if (!anim) {
		if (blur_clone) {
			blacksway_scene_node_destroy(&blur_clone->node);
		}
		blacksway_scene_node_destroy(&snapshot->tree.node);
		return;
	}
	anim->owned_node = &snapshot->tree.node;
	anim->owned_blur = blur_clone;
	animation_set_output(anim, surface->output);
	blacksway_scene_effect_autosize(snapshot);
	animation_apply(anim, anim->start_ms);
}
