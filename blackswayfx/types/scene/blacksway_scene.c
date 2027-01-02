#include <assert.h>
#include <math.h>
#include <pixman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/backend.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/drm_syncobj.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_color_management_v1.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_damage_ring.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <wlr/util/transform.h>
#include <GLES2/gl2.h>

#include "render/color.h"
#include "render/pass.h"
#include "render/tracy.h"
#include "render/egl.h"
#include "render/fx_renderer/fx_renderer.h"
#include "render/fx_renderer/shaders.h"
#include "blackswayfx/render/fx_renderer/fx_offscreen_buffers.h"
#include "blackswayfx/render/fx_renderer/fx_renderer.h"
#include "blackswayfx/render/pass.h"
#include "blackswayfx/types/fx/blur_data.h"
#include "blackswayfx/types/fx/clipped_region.h"
#include "blackswayfx/types/blacksway_scene.h"
#include "types/fx/clipped_region.h"
#include "types/wlr_output.h"
#include "types/blacksway_scene.h"

#include "util/array.h"
#include "util/env.h"
#include "util/matrix.h"
#include "util/time.h"

#include <wlr/config.h>

#if WLR_HAS_XWAYLAND
#include <wlr/xwayland/xwayland.h>
#endif

static bool scene_animation_trace_enabled(void) {
	static int cached = -1;
	if (cached < 0) {
		const char *value = getenv("SWAY_ANIMATION_TRACE");
		cached = value != NULL && (strcmp(value, "1") == 0 ||
			strcmp(value, "yes") == 0 || strcmp(value, "true") == 0 ||
			strcmp(value, "on") == 0 || strcmp(value, "enable") == 0) ? 1 : 0;
	}
	return cached == 1;
}

static bool scene_perf_stats_enabled(void) {
	static int cached = -1;
	if (cached < 0) {
		const char *value = getenv("SWAY_PERF_STATS");
		cached = value != NULL && (strcmp(value, "1") == 0 ||
			strcmp(value, "yes") == 0 || strcmp(value, "true") == 0 ||
			strcmp(value, "on") == 0 || strcmp(value, "enable") == 0) ? 1 : 0;
	}
	return cached == 1;
}

static uint64_t scene_perf_blur_region_updates;
static uint64_t scene_perf_frames;
static uint64_t scene_perf_render_nodes_sum;
static uint64_t scene_perf_render_nodes_max;
static uint64_t scene_perf_blur_nodes_sum;
static uint64_t scene_perf_list_ns_sum;

static void scene_perf_stats_record(struct blacksway_scene_output *scene_output,
		int list_len, uint64_t list_ns, uint64_t blur_nodes) {
	if (!scene_perf_stats_enabled()) {
		return;
	}
	scene_perf_frames++;
	scene_perf_render_nodes_sum += (uint64_t)list_len;
	if ((uint64_t)list_len > scene_perf_render_nodes_max) {
		scene_perf_render_nodes_max = (uint64_t)list_len;
	}
	scene_perf_blur_nodes_sum += blur_nodes;
	scene_perf_list_ns_sum += list_ns;
	if (scene_perf_frames < 120) {
		return;
	}
	uint64_t capture_entries = 0;
	uint64_t capture_bytes = 0;
	uint64_t total_entries = 0;
	uint64_t total_bytes = 0;
	struct wlr_renderer *renderer = scene_output->output->renderer;
	if (renderer && wlr_renderer_is_fx(renderer)) {
		struct fx_renderer *fxr = fx_get_renderer(renderer);
		struct fx_effect_buffer *entry;
		wl_list_for_each(entry, &fxr->effect_buffers, link) {
			uint64_t bytes = (uint64_t)entry->width *
				(uint64_t)entry->height * 4u;
			total_entries++;
			total_bytes += bytes;
			if (entry->slot >= 2) {
				capture_entries++;
				capture_bytes += bytes;
			}
		}
	}
	double frames = (double)scene_perf_frames;
	wlr_log(WLR_INFO, "PERFSTATS scene output=%s frames=%llu "
		"render_nodes_avg=%.1f render_nodes_max=%llu "
		"blur_nodes_avg=%.1f list_build_us_avg=%.1f "
		"effect_buffers=%llu effect_bytes=%llu "
		"capture_cache_entries=%llu capture_cache_bytes=%llu "
		"blur_region_updates=%llu",
		scene_output->output->name,
		(unsigned long long)scene_perf_frames,
		(double)scene_perf_render_nodes_sum / frames,
		(unsigned long long)scene_perf_render_nodes_max,
		(double)scene_perf_blur_nodes_sum / frames,
		(double)scene_perf_list_ns_sum / frames / 1000.0,
		(unsigned long long)total_entries,
		(unsigned long long)total_bytes,
		(unsigned long long)capture_entries,
		(unsigned long long)capture_bytes,
		(unsigned long long)scene_perf_blur_region_updates);
	scene_perf_frames = 0;
	scene_perf_render_nodes_sum = 0;
	scene_perf_render_nodes_max = 0;
	scene_perf_blur_nodes_sum = 0;
	scene_perf_list_ns_sum = 0;
	scene_perf_blur_region_updates = 0;
}

static uint32_t next_effect_capture_slot = 2;
static uint64_t next_effect_capture_use = 1;

static void scene_effect_invalidate_captures(
		struct blacksway_scene_effect *effect) {
	for (size_t i = 0; i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
		effect->capture_caches[i].valid = false;
	}
}

static struct fx_renderer *scene_effect_current_renderer(
		struct blacksway_scene_effect *effect,
		struct blacksway_scene *scene) {
	uint64_t renderer_ids[BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS] = {0};
	bool any = false;
	for (size_t i = 0; i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
		renderer_ids[i] = effect->capture_caches[i].renderer_id;
		any |= renderer_ids[i] != 0;
	}
	if (!any) {
		return NULL;
	}
	struct blacksway_scene_output *scene_output;
	wl_list_for_each(scene_output, &scene->outputs, link) {
		struct wlr_renderer *renderer = scene_output->output->renderer;
		if (!renderer || !wlr_renderer_is_fx(renderer)) {
			continue;
		}
		struct fx_renderer *fxr = fx_get_renderer(renderer);
		for (size_t i = 0; i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
			if (renderer_ids[i] == fxr->instance_id) {
				return fxr;
			}
		}
	}
	return NULL;
}

static void scene_effect_release_capture_caches(
		struct blacksway_scene_effect *effect,
		struct blacksway_scene *scene) {
	struct fx_renderer *fxr = scene_effect_current_renderer(effect, scene);
	if (!fxr) {
		return;
	}
	for (size_t i = 0; i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
		fx_renderer_release_effect_buffer_slot(fxr,
			(int)(effect->capture_cache_slot_base + i));
	}
}

#define DMABUF_FEEDBACK_DEBOUNCE_FRAMES  30
#define HIGHLIGHT_DAMAGE_FADEOUT_TIME   250

bool blacksway_scene_rect_fill_is_opaque(struct blacksway_scene_rect_fill const* const fill) {
	switch(fill->type) {
	case FILL_SOLID_COLOR: {
		return fill->solid_color[3] == 1.0;	
	} break;

	case FILL_GRADIENT: {
		struct fx_gradient const* const gradient = &fill->gradient;
		for(int32_t i = 0; i < gradient->colors_size; i += 1) {
			if(gradient->colors[4 * i + 3] != 1.0) {
				return false;	
			}
		}
		return true;
	} break;
	}
	// Unreachable.
	abort();
}

bool blacksway_scene_rect_fill_is_invisible(struct blacksway_scene_rect_fill const* fill) {
	switch(fill->type) {
	case FILL_SOLID_COLOR: {
		return fill->solid_color[3] == 0.0;	
	} break;

	case FILL_GRADIENT: {
		struct fx_gradient const* const gradient = &fill->gradient;
		for(int32_t i = 0; i < gradient->colors_size; i += 1) {
			if(gradient->colors[4 * i + 3] != 0.0) {
				return false;	
			}
		}
		return true;
	} break;
	}
	// Unreachable.
	abort();
}

bool blacksway_scene_rect_fill_is_black(struct blacksway_scene_rect_fill const* fill) {
	switch(fill->type) {
	case FILL_SOLID_COLOR: {
		float const* const color = fill->solid_color;
		return color[0] == 0.0 && color[1] == 0.0 && color[2] == 0.0;	
	} break;

	case FILL_GRADIENT: {
		struct fx_gradient const* const gradient = &fill->gradient;
		for(int32_t i = 0; i < gradient->colors_size; i += 1) {
			float const* const color = gradient->colors + (4 * i);
            bool const black = color[0] == 0.0 && color[1] == 0.0 && 
				               color[2] == 0.0;
			if(!black) {
				return false;	
			}
		}
		return true;
	} break;
	}
	// Unreachable.
	abort();
}

struct blacksway_scene_tree *blacksway_scene_tree_from_node(struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_TREE);
	struct blacksway_scene_tree *tree = wl_container_of(node, tree, node);
	return tree;
}

struct blacksway_scene_rect *blacksway_scene_rect_from_node(struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_RECT);
	struct blacksway_scene_rect *rect = wl_container_of(node, rect, node);
	return rect;
}

struct blacksway_scene_optimized_blur *blacksway_scene_optimized_blur_from_node(
		struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR);
	struct blacksway_scene_optimized_blur *blur_node =
		wl_container_of(node, blur_node, node);
	return blur_node;
}

struct blacksway_scene_buffer *blacksway_scene_buffer_from_node(
		struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_BUFFER);
	struct blacksway_scene_buffer *buffer = wl_container_of(node, buffer, node);
	return buffer;
}

struct blacksway_scene_shadow *blacksway_scene_shadow_from_node(struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_SHADOW);
	struct blacksway_scene_shadow *shadow = wl_container_of(node, shadow, node);
	return shadow;
}

struct blacksway_scene_blur *blacksway_scene_blur_from_node(struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_BLUR);
	struct blacksway_scene_blur *blur = wl_container_of(node, blur, node);
	return blur;
}

struct blacksway_scene_effect *blacksway_scene_effect_from_node(
		struct blacksway_scene_node *node) {
	assert(node->type == BLACKSWAY_SCENE_NODE_EFFECT);
	struct blacksway_scene_effect *effect = wl_container_of(node, effect, tree.node);
	return effect;
}

struct blacksway_scene *scene_node_get_root(struct blacksway_scene_node *node) {
	struct blacksway_scene_tree *tree;
	if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
		tree = blacksway_scene_tree_from_node(node);
	} else {
		tree = node->parent;
	}

	while (tree->node.parent != NULL) {
		tree = tree->node.parent;
	}
	struct blacksway_scene *scene = wl_container_of(tree, scene, tree);
	return scene;
}

static void scene_node_init(struct blacksway_scene_node *node,
		enum blacksway_scene_node_type type, struct blacksway_scene_tree *parent) {
	*node = (struct blacksway_scene_node){
		.type = type,
		.parent = parent,
		.enabled = true,
	};

	wl_list_init(&node->link);

	wl_signal_init(&node->events.destroy);
	pixman_region32_init(&node->visible);

	if (parent != NULL) {
		wl_list_insert(parent->children.prev, &node->link);
	}

	wlr_addon_set_init(&node->addons);
}

static struct wl_list *scene_node_get_children(struct blacksway_scene_node *node) {
	if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
		return &blacksway_scene_tree_from_node(node)->children;
	}
	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		return &blacksway_scene_effect_from_node(node)->tree.children;
	}
	return NULL;
}

static bool scene_effect_is_active(const struct blacksway_scene_effect *effect) {
	return effect->shader != NULL || effect->animation.active;
}

static void scene_effect_update_extra_skip(struct blacksway_scene_effect *effect) {
	bool active = scene_effect_is_active(effect);
	struct blacksway_scene_effect_extra *extra;
	wl_list_for_each(extra, &effect->extra_nodes, link) {
		if (extra->node) {
			extra->node->skip_render = active;
		}
	}
}

static void scene_effect_geometry_box(const struct blacksway_scene_effect *effect,
		struct wlr_box *box) {
	*box = effect->bounds;
	if (!effect->animation.active) {
		return;
	}
	const struct blacksway_scene_animation *anim = &effect->animation;
	if (effect->bounds.width <= 0 || effect->bounds.height <= 0) {
		return;
	}
	double scale_x = isfinite(anim->scale_x) && anim->scale_x > 0.0 ?
		anim->scale_x : 1.0;
	double scale_y = isfinite(anim->scale_y) && anim->scale_y > 0.0 ?
		anim->scale_y : 1.0;
	double base_x = effect->bounds.x;
	double base_y = effect->bounds.y;
	double base_w = effect->bounds.width;
	double base_h = effect->bounds.height;
	double w = base_w * scale_x;
	double h = base_h * scale_y;
	double x = base_x + (base_w - w) / 2.0 + anim->offset_x;
	double y = base_y + (base_h - h) / 2.0 + anim->offset_y;
	double min_x = x < base_x ? x : base_x;
	double min_y = y < base_y ? y : base_y;
	double max_x = x + w > base_x + base_w ? x + w : base_x + base_w;
	double max_y = y + h > base_y + base_h ? y + h : base_y + base_h;
	box->x = (int)floor(min_x);
	box->y = (int)floor(min_y);
	box->width = (int)ceil(max_x) - box->x;
	box->height = (int)ceil(max_y) - box->y;
}

static void scene_blur_geometry_box(const struct blacksway_scene_blur *blur,
		struct wlr_box *box) {
	*box = (struct wlr_box){0, 0, blur->width, blur->height};
	if (!blur->animation.active) {
		return;
	}
	const struct blacksway_scene_animation *anim = &blur->animation;
	if (blur->width <= 0 || blur->height <= 0) {
		return;
	}
	double scale_x = isfinite(anim->scale_x) && anim->scale_x > 0.0 ?
		anim->scale_x : 1.0;
	double scale_y = isfinite(anim->scale_y) && anim->scale_y > 0.0 ?
		anim->scale_y : 1.0;
	double base_w = blur->width;
	double base_h = blur->height;
	double w = base_w * scale_x;
	double h = base_h * scale_y;
	double x = (base_w - w) / 2.0 + anim->offset_x;
	double y = (base_h - h) / 2.0 + anim->offset_y;
	double min_x = x < 0 ? x : 0;
	double min_y = y < 0 ? y : 0;
	double max_x = x + w > base_w ? x + w : base_w;
	double max_y = y + h > base_h ? y + h : base_h;
	box->x = (int)floor(min_x);
	box->y = (int)floor(min_y);
	box->width = (int)ceil(max_x) - box->x;
	box->height = (int)ceil(max_y) - box->y;
}

static struct blacksway_scene_effect *scene_node_active_effect(
		struct blacksway_scene_node *node) {
	for (struct blacksway_scene_node *current = node; current;
			current = current->parent ? &current->parent->node : NULL) {
		if (current->type == BLACKSWAY_SCENE_NODE_EFFECT &&
				current->enabled) {
			struct blacksway_scene_effect *effect =
				blacksway_scene_effect_from_node(current);
			if (scene_effect_is_active(effect)) {
				return effect;
			}
		}
	}
	return NULL;
}

static bool scene_node_has_active_effect_ancestor(
		struct blacksway_scene_node *node) {
	for (struct blacksway_scene_node *parent = node->parent ?
			&node->parent->node : NULL; parent; parent = parent->parent ?
			&parent->parent->node : NULL) {
		if (parent->type == BLACKSWAY_SCENE_NODE_EFFECT) {
			struct blacksway_scene_effect *effect =
				blacksway_scene_effect_from_node(parent);
			if (scene_effect_is_active(effect)) {
				return true;
			}
		}
	}
	return false;
}

struct highlight_region {
	pixman_region32_t region;
	struct timespec when;
	struct wl_list link;
};

static void scene_buffer_set_buffer(struct blacksway_scene_buffer *scene_buffer,
	struct wlr_buffer *buffer);
static void scene_buffer_set_texture(struct blacksway_scene_buffer *scene_buffer,
	struct wlr_texture *texture);

void blacksway_scene_node_destroy(struct blacksway_scene_node *node) {
	if (node == NULL) {
		return;
	}

	// We want to call the destroy listeners before we do anything else
	// in case the destroy signal would like to remove children before they
	// are recursively destroyed.
	wl_signal_emit_mutable(&node->events.destroy, NULL);
	wlr_addon_set_finish(&node->addons);

	blacksway_scene_node_set_enabled(node, false);

	struct blacksway_scene *scene = scene_node_get_root(node);
	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);

		uint64_t active = scene_buffer->active_outputs;
		if (active) {
			struct blacksway_scene_output *scene_output;
			wl_list_for_each(scene_output, &scene->outputs, link) {
				if (active & (1ull << scene_output->index)) {
					wl_signal_emit_mutable(&scene_buffer->events.output_leave,
						scene_output);
				}
			}
		}

		scene_buffer_set_buffer(scene_buffer, NULL);
		scene_buffer_set_texture(scene_buffer, NULL);
		pixman_region32_fini(&scene_buffer->opaque_region);
		wlr_drm_syncobj_timeline_unref(scene_buffer->wait_timeline);
		linked_node_destroy(&scene_buffer->blur);

		assert(wl_list_empty(&scene_buffer->events.output_leave.listener_list));
		assert(wl_list_empty(&scene_buffer->events.output_enter.listener_list));
		assert(wl_list_empty(&scene_buffer->events.outputs_update.listener_list));
		assert(wl_list_empty(&scene_buffer->events.output_sample.listener_list));
		assert(wl_list_empty(&scene_buffer->events.frame_done.listener_list));
	} else if (node->type == BLACKSWAY_SCENE_NODE_TREE ||
			node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
			struct blacksway_scene_tree *scene_tree =
				blacksway_scene_tree_from_node(node);
			if (scene_tree == &scene->tree) {
				assert(!node->parent);
				struct blacksway_scene_output *scene_output, *scene_output_tmp;
				wl_list_for_each_safe(scene_output, scene_output_tmp, &scene->outputs, link) {
					blacksway_scene_output_destroy(scene_output);
				}

				wl_list_remove(&scene->linux_dmabuf_v1_destroy.link);
				wl_list_remove(&scene->gamma_control_manager_v1_destroy.link);
				wl_list_remove(&scene->gamma_control_manager_v1_set_gamma.link);
			} else {
				assert(node->parent);
			}
		}
		if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
			struct blacksway_scene_effect *effect =
				blacksway_scene_effect_from_node(node);
			scene_effect_release_capture_caches(effect, scene);
			struct blacksway_scene_effect_extra *extra, *extra_tmp;
			wl_list_for_each_safe(extra, extra_tmp,
					&effect->extra_nodes, link) {
				wl_list_remove(&extra->link);
				wl_list_remove(&extra->node_destroy.link);
				if (extra->node) {
					extra->node->skip_render = false;
				}
				free(extra);
			}
		}
		struct wl_list *children = scene_node_get_children(node);
		struct blacksway_scene_node *child, *child_tmp;
		wl_list_for_each_safe(child, child_tmp, children, link) {
			blacksway_scene_node_destroy(child);
		}
	} else if (node->type == BLACKSWAY_SCENE_NODE_BLUR) {
		struct blacksway_scene_blur *blur = blacksway_scene_blur_from_node(node);
		linked_node_destroy(&blur->transparency_mask_source);
		pixman_region32_fini(&blur->region);
	}

	assert(wl_list_empty(&node->events.destroy.listener_list));

	wl_list_remove(&node->link);
	pixman_region32_fini(&node->visible);
	free(node);
}

static void scene_tree_init(struct blacksway_scene_tree *tree,
		struct blacksway_scene_tree *parent) {
	*tree = (struct blacksway_scene_tree){0};
	scene_node_init(&tree->node, BLACKSWAY_SCENE_NODE_TREE, parent);
	wl_list_init(&tree->children);
}

struct blacksway_scene *blacksway_scene_create(void) {
	struct blacksway_scene *scene = calloc(1, sizeof(*scene));
	if (scene == NULL) {
		return NULL;
	}

	scene_tree_init(&scene->tree, NULL);

	wl_list_init(&scene->outputs);
	wl_list_init(&scene->linux_dmabuf_v1_destroy.link);
	wl_list_init(&scene->gamma_control_manager_v1_destroy.link);
	wl_list_init(&scene->gamma_control_manager_v1_set_gamma.link);

	scene->restack_xwayland_surfaces = true;

	const char *debug_damage_options[] = {
		"none",
		"rerender",
		"highlight",
		NULL
	};

	scene->debug_damage_option = env_parse_switch("BLACKSWAY_SCENE_DEBUG_DAMAGE", debug_damage_options);
	scene->direct_scanout = !env_parse_bool("BLACKSWAY_SCENE_DISABLE_DIRECT_SCANOUT");
	scene->calculate_visibility = !env_parse_bool("BLACKSWAY_SCENE_DISABLE_VISIBILITY");
	scene->highlight_transparent_region = env_parse_bool("BLACKSWAY_SCENE_HIGHLIGHT_TRANSPARENT_REGION");

	scene->blur_data = blur_data_get_default();

	return scene;
}

struct blacksway_scene_tree *blacksway_scene_tree_create(struct blacksway_scene_tree *parent) {
	assert(parent);

	struct blacksway_scene_tree *tree = calloc(1, sizeof(*tree));
	if (tree == NULL) {
		return NULL;
	}

	scene_tree_init(tree, parent);
	return tree;
}

struct blacksway_scene_effect *blacksway_scene_effect_create(
		struct blacksway_scene_tree *parent, int width, int height) {
	assert(parent);
	struct blacksway_scene_effect *effect = calloc(1, sizeof(*effect));
	if (effect == NULL) {
		return NULL;
	}
	scene_tree_init(&effect->tree, parent);
	effect->tree.node.type = BLACKSWAY_SCENE_NODE_EFFECT;
	if (width < 0) {
		width = 0;
	}
	if (height < 0) {
		height = 0;
	}
	effect->width = width;
	effect->height = height;
	effect->include_parts = BLACKSWAY_SCENE_EFFECT_PART_ALL;
	effect->bounds = (struct wlr_box){ .width = width, .height = height };
	effect->capture_bounds =
		(struct wlr_box){ .width = width, .height = height };
	effect->capture_cache_slot_base = next_effect_capture_slot;
	next_effect_capture_slot += BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS;
	wl_list_init(&effect->extra_nodes);
	return effect;
}

typedef bool (*scene_node_box_iterator_func_t)(struct blacksway_scene_node *node,
	int sx, int sy, void *data);

static bool _scene_nodes_in_box(struct blacksway_scene_node *node, struct wlr_box *box,
		scene_node_box_iterator_func_t iterator, void *user_data, int lx, int ly) {
	if (!node->enabled) {
		return false;
	}

	switch (node->type) {
	case BLACKSWAY_SCENE_NODE_TREE:
	case BLACKSWAY_SCENE_NODE_EFFECT:;
		struct wl_list *children = scene_node_get_children(node);
		struct blacksway_scene_node *child;
		wl_list_for_each_reverse(child, children, link) {
			if (_scene_nodes_in_box(child, box, iterator, user_data, lx + child->x, ly + child->y)) {
				return true;
			}
		}
		break;
	case BLACKSWAY_SCENE_NODE_RECT:
	case BLACKSWAY_SCENE_NODE_BUFFER:
	case BLACKSWAY_SCENE_NODE_SHADOW:
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:
	case BLACKSWAY_SCENE_NODE_BLUR:;
		struct wlr_box node_box = { .x = lx, .y = ly };
		scene_node_get_size(node, &node_box.width, &node_box.height);

		if (wlr_box_intersection(&node_box, &node_box, box) &&
				iterator(node, lx, ly, user_data)) {
			return true;
		}
		break;
	}

	return false;
}

static bool scene_nodes_in_box(struct blacksway_scene_node *node, struct wlr_box *box,
		scene_node_box_iterator_func_t iterator, void *user_data) {
	int x, y;
	blacksway_scene_node_coords(node, &x, &y);

	return _scene_nodes_in_box(node, box, iterator, user_data, x, y);
}

static pixman_region32_t create_corner_location_region(struct fx_corner_radii corners, int x, int y, int width, int height) {
	pixman_region32_t corner_region;
	pixman_region32_init(&corner_region);
	if (corners.top_left) {
		pixman_region32_union_rect(&corner_region, &corner_region, x, y, corners.top_left, corners.top_left);
	}

	if (corners.top_right) {
		pixman_region32_union_rect(&corner_region, &corner_region, x + (width - corners.top_right), y,
			corners.top_right, corners.top_right);
	}

	if (corners.bottom_left) {
		pixman_region32_union_rect(&corner_region, &corner_region, x, y + (height - corners.bottom_left),
			corners.bottom_left, corners.bottom_left);
	}

	if (corners.bottom_right) {
		pixman_region32_union_rect(&corner_region, &corner_region,
			x + (width - corners.bottom_right), y + (height - corners.bottom_right),
			corners.bottom_right, corners.bottom_right);
	}

	return corner_region;
}

static void scene_node_opaque_region(struct blacksway_scene_node *node, int x, int y,
		pixman_region32_t *opaque) {
	if ((node->type == BLACKSWAY_SCENE_NODE_EFFECT &&
			scene_effect_is_active(
				blacksway_scene_effect_from_node(node))) ||
			scene_node_has_active_effect_ancestor(node)) {
		return;
	}
	int width, height;
	scene_node_get_size(node, &width, &height);

	if (node->type == BLACKSWAY_SCENE_NODE_RECT) {
		struct blacksway_scene_rect *scene_rect = blacksway_scene_rect_from_node(node);
		if (!blacksway_scene_rect_fill_is_opaque(&scene_rect->fill)) {
			return;
		}

		pixman_region32_fini(opaque);
		pixman_region32_init_rect(opaque, x, y, width, height);

		// subtract corners from opaque region
		if (!fx_corner_radii_is_empty(&scene_rect->corners)) {
			pixman_region32_t corners = create_corner_location_region(scene_rect->corners, x, y, width, height);
			pixman_region32_subtract(opaque, opaque, &corners);
			pixman_region32_fini(&corners);
		}

		// subtract clipped area from opaque region
		if (!wlr_box_empty(&scene_rect->clipped_region.area)) {
			struct wlr_box *clipped = &scene_rect->clipped_region.area;
			pixman_region32_t clipped_region;
			pixman_region32_init_rect(&clipped_region, clipped->x + x, clipped->y + y,
					clipped->width, clipped->height);
			pixman_region32_subtract(opaque, opaque, &clipped_region);
			pixman_region32_fini(&clipped_region);
		}
		return;
	} else if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);

		if (!scene_buffer->buffer) {
			return;
		}

		if (scene_buffer->opacity != 1) {
			return;
		}

		if (!scene_buffer->buffer_is_opaque) {
			pixman_region32_copy(opaque, &scene_buffer->opaque_region);
			pixman_region32_intersect_rect(opaque, opaque, 0, 0, width, height);
			pixman_region32_translate(opaque, x, y);
		} else {
			pixman_region32_fini(opaque);
			pixman_region32_init_rect(opaque, x, y, width, height);
		}

		// subtract the corners from the opaque region
		if (!fx_corner_radii_is_empty(&scene_buffer->corners)) {
			pixman_region32_t corners = create_corner_location_region(scene_buffer->corners, x, y, width, height);
			pixman_region32_subtract(opaque, opaque, &corners);
			pixman_region32_fini(&corners);
		}

		return;
	} else if (node->type == BLACKSWAY_SCENE_NODE_SHADOW) {
		// TODO: test & handle case of blur sigma = 0 and color[3] = 1?
		return;
	} else if (node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR || node->type == BLACKSWAY_SCENE_NODE_BLUR) {
		// Always transparent
		return;
	}

	pixman_region32_fini(opaque);
	pixman_region32_init_rect(opaque, x, y, width, height);
}

struct scene_update_data {
	pixman_region32_t *visible;
	const pixman_region32_t *update_region;
	struct wlr_box update_box;
	struct wl_list *outputs;
	bool calculate_visibility;
	bool restack_xwayland_surfaces;

#if WLR_HAS_XWAYLAND
	struct wlr_xwayland_surface *restack_above;
#endif
};

static uint32_t region_area(const pixman_region32_t *region) {
	uint32_t area = 0;

	int nrects;
	pixman_box32_t *rects = pixman_region32_rectangles(region, &nrects);
	for (int i = 0; i < nrects; ++i) {
		area += (rects[i].x2 - rects[i].x1) * (rects[i].y2 - rects[i].y1);
	}

	return area;
}

static void scale_region(pixman_region32_t *region, float scale, bool round_up) {
	wlr_region_scale(region, region, scale);

	if (round_up && floor(scale) != scale) {
		wlr_region_expand(region, region, 1);
	}
}

struct render_data {
	enum wl_output_transform transform;
	float scale;
	struct wlr_box logical;
	int trans_width, trans_height;

	struct blacksway_scene_output *output;

	struct wlr_render_pass *render_pass;
	pixman_region32_t damage;
};

static void logical_to_buffer_coords(pixman_region32_t *region, const struct render_data *data,
		bool round_up) {
	enum wl_output_transform transform = wlr_output_transform_invert(data->transform);
	scale_region(region, data->scale, round_up);
	wlr_region_transform(region, region, transform, data->trans_width, data->trans_height);
}

static void output_to_buffer_coords(pixman_region32_t *damage, struct wlr_output *output) {
	int width, height;
	wlr_output_transformed_resolution(output, &width, &height);

	wlr_region_transform(damage, damage,
		wlr_output_transform_invert(output->transform), width, height);
}

static int scale_length(int length, int offset, float scale) {
	return round((offset + length) * scale) - round(offset * scale);
}

static void scale_box(struct wlr_box *box, float scale) {
	box->width = scale_length(box->width, box->x, scale);
	box->height = scale_length(box->height, box->y, scale);
	box->x = round(box->x * scale);
	box->y = round(box->y * scale);
}

static void transform_output_box(struct wlr_box *box, const struct render_data *data) {
	enum wl_output_transform transform = wlr_output_transform_invert(data->transform);
	scale_box(box, data->scale);
	wlr_box_transform(box, box, transform, data->trans_width, data->trans_height);
}

static void scene_output_damage(struct blacksway_scene_output *scene_output,
		const pixman_region32_t *damage) {
	struct wlr_output *output = scene_output->output;

	pixman_region32_t clipped;
	pixman_region32_init(&clipped);
	pixman_region32_intersect_rect(&clipped, damage, 0, 0, output->width, output->height);

	if (!pixman_region32_empty(&clipped)) {
		wlr_output_schedule_frame(scene_output->output);
		wlr_damage_ring_add(&scene_output->damage_ring, &clipped);

		pixman_region32_union(&scene_output->pending_commit_damage,
			&scene_output->pending_commit_damage, &clipped);
	}

	pixman_region32_fini(&clipped);
}

static void scene_output_damage_whole(struct blacksway_scene_output *scene_output) {
	struct wlr_output *output = scene_output->output;

	pixman_region32_t damage;
	pixman_region32_init_rect(&damage, 0, 0, output->width, output->height);
	scene_output_damage(scene_output, &damage);
	pixman_region32_fini(&damage);
}

void blacksway_scene_output_damage_whole(struct blacksway_scene_output *scene_output) {
	scene_output_damage_whole(scene_output);
}

static void scene_damage_outputs(struct blacksway_scene *scene, const pixman_region32_t *damage) {
	if (pixman_region32_empty(damage)) {
		return;
	}

	struct blacksway_scene_output *scene_output;
	wl_list_for_each(scene_output, &scene->outputs, link) {
		pixman_region32_t output_damage;
		pixman_region32_init(&output_damage);
		pixman_region32_copy(&output_damage, damage);
		pixman_region32_translate(&output_damage,
			-scene_output->x, -scene_output->y);
		scale_region(&output_damage, scene_output->output->scale, true);
		output_to_buffer_coords(&output_damage, scene_output->output);
		scene_output_damage(scene_output, &output_damage);
		pixman_region32_fini(&output_damage);
	}
}

static void update_node_update_outputs(struct blacksway_scene_node *node,
		struct wl_list *outputs, struct blacksway_scene_output *ignore,
		struct blacksway_scene_output *force) {
	if (node->type != BLACKSWAY_SCENE_NODE_BUFFER) {
		return;
	}

	struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);

	uint32_t largest_overlap = 0;
	struct blacksway_scene_output *old_primary_output = scene_buffer->primary_output;
	scene_buffer->primary_output = NULL;

	size_t count = 0;
	uint64_t active_outputs = 0;

	if (!pixman_region32_empty(&node->visible)) {
		struct blacksway_scene_output *scene_output;

		// Compute the region covered by all outputs, then intersect with the
		// node's visible region
		pixman_region32_t visible;
		pixman_region32_init(&visible);
		wl_list_for_each(scene_output, outputs, link) {
			int width, height;
			wlr_output_effective_resolution(scene_output->output, &width, &height);
			pixman_region32_union_rect(&visible, &visible,
				scene_output->x, scene_output->y, width, height);
		}
		pixman_region32_intersect(&visible, &visible, &node->visible);
		uint32_t visible_area = region_area(&visible);
		pixman_region32_fini(&visible);

		// let's update the outputs in two steps:
		//  - the primary outputs
		//  - the enter/leave signals
		// This ensures that the enter/leave signals can rely on the primary output
		// to have a reasonable value. Otherwise, they may get a value that's in
		// the middle of a calculation.
		wl_list_for_each(scene_output, outputs, link) {
			if (scene_output == ignore) {
				continue;
			}

			if (!scene_output->output->enabled) {
				continue;
			}

			struct wlr_box output_box = {
				.x = scene_output->x,
				.y = scene_output->y,
			};
			wlr_output_effective_resolution(scene_output->output,
				&output_box.width, &output_box.height);

			pixman_region32_t intersection;
			pixman_region32_init(&intersection);
			pixman_region32_intersect_rect(&intersection, &node->visible,
				output_box.x, output_box.y, output_box.width, output_box.height);
			uint32_t overlap = region_area(&intersection);
			pixman_region32_fini(&intersection);

			// If the overlap accounts for 10% of the visible node area or less,
			// ignore this output
			if (overlap > 0.1 * visible_area) {
				if (overlap >= largest_overlap) {
					largest_overlap = overlap;
					scene_buffer->primary_output = scene_output;
				}

				active_outputs |= 1ull << scene_output->index;
				count++;
			}
		}
	}

	uint64_t old_active = scene_buffer->active_outputs;
	scene_buffer->active_outputs = active_outputs;

	struct blacksway_scene_output *scene_output;
	wl_list_for_each(scene_output, outputs, link) {
		uint64_t mask = 1ull << scene_output->index;
		bool intersects = active_outputs & mask;
		bool intersects_before = old_active & mask;

		if (intersects && !intersects_before) {
			wl_signal_emit_mutable(&scene_buffer->events.output_enter, scene_output);
		} else if (!intersects && intersects_before) {
			wl_signal_emit_mutable(&scene_buffer->events.output_leave, scene_output);
		}
	}

	// if there are active outputs on this node, we should always have a primary
	// output
	assert(!scene_buffer->active_outputs || scene_buffer->primary_output);

	// Skip output update event if nothing was updated
	if (old_active == active_outputs &&
			(!force || ((1ull << force->index) & ~active_outputs)) &&
			old_primary_output == scene_buffer->primary_output) {
		return;
	}

	struct blacksway_scene_output *outputs_array[64];
	struct blacksway_scene_outputs_update_event event = {
		.active = outputs_array,
		.size = count,
	};

	size_t i = 0;
	wl_list_for_each(scene_output, outputs, link) {
		if (~active_outputs & (1ull << scene_output->index)) {
			continue;
		}

		assert(i < count);
		outputs_array[i++] = scene_output;
	}

	wl_signal_emit_mutable(&scene_buffer->events.outputs_update, &event);
}

#if WLR_HAS_XWAYLAND
static struct wlr_xwayland_surface *scene_node_try_get_managed_xwayland_surface(
		struct blacksway_scene_node *node) {
	if (node->type != BLACKSWAY_SCENE_NODE_BUFFER) {
		return NULL;
	}

	struct blacksway_scene_buffer *buffer_node = blacksway_scene_buffer_from_node(node);
	struct blacksway_scene_surface *surface_node = blacksway_scene_surface_try_from_buffer(buffer_node);
	if (!surface_node) {
		return NULL;
	}

	struct wlr_xwayland_surface *xwayland_surface =
		wlr_xwayland_surface_try_from_wlr_surface(surface_node->surface);
	if (!xwayland_surface || xwayland_surface->override_redirect) {
		return NULL;
	}

	return xwayland_surface;
}

static void restack_xwayland_surface(struct blacksway_scene_node *node,
		struct wlr_box *box, struct scene_update_data *data) {
	struct wlr_xwayland_surface *xwayland_surface =
		scene_node_try_get_managed_xwayland_surface(node);
	if (!xwayland_surface) {
		return;
	}

	// ensure this node is entirely inside the update region. If not, we can't
	// restack this node since we're not considering the whole thing.
	if (wlr_box_contains_box(&data->update_box, box)) {
		if (data->restack_above) {
			wlr_xwayland_surface_restack(xwayland_surface, data->restack_above, XCB_STACK_MODE_BELOW);
		} else {
			wlr_xwayland_surface_restack(xwayland_surface, NULL, XCB_STACK_MODE_ABOVE);
		}
	}

	data->restack_above = xwayland_surface;
}
#endif

static bool scene_node_update_iterator(struct blacksway_scene_node *node,
		int lx, int ly, void *_data) {
	struct scene_update_data *data = _data;

	if (node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR) {
		struct blacksway_scene_optimized_blur *scene_blur = blacksway_scene_optimized_blur_from_node(node);
		if (scene_blur->dirty) {
			// Restore the visible region back to default, without any opaque
			// regions. This ensures that all nodes below are fully re-rendered
			// and not culled by above nodes.
			pixman_region32_clear(data->visible);
			pixman_region32_copy(data->visible, data->update_region);
		}
	}

	struct wlr_box box = { .x = lx, .y = ly };
	scene_node_get_size(node, &box.width, &box.height);

	pixman_region32_subtract(&node->visible, &node->visible, data->update_region);
	pixman_region32_union(&node->visible, &node->visible, data->visible);
	pixman_region32_intersect_rect(&node->visible, &node->visible,
		lx, ly, box.width, box.height);

	if (data->calculate_visibility) {
		pixman_region32_t opaque;
		pixman_region32_init(&opaque);
		scene_node_opaque_region(node, lx, ly, &opaque);
		pixman_region32_subtract(data->visible, data->visible, &opaque);
		pixman_region32_fini(&opaque);
	}

	update_node_update_outputs(node, data->outputs, NULL, NULL);
#if WLR_HAS_XWAYLAND
	if (data->restack_xwayland_surfaces) {
		restack_xwayland_surface(node, &box, data);
	}
#endif

	return false;
}

static void scene_node_visibility(struct blacksway_scene_node *node,
		pixman_region32_t *visible) {
	if (!node->enabled) {
		return;
	}

	struct wl_list *children = scene_node_get_children(node);
	if (children) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			scene_node_visibility(child, visible);
		}
		return;
	}

	pixman_region32_union(visible, visible, &node->visible);
}

static void scene_node_bounds(struct blacksway_scene_node *node,
		int x, int y, pixman_region32_t *visible) {
	if (!node->enabled) {
		return;
	}

	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		struct wlr_box box;
		scene_effect_geometry_box(effect, &box);
		if (box.width > 0 && box.height > 0) {
			pixman_region32_union_rect(visible, visible,
				x + box.x, y + box.y, box.width, box.height);
		}
		return;
	}

	struct wl_list *children = scene_node_get_children(node);
	if (children) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			scene_node_bounds(child, x + child->x, y + child->y, visible);
		}
		return;
	}

	int width, height;
	scene_node_get_size(node, &width, &height);
	pixman_region32_union_rect(visible, visible, x, y, width, height);
}

static void scene_update_region(struct blacksway_scene *scene,
		const pixman_region32_t *update_region) {
	pixman_region32_t visible;
	pixman_region32_init(&visible);
	pixman_region32_copy(&visible, update_region);

	struct pixman_box32 *region_box = pixman_region32_extents(update_region);
	struct scene_update_data data = {
		.visible = &visible,
		.update_region = update_region,
		.update_box = {
			.x = region_box->x1,
			.y = region_box->y1,
			.width = region_box->x2 - region_box->x1,
			.height = region_box->y2 - region_box->y1,
		},
		.outputs = &scene->outputs,
		.calculate_visibility = scene->calculate_visibility,
		.restack_xwayland_surfaces = scene->restack_xwayland_surfaces,
	};

	// update node visibility and output enter/leave events
	scene_nodes_in_box(&scene->tree.node, &data.update_box, scene_node_update_iterator, &data);

	pixman_region32_fini(&visible);
}

static void scene_node_cleanup_when_disabled(struct blacksway_scene_node *node,
		bool xwayland_restack, struct wl_list *outputs) {
	struct wl_list *children = scene_node_get_children(node);
	if (children) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			if (!child->enabled) {
				continue;
			}

			scene_node_cleanup_when_disabled(child, xwayland_restack, outputs);
		}
		return;
	}

	pixman_region32_clear(&node->visible);
	update_node_update_outputs(node, outputs, NULL, NULL);

#if WLR_HAS_XWAYLAND
	if (xwayland_restack) {
		struct wlr_xwayland_surface *xwayland_surface =
			scene_node_try_get_managed_xwayland_surface(node);
		if (!xwayland_surface) {
			return;
		}

		wlr_xwayland_surface_restack(xwayland_surface, NULL, XCB_STACK_MODE_BELOW);
	}
#endif
}

/**
 * Updates the nodes visibility, xwayland restacking, send leave/enter events
 * and damages the screen. The damage region is used to not only damage the
 * screen, but to direct the update logic to only update certain parts of the
 * screen and not the whole thing. If a NULL damage is given, the damage is
 * assumed to be the previous nodes visibility.
 *
 * Currently, the only usage for an explicit damage is for update scenarios where
 * the scene node might be enabled/disabled. If the scene node is disabled, the
 * update logic will ignore the node. This is normally desirable as most update
 * scenarios like updating the color or whatever. However, it's not what we want
 * when disabling the node. Note that reparenting the node could lead to the node
 * being reparented to a disabled super tree.
 */
static void scene_effect_invalidate_capture_ancestors(
		struct blacksway_scene_node *node) {
	for (struct blacksway_scene_node *parent = node; parent;
			parent = parent->parent ? &parent->parent->node : NULL) {
		if (parent->type == BLACKSWAY_SCENE_NODE_EFFECT && parent->enabled) {
			struct blacksway_scene_effect *effect =
				blacksway_scene_effect_from_node(parent);
			scene_effect_invalidate_captures(effect);
		}
	}
}

static void scene_node_update(struct blacksway_scene_node *node,
		pixman_region32_t *damage) {
	// Any child content/layout update makes a parent effect's cached
	// capture stale. An update to the effect node itself (animation geometry)
	// intentionally does not invalidate its own capture.
	scene_effect_invalidate_capture_ancestors(node->parent ?
		&node->parent->node : NULL);
	struct blacksway_scene *scene = scene_node_get_root(node);

	int x, y;
	if (!blacksway_scene_node_coords(node, &x, &y)) {
		// We assume explicit damage on a disabled tree means the node was just
		// disabled.
		if (damage) {
			scene_node_cleanup_when_disabled(node, scene->restack_xwayland_surfaces, &scene->outputs);

			scene_update_region(scene, damage);
			scene_damage_outputs(scene, damage);
			pixman_region32_fini(damage);
		}

		return;
	}

	pixman_region32_t visible;
	if (!damage) {
		pixman_region32_init(&visible);
		scene_node_visibility(node, &visible);
		damage = &visible;
	}

	pixman_region32_t update_region;
	pixman_region32_init(&update_region);
	pixman_region32_copy(&update_region, damage);
	scene_node_bounds(node, x, y, &update_region);

	struct blacksway_scene_effect *effect = scene_node_active_effect(node);
	if (effect) {
		struct wlr_box box;
		scene_effect_geometry_box(effect, &box);
		if (box.width > 0 && box.height > 0) {
			int ex, ey;
			blacksway_scene_node_coords(&effect->tree.node, &ex, &ey);
			int bx = ex + box.x;
			int by = ey + box.y;
			pixman_region32_clear(&update_region);
			pixman_region32_union_rect(&update_region, &update_region,
				bx, by, box.width, box.height);
			pixman_region32_union_rect(damage, damage, bx, by,
				box.width, box.height);
		}
	}

	scene_update_region(scene, &update_region);
	pixman_region32_fini(&update_region);

	scene_node_visibility(node, damage);
	scene_damage_outputs(scene, damage);
	pixman_region32_fini(damage);
}

struct blacksway_scene_rect *blacksway_scene_rect_create(struct blacksway_scene_tree *parent,
		int width, int height, const float color[static 4]) {
	assert(parent);
	assert(width >= 0 && height >= 0);

	struct blacksway_scene_rect *scene_rect = calloc(1, sizeof(*scene_rect));
	if (scene_rect == NULL) {
		return NULL;
	}
	scene_node_init(&scene_rect->node, BLACKSWAY_SCENE_NODE_RECT, parent);

	scene_rect->width = width;
	scene_rect->height = height;
	scene_rect->fill.type = FILL_SOLID_COLOR;
	memcpy(scene_rect->fill.solid_color, color, sizeof(scene_rect->fill.solid_color));
	scene_rect->corners = (struct fx_corner_radii){0};
	scene_rect->accepts_input = true;
	scene_rect->clipped_region = clipped_region_get_default();

	scene_node_update(&scene_rect->node, NULL);

	return scene_rect;
}

void blacksway_scene_rect_set_size(struct blacksway_scene_rect *rect, int width, int height) {
	if (rect->width == width && rect->height == height) {
		return;
	}

	assert(width >= 0 && height >= 0);

	rect->width = width;
	rect->height = height;
	scene_node_update(&rect->node, NULL);
}

void blacksway_scene_rect_set_color(struct blacksway_scene_rect *rect, const float color[static 4]) {
	bool const fill_type_unchanged = rect->fill.type == FILL_SOLID_COLOR;
	if (fill_type_unchanged) {
		bool const color_unchanged = 
			memcmp(rect->fill.solid_color, color, sizeof(rect->fill.solid_color)) == 0;
		if(color_unchanged) {
			return;
		}
	}

	rect->fill.type = FILL_SOLID_COLOR;
	memcpy(rect->fill.solid_color, color, sizeof(rect->fill.solid_color));
	scene_node_update(&rect->node, NULL);
}

void blacksway_scene_rect_set_gradient(struct blacksway_scene_rect *rect, const struct fx_gradient gradient) {
	bool const fill_type_unchanged = rect->fill.type == FILL_GRADIENT;
	if (fill_type_unchanged) {
		bool const gradient_unchanged = 
			fx_gradient_compare_equal(&rect->fill.gradient, &gradient);
		if(gradient_unchanged) {
			return;
		}
	}

	rect->fill.type = FILL_GRADIENT;
	rect->fill.gradient = gradient;
	scene_node_update(&rect->node, NULL);
}

static void scene_buffer_handle_buffer_release(struct wl_listener *listener,
		void *data) {
	struct blacksway_scene_buffer *scene_buffer =
		wl_container_of(listener, scene_buffer, buffer_release);

	scene_buffer->buffer = NULL;
	wl_list_remove(&scene_buffer->buffer_release.link);
	wl_list_init(&scene_buffer->buffer_release.link);
}

static void scene_buffer_set_buffer(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_buffer *buffer) {
	wl_list_remove(&scene_buffer->buffer_release.link);
	wl_list_init(&scene_buffer->buffer_release.link);
	if (scene_buffer->own_buffer) {
		wlr_buffer_unlock(scene_buffer->buffer);
	}
	scene_buffer->buffer = NULL;
	scene_buffer->own_buffer = false;
	scene_buffer->buffer_width = scene_buffer->buffer_height = 0;
	scene_buffer->buffer_is_opaque = false;

	if (!buffer) {
		return;
	}

	scene_buffer->own_buffer = true;
	scene_buffer->buffer = wlr_buffer_lock(buffer);
	scene_buffer->buffer_width = buffer->width;
	scene_buffer->buffer_height = buffer->height;
	scene_buffer->buffer_is_opaque = wlr_buffer_is_opaque(buffer);

	scene_buffer->buffer_release.notify = scene_buffer_handle_buffer_release;
	wl_signal_add(&buffer->events.release, &scene_buffer->buffer_release);
}

static void scene_buffer_handle_renderer_destroy(struct wl_listener *listener,
		void *data) {
	struct blacksway_scene_buffer *scene_buffer = wl_container_of(listener, scene_buffer, renderer_destroy);
	scene_buffer_set_texture(scene_buffer, NULL);
}

static void scene_buffer_set_texture(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_texture *texture) {
	wl_list_remove(&scene_buffer->renderer_destroy.link);
	wlr_texture_destroy(scene_buffer->texture);
	scene_buffer->texture = texture;

	if (texture != NULL) {
		scene_buffer->renderer_destroy.notify = scene_buffer_handle_renderer_destroy;
		wl_signal_add(&texture->renderer->events.destroy, &scene_buffer->renderer_destroy);
	} else {
		wl_list_init(&scene_buffer->renderer_destroy.link);
	}
}

static void scene_buffer_set_wait_timeline(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_drm_syncobj_timeline *timeline, uint64_t point) {
	wlr_drm_syncobj_timeline_unref(scene_buffer->wait_timeline);
	if (timeline != NULL) {
		scene_buffer->wait_timeline = wlr_drm_syncobj_timeline_ref(timeline);
		scene_buffer->wait_point = point;
	} else {
		scene_buffer->wait_timeline = NULL;
		scene_buffer->wait_point = 0;
	}
}

inline void blacksway_scene_rect_set_corner_radius(struct blacksway_scene_rect *rect, int corner_radius) {
	blacksway_scene_rect_set_corner_radii(rect, corner_radii_all(corner_radius));
}

void blacksway_scene_rect_set_corner_radii(struct blacksway_scene_rect *rect, struct fx_corner_radii corners) {
	if (fx_corner_radii_eq(rect->corners, corners)) {
		return;
	}

	rect->corners = corners;
	scene_node_update(&rect->node, NULL);
}

void blacksway_scene_rect_set_clipped_region(struct blacksway_scene_rect *rect,
		struct clipped_region clipped_region) {
	if (fx_corner_radii_eq(rect->clipped_region.corners, clipped_region.corners) &&
			wlr_box_equal(&rect->clipped_region.area, &clipped_region.area)) {
		return;
	}

	rect->clipped_region = clipped_region;
	scene_node_update(&rect->node, NULL);
}

static bool scene_blur_has_own_effects(const struct blacksway_scene_blur *blur) {
	return blur->noise >= 0 || blur->saturation >= 0;
}

struct blacksway_scene_shadow *blacksway_scene_shadow_create(struct blacksway_scene_tree *parent,
		int width, int height, int corner_radius, float blur_sigma,
		const float color [static 4]) {
	struct blacksway_scene_shadow *scene_shadow = calloc(1, sizeof(*scene_shadow));
	if (scene_shadow == NULL) {
		return NULL;
	}
	assert(parent);
	scene_node_init(&scene_shadow->node, BLACKSWAY_SCENE_NODE_SHADOW, parent);

	scene_shadow->width = width;
	scene_shadow->height = height;
	scene_shadow->corner_radius = corner_radius;
	scene_shadow->blur_sigma = blur_sigma;
	memcpy(scene_shadow->color, color, sizeof(scene_shadow->color));
	scene_shadow->clipped_region = clipped_region_get_default();

	scene_node_update(&scene_shadow->node, NULL);

	return scene_shadow;
}

void blacksway_scene_shadow_set_size(struct blacksway_scene_shadow *shadow, int width, int height) {
	if (shadow->width == width && shadow->height == height) {
		return;
	}

	shadow->width = width;
	shadow->height = height;
	scene_node_update(&shadow->node, NULL);
}

void blacksway_scene_shadow_set_corner_radius(struct blacksway_scene_shadow *shadow, int corner_radius) {
	if (shadow->corner_radius == corner_radius) {
		return;
	}

	shadow->corner_radius = corner_radius;
	scene_node_update(&shadow->node, NULL);
}

void blacksway_scene_shadow_set_blur_sigma(struct blacksway_scene_shadow *shadow, float blur_sigma) {
	if (shadow->blur_sigma == blur_sigma) {
		return;
	}

	shadow->blur_sigma = blur_sigma;
	scene_node_update(&shadow->node, NULL);
}

void blacksway_scene_shadow_set_color(struct blacksway_scene_shadow *shadow, const float color[static 4]) {
	if (memcmp(shadow->color, color, sizeof(shadow->color)) == 0) {
		return;
	}

	memcpy(shadow->color, color, sizeof(shadow->color));
	scene_node_update(&shadow->node, NULL);
}

void blacksway_scene_shadow_set_clipped_region(struct blacksway_scene_shadow *shadow,
		struct clipped_region clipped_region) {
	if (fx_corner_radii_eq(shadow->clipped_region.corners, clipped_region.corners) &&
			wlr_box_equal(&shadow->clipped_region.area, &clipped_region.area)) {
		return;
	}

	shadow->clipped_region = clipped_region;
	scene_node_update(&shadow->node, NULL);
}

static void mark_all_optimized_blur_nodes_dirty(struct blacksway_scene_node *node) {
	if (node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR) {
		struct blacksway_scene_optimized_blur *scene_blur = blacksway_scene_optimized_blur_from_node(node);
		blacksway_scene_optimized_blur_mark_dirty(scene_blur);
	} else {
		struct wl_list *children = scene_node_get_children(node);
		if (children) {
			struct blacksway_scene_node *child;
			wl_list_for_each(child, children, link) {
				mark_all_optimized_blur_nodes_dirty(child);
			}
		}
	}
}

struct blacksway_scene_blur *blacksway_scene_blur_create(struct blacksway_scene_tree *parent,
	   int width, int height) {
	struct blacksway_scene_blur *blur = calloc(1, sizeof(*blur));
	if (blur == NULL) {
		return NULL;
	}
	assert(parent);
	scene_node_init(&blur->node, BLACKSWAY_SCENE_NODE_BLUR, parent);

	blur->alpha = 1.0f;
	blur->strength = 1.0f;
	blur->ignore_alpha_threshold = 0.0f;
	blur->noise = -1.0f;
	blur->saturation = -1.0f;
	blur->clipped_region = (struct clipped_region){0};
	pixman_region32_init(&blur->region);
	blur->corners = corner_radii_all(0);
	blur->should_only_blur_bottom_layer = false;
	blur->transparency_mask_source = linked_node_init();
	blur->width = width;
	blur->height = height;

	scene_node_update(&blur->node, NULL);

	return blur;
}

void blacksway_scene_blur_set_size(struct blacksway_scene_blur *blur, int width, int height) {
	if (blur->width == width && blur->height == height) {
		return;
	}

	blur->width = width;
	blur->height = height;

	scene_node_update(&blur->node, NULL);
}

inline void blacksway_scene_blur_set_corner_radius(struct blacksway_scene_blur *blur, int corner_radius) {
	blacksway_scene_blur_set_corner_radii(blur, corner_radii_all(corner_radius));
}

void blacksway_scene_blur_set_corner_radii(struct blacksway_scene_blur *blur, struct fx_corner_radii corners) {
	if (fx_corner_radii_eq(blur->corners, corners)) {
		return;
	}

	blur->corners = corners;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_should_only_blur_bottom_layer(struct blacksway_scene_blur *blur,
	bool should_only_blur_bottom_layer) {
	if (blur->should_only_blur_bottom_layer == should_only_blur_bottom_layer) {
		return;
	}

	blur->should_only_blur_bottom_layer = should_only_blur_bottom_layer;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_transparency_mask_source(struct blacksway_scene_blur *blur,
       struct blacksway_scene_buffer *source) {
	if (source == NULL && blur->transparency_mask_source.link == NULL) {
		return;
	}

	if (source != NULL && linked_nodes_are_linked(&blur->transparency_mask_source, &source->blur)) {
		return;
	}

	linked_node_destroy(&blur->transparency_mask_source);

	if (source != NULL) {
		linked_node_destroy(&source->blur);
		linked_node_init_link(&blur->transparency_mask_source, &source->blur);
	}

	scene_node_update(&blur->node, NULL);
}

struct blacksway_scene_buffer *blacksway_scene_blur_get_transparency_mask_source(
	struct blacksway_scene_blur *blur) {
	struct linked_node *node = linked_nodes_get_sibling(&blur->transparency_mask_source);
	if (node == NULL) {
		return NULL;
	}

	struct blacksway_scene_buffer *output = wl_container_of(node, output, blur);
	return output;
}

void blacksway_scene_blur_set_alpha(struct blacksway_scene_blur *blur, float alpha) {
	if (blur->alpha == alpha) {
		return;
	}

	blur->alpha = alpha;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_ignore_alpha_threshold(struct blacksway_scene_blur *blur,
		float ignore_alpha_threshold) {
	if (ignore_alpha_threshold < 0.0f) {
		ignore_alpha_threshold = 0.0f;
	} else if (ignore_alpha_threshold > 1.0f) {
		ignore_alpha_threshold = 1.0f;
	}

	if (blur->ignore_alpha_threshold == ignore_alpha_threshold) {
		return;
	}

	blur->ignore_alpha_threshold = ignore_alpha_threshold;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_strength(struct blacksway_scene_blur *blur, float strength) {
	if (blur->strength == strength) {
		return;
	}

	blur->strength = strength;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_effects(struct blacksway_scene_blur *blur, float noise, float saturation) {
	if (blur->noise == noise && blur->saturation == saturation) {
		return;
	}

	blur->noise = noise;
	blur->saturation = saturation;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_animation(struct blacksway_scene_blur *blur,
		const struct blacksway_scene_animation *animation) {
	if (!blur) {
		return;
	}
	if (animation && animation->active) {
		blur->animation = *animation;
	} else {
		memset(&blur->animation, 0, sizeof(blur->animation));
	}
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_clipped_region(struct blacksway_scene_blur *blur,
		struct clipped_region clipped_region) {
	if (fx_corner_radii_eq(blur->clipped_region.corners, clipped_region.corners) &&
		wlr_box_equal(&blur->clipped_region.area, &clipped_region.area)) {
		return;
	}

	blur->clipped_region = clipped_region;
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_blur_set_region(struct blacksway_scene_blur *blur,
		const pixman_region32_t *region) {
	if (!blur) {
		return;
	}
	if (!region) {
		if (!blur->region_set) {
			return;
		}
		blur->region_set = false;
		pixman_region32_clear(&blur->region);
		scene_node_update(&blur->node, NULL);
		return;
	}
	if (blur->region_set &&
			pixman_region32_equal(&blur->region, region)) {
		return;
	}
	blur->region_set = true;
	pixman_region32_copy(&blur->region, region);
	if (scene_perf_stats_enabled()) {
		scene_perf_blur_region_updates++;
	}
	scene_node_update(&blur->node, NULL);
}

void blacksway_scene_set_blur_data(struct blacksway_scene *scene, int num_passes,
		int radius, float noise, float brightness, float contrast, float saturation) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->num_passes == num_passes
			&& buff_data->radius == radius
			&& buff_data->noise == noise
			&& buff_data->brightness == brightness
			&& buff_data->contrast == contrast
			&& buff_data->saturation == saturation) {
		return;
	}

	buff_data->num_passes = num_passes;
	buff_data->radius = radius;
	buff_data->noise = noise;
	buff_data->brightness = brightness;
	buff_data->contrast = contrast;
	buff_data->saturation = saturation;

	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_num_passes(struct blacksway_scene *scene, int num_passes) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->num_passes == num_passes) {
		return;
	}
	buff_data->num_passes = num_passes;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_radius(struct blacksway_scene *scene, int radius) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->radius == radius) {
		return;
	}
	buff_data->radius = radius;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_noise(struct blacksway_scene *scene, float noise) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->noise == noise) {
		return;
	}
	buff_data->noise = noise;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_brightness(struct blacksway_scene *scene, float brightness) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->brightness == brightness) {
		return;
	}
	buff_data->brightness = brightness;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_contrast(struct blacksway_scene *scene, float contrast) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->contrast == contrast) {
		return;
	}
	buff_data->contrast = contrast;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

void blacksway_scene_set_blur_saturation(struct blacksway_scene *scene, float saturation) {
	struct blur_data *buff_data = &scene->blur_data;
	if (buff_data->saturation == saturation) {
		return;
	}
	buff_data->saturation = saturation;
	mark_all_optimized_blur_nodes_dirty(&scene->tree.node);
	scene_node_update(&scene->tree.node, NULL);
}

struct blacksway_scene_optimized_blur *blacksway_scene_optimized_blur_create(
		struct blacksway_scene_tree *parent, int width, int height) {
	struct blacksway_scene_optimized_blur *scene_blur = calloc(1, sizeof(*scene_blur));
	if (scene_blur == NULL) {
		return NULL;
	}
	assert(parent);
	scene_node_init(&scene_blur->node, BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR, parent);

	scene_blur->width = width;
	scene_blur->height = height;
	scene_blur->dirty = false;

	scene_node_update(&scene_blur->node, NULL);

	return scene_blur;
}

void blacksway_scene_optimized_blur_set_size(struct blacksway_scene_optimized_blur *blur_node,
		int width, int height) {
	assert(blur_node);
	if (blur_node->width == width && blur_node->height == height) {
		return;
	}

	blur_node->width = width;
	blur_node->height = height;

	blacksway_scene_optimized_blur_mark_dirty(blur_node);
}

void blacksway_scene_optimized_blur_mark_dirty(struct blacksway_scene_optimized_blur *blur_node) {
	// Skip re-rendering the optimized blur if the blur node is disabled
	if (blur_node && !blur_node->node.enabled) {
		return;
	}

	blur_node->dirty = true;

	scene_node_update(&blur_node->node, NULL);
}

struct blacksway_scene_buffer *blacksway_scene_buffer_create(struct blacksway_scene_tree *parent,
		struct wlr_buffer *buffer) {
	struct blacksway_scene_buffer *scene_buffer = calloc(1, sizeof(*scene_buffer));
	if (scene_buffer == NULL) {
		return NULL;
	}
	assert(parent);
	scene_node_init(&scene_buffer->node, BLACKSWAY_SCENE_NODE_BUFFER, parent);

	wl_signal_init(&scene_buffer->events.outputs_update);
	wl_signal_init(&scene_buffer->events.output_enter);
	wl_signal_init(&scene_buffer->events.output_leave);
	wl_signal_init(&scene_buffer->events.output_sample);
	wl_signal_init(&scene_buffer->events.frame_done);

	pixman_region32_init(&scene_buffer->opaque_region);
	wl_list_init(&scene_buffer->buffer_release.link);
	wl_list_init(&scene_buffer->renderer_destroy.link);
	scene_buffer->opacity = 1;

	scene_buffer->corners = corner_radii_none();

	scene_buffer->blur = linked_node_init();

	scene_buffer_set_buffer(scene_buffer, buffer);
	scene_node_update(&scene_buffer->node, NULL);

	return scene_buffer;
}

void blacksway_scene_buffer_set_buffer_with_options(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_buffer *buffer, const struct blacksway_scene_buffer_set_buffer_options *options) {
	const struct blacksway_scene_buffer_set_buffer_options default_options = {0};
	if (options == NULL) {
		options = &default_options;
	}

	// specifying a region for a NULL buffer doesn't make sense. We need to know
	// about the buffer to scale the buffer local coordinates down to scene
	// coordinates.
	assert(buffer || !options->damage);

	bool mapped = buffer != NULL;
	bool prev_mapped = scene_buffer->buffer != NULL || scene_buffer->texture != NULL;

	if (!mapped && !prev_mapped) {
		// unmapping already unmapped buffer - noop
		return;
	}

	// if this node used to not be mapped or its previous displayed
	// buffer region will be different from what the new buffer would
	// produce we need to update the node.
	bool update = mapped != prev_mapped;
	if (buffer != NULL && scene_buffer->dst_width == 0 && scene_buffer->dst_height == 0) {
		update = update || scene_buffer->buffer_width != buffer->width ||
			scene_buffer->buffer_height != buffer->height;
	}
	// What is behind an opaque buffer is not visible
	update = update || (buffer != NULL &&
		scene_buffer->buffer_is_opaque != wlr_buffer_is_opaque(buffer));

	// If this is a buffer change, check if it's a single pixel buffer.
	// Cache that so we can still apply rendering optimisations even when
	// the original buffer has been freed after texture upload.
	if (buffer != scene_buffer->buffer) {
		scene_buffer->is_single_pixel_buffer = false;
		struct wlr_client_buffer *client_buffer = NULL;
		if (buffer != NULL) {
			client_buffer = wlr_client_buffer_get(buffer);
		}
		if (client_buffer != NULL && client_buffer->source != NULL) {
			struct wlr_single_pixel_buffer_v1 *single_pixel_buffer =
				wlr_single_pixel_buffer_v1_try_from_buffer(client_buffer->source);
			if (single_pixel_buffer != NULL) {
				scene_buffer->is_single_pixel_buffer = true;
				scene_buffer->single_pixel_buffer_color[0] = single_pixel_buffer->r;
				scene_buffer->single_pixel_buffer_color[1] = single_pixel_buffer->g;
				scene_buffer->single_pixel_buffer_color[2] = single_pixel_buffer->b;
				scene_buffer->single_pixel_buffer_color[3] = single_pixel_buffer->a;
			}
		}
	}

	scene_buffer_set_buffer(scene_buffer, buffer);
	scene_buffer_set_texture(scene_buffer, NULL);
	scene_buffer_set_wait_timeline(scene_buffer,
		options->wait_timeline, options->wait_point);

	if (update) {
		scene_node_update(&scene_buffer->node, NULL);
		// updating the node will already damage the whole node for us. Return
		// early to not damage again
		return;
	}

	int lx, ly;
	if (!blacksway_scene_node_coords(&scene_buffer->node, &lx, &ly)) {
		return;
	}

	pixman_region32_t fallback_damage;
	pixman_region32_init_rect(&fallback_damage, 0, 0, buffer->width, buffer->height);
	const pixman_region32_t *damage = options->damage;
	if (!damage) {
		damage = &fallback_damage;
	}

	struct wlr_fbox box = scene_buffer->src_box;
	if (wlr_fbox_empty(&box)) {
		box.x = 0;
		box.y = 0;
		box.width = buffer->width;
		box.height = buffer->height;
	}

	wlr_fbox_transform(&box, &box, scene_buffer->transform,
		buffer->width, buffer->height);

	float scale_x, scale_y;
	if (scene_buffer->dst_width || scene_buffer->dst_height) {
		scale_x = scene_buffer->dst_width / box.width;
		scale_y = scene_buffer->dst_height / box.height;
	} else {
		scale_x = buffer->width / box.width;
		scale_y = buffer->height / box.height;
	}

	pixman_region32_t trans_damage;
	pixman_region32_init(&trans_damage);
	wlr_region_transform(&trans_damage, damage,
		scene_buffer->transform, buffer->width, buffer->height);
	pixman_region32_intersect_rect(&trans_damage, &trans_damage,
		box.x, box.y, box.width, box.height);
	pixman_region32_translate(&trans_damage, -box.x, -box.y);

	struct blacksway_scene *scene = scene_node_get_root(&scene_buffer->node);
	struct blacksway_scene_output *scene_output;
	wl_list_for_each(scene_output, &scene->outputs, link) {
		float output_scale = scene_output->output->scale;
		float output_scale_x = output_scale * scale_x;
		float output_scale_y = output_scale * scale_y;
		pixman_region32_t output_damage;
		pixman_region32_init(&output_damage);
		wlr_region_scale_xy(&output_damage, &trans_damage,
			output_scale_x, output_scale_y);

		// One output pixel will match (buffer_scale_x)x(buffer_scale_y) buffer pixels.
		// If the buffer is upscaled on the given axis (output_scale_* > 1.0,
		// buffer_scale_* < 1.0), its contents will bleed into adjacent
		// (ceil(output_scale_* / 2)) output pixels because of linear filtering.
		// Additionally, if the buffer is downscaled (output_scale_* < 1.0,
		// buffer_scale_* > 1.0), and one output pixel matches a non-integer number of
		// buffer pixels, its contents will bleed into neighboring output pixels.
		// Handle both cases by computing buffer_scale_{x,y} and checking if they are
		// integer numbers; ceilf() is used to ensure that the distance is at least 1.
		float buffer_scale_x = 1.0f / output_scale_x;
		float buffer_scale_y = 1.0f / output_scale_y;
		int dist_x = floor(buffer_scale_x) != buffer_scale_x ?
			(int)ceilf(output_scale_x / 2.0f) : 0;
		int dist_y = floor(buffer_scale_y) != buffer_scale_y ?
			(int)ceilf(output_scale_y / 2.0f) : 0;
		// TODO: expand with per-axis distances
		wlr_region_expand(&output_damage, &output_damage,
			dist_x >= dist_y ? dist_x : dist_y);

		pixman_region32_t cull_region;
		pixman_region32_init(&cull_region);
		pixman_region32_copy(&cull_region, &scene_buffer->node.visible);
		scale_region(&cull_region, output_scale, true);
		pixman_region32_translate(&cull_region, -lx * output_scale, -ly * output_scale);
		pixman_region32_intersect(&output_damage, &output_damage, &cull_region);
		pixman_region32_fini(&cull_region);

		pixman_region32_translate(&output_damage,
			(int)round((lx - scene_output->x) * output_scale),
			(int)round((ly - scene_output->y) * output_scale));
		output_to_buffer_coords(&output_damage, scene_output->output);
		scene_output_damage(scene_output, &output_damage);
		pixman_region32_fini(&output_damage);
	}

	pixman_region32_fini(&trans_damage);
	pixman_region32_fini(&fallback_damage);
}

void blacksway_scene_buffer_set_buffer_with_damage(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_buffer *buffer, const pixman_region32_t *damage) {
	const struct blacksway_scene_buffer_set_buffer_options options = {
		.damage = damage,
	};
	blacksway_scene_buffer_set_buffer_with_options(scene_buffer, buffer, &options);
}

void blacksway_scene_buffer_set_buffer(struct blacksway_scene_buffer *scene_buffer,
		struct wlr_buffer *buffer)  {
	blacksway_scene_buffer_set_buffer_with_options(scene_buffer, buffer, NULL);
}

void blacksway_scene_buffer_set_opaque_region(struct blacksway_scene_buffer *scene_buffer,
		const pixman_region32_t *region) {
	if (pixman_region32_equal(&scene_buffer->opaque_region, region)) {
		return;
	}

	pixman_region32_copy(&scene_buffer->opaque_region, region);

	int x, y;
	if (!blacksway_scene_node_coords(&scene_buffer->node, &x, &y)) {
		return;
	}

	pixman_region32_t update_region;
	pixman_region32_init(&update_region);
	scene_node_bounds(&scene_buffer->node, x, y, &update_region);
	scene_update_region(scene_node_get_root(&scene_buffer->node), &update_region);
	pixman_region32_fini(&update_region);
}

void blacksway_scene_buffer_set_source_box(struct blacksway_scene_buffer *scene_buffer,
		const struct wlr_fbox *box) {
	if (wlr_fbox_equal(&scene_buffer->src_box, box)) {
		return;
	}

	if (box != NULL) {
		assert(box->x >= 0 && box->y >= 0 && box->width >= 0 && box->height >= 0);
		scene_buffer->src_box = *box;
	} else {
		scene_buffer->src_box = (struct wlr_fbox){0};
	}

	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_dest_size(struct blacksway_scene_buffer *scene_buffer,
		int width, int height) {
	if (scene_buffer->dst_width == width && scene_buffer->dst_height == height) {
		return;
	}

	assert(width >= 0 && height >= 0);
	scene_buffer->dst_width = width;
	scene_buffer->dst_height = height;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_transform(struct blacksway_scene_buffer *scene_buffer,
		enum wl_output_transform transform) {
	if (scene_buffer->transform == transform) {
		return;
	}

	scene_buffer->transform = transform;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_send_frame_done(struct blacksway_scene_buffer *scene_buffer,
		struct blacksway_scene_frame_done_event *event) {
	if (!pixman_region32_empty(&scene_buffer->node.visible)) {
		wl_signal_emit_mutable(&scene_buffer->events.frame_done, event);
	}
}

void blacksway_scene_buffer_set_opacity(struct blacksway_scene_buffer *scene_buffer,
		float opacity) {
	if (scene_buffer->opacity == opacity) {
		return;
	}

	assert(opacity >= 0 && opacity <= 1);
	scene_buffer->opacity = opacity;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_filter_mode(struct blacksway_scene_buffer *scene_buffer,
		enum wlr_scale_filter_mode filter_mode) {
	if (scene_buffer->filter_mode == filter_mode) {
		return;
	}

	scene_buffer->filter_mode = filter_mode;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_transfer_function(struct blacksway_scene_buffer *scene_buffer,
		enum wlr_color_transfer_function transfer_function) {
	if (scene_buffer->transfer_function == transfer_function) {
		return;
	}

	scene_buffer->transfer_function = transfer_function;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_primaries(struct blacksway_scene_buffer *scene_buffer,
		enum wlr_color_named_primaries primaries) {
	if (scene_buffer->primaries == primaries) {
		return;
	}

	scene_buffer->primaries = primaries;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_color_encoding(struct blacksway_scene_buffer *scene_buffer,
		enum wlr_color_encoding color_encoding) {
	if (scene_buffer->color_encoding == color_encoding) {
		return;
	}

	scene_buffer->color_encoding = color_encoding;
	scene_node_update(&scene_buffer->node, NULL);
}

void blacksway_scene_buffer_set_color_range(struct blacksway_scene_buffer *scene_buffer,
		enum wlr_color_range color_range) {
	if (scene_buffer->color_range == color_range) {
		return;
	}

	scene_buffer->color_range = color_range;
	scene_node_update(&scene_buffer->node, NULL);
}

inline void blacksway_scene_buffer_set_corner_radius(struct blacksway_scene_buffer *scene_buffer,
		int radii) {
	blacksway_scene_buffer_set_corner_radii(scene_buffer, corner_radii_all(radii));
}

void blacksway_scene_buffer_set_corner_radii(struct blacksway_scene_buffer *scene_buffer,
	struct fx_corner_radii corner_radii) {
	if (fx_corner_radii_eq(scene_buffer->corners, corner_radii)) {
		return;
	}

	scene_buffer->corners = corner_radii;
	scene_node_update(&scene_buffer->node, NULL);
}

static struct wlr_texture *scene_buffer_get_texture(
		struct blacksway_scene_buffer *scene_buffer, struct wlr_renderer *renderer) {
	if (scene_buffer->buffer == NULL || scene_buffer->texture != NULL) {
		return scene_buffer->texture;
	}

	struct wlr_client_buffer *client_buffer =
		wlr_client_buffer_get(scene_buffer->buffer);
	if (client_buffer != NULL) {
		return client_buffer->texture;
	}

	struct wlr_texture *texture =
		wlr_texture_from_buffer(renderer, scene_buffer->buffer);
	if (texture != NULL && scene_buffer->own_buffer) {
		scene_buffer->own_buffer = false;
		wlr_buffer_unlock(scene_buffer->buffer);
	}
	scene_buffer_set_texture(scene_buffer, texture);
	return texture;
}

void scene_node_get_size(struct blacksway_scene_node *node, int *width, int *height) {
	*width = 0;
	*height = 0;

	switch (node->type) {
	case BLACKSWAY_SCENE_NODE_TREE:
		return;
	case BLACKSWAY_SCENE_NODE_RECT:;
		struct blacksway_scene_rect *scene_rect = blacksway_scene_rect_from_node(node);
		*width = scene_rect->width;
		*height = scene_rect->height;
		break;
	case BLACKSWAY_SCENE_NODE_BUFFER:;
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);
		if (scene_buffer->dst_width > 0 && scene_buffer->dst_height > 0) {
			*width = scene_buffer->dst_width;
			*height = scene_buffer->dst_height;
		} else {
			*width = scene_buffer->buffer_width;
			*height = scene_buffer->buffer_height;
			wlr_output_transform_coords(scene_buffer->transform, width, height);
		}
		break;
	case BLACKSWAY_SCENE_NODE_SHADOW:;
		struct blacksway_scene_shadow *scene_shadow = blacksway_scene_shadow_from_node(node);
		*width = scene_shadow->width;
		*height = scene_shadow->height;
		break;
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:;
		struct blacksway_scene_optimized_blur *scene_blur =
			blacksway_scene_optimized_blur_from_node(node);
		*width = scene_blur->width;
		*height = scene_blur->height;
		break;
	case BLACKSWAY_SCENE_NODE_BLUR:;
		struct blacksway_scene_blur *blur = blacksway_scene_blur_from_node(node);
		*width = blur->width;
		*height = blur->height;
		break;
	case BLACKSWAY_SCENE_NODE_EFFECT:;
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		*width = effect->width;
		*height = effect->height;
		break;
	}
}

static void box_union(struct wlr_box *dst, int x, int y, int width, int height) {
	if (width <= 0 || height <= 0) {
		return;
	}
	if (dst->width <= 0 || dst->height <= 0) {
		dst->x = x;
		dst->y = y;
		dst->width = width;
		dst->height = height;
		return;
	}
	int x1 = dst->x < x ? dst->x : x;
	int y1 = dst->y < y ? dst->y : y;
	int x2a = dst->x + dst->width;
	int x2b = x + width;
	int y2a = dst->y + dst->height;
	int y2b = y + height;
	int x2 = x2a > x2b ? x2a : x2b;
	int y2 = y2a > y2b ? y2a : y2b;
	dst->x = x1;
	dst->y = y1;
	dst->width = x2 - x1;
	dst->height = y2 - y1;
}

static void scene_effect_collect_bounds(struct blacksway_scene_node *node,
		int x, int y, uint32_t inherited_part, uint32_t include_mask,
		struct wlr_box *all, struct wlr_box *captured) {
	if (!node->enabled) {
		return;
	}
	uint32_t part = node->effect_part ? node->effect_part : inherited_part;

	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		if (effect->bounds.width > 0 && effect->bounds.height > 0) {
			int bx = x + effect->bounds.x;
			int by = y + effect->bounds.y;
			box_union(all, bx, by, effect->bounds.width,
				effect->bounds.height);
			if (part == BLACKSWAY_SCENE_EFFECT_PART_NONE ||
					(part & include_mask) != 0) {
				box_union(captured, bx, by, effect->bounds.width,
					effect->bounds.height);
			}
		}
		return;
	}

	struct wl_list *children = scene_node_get_children(node);
	if (children) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			scene_effect_collect_bounds(child, x + child->x, y + child->y,
				part, include_mask, all, captured);
		}
		return;
	}

	int width, height;
	scene_node_get_size(node, &width, &height);
	if (width <= 0 || height <= 0) {
		return;
	}
	box_union(all, x, y, width, height);
	if (part == BLACKSWAY_SCENE_EFFECT_PART_NONE ||
			(part & include_mask) != 0) {
		box_union(captured, x, y, width, height);
	}
}

void blacksway_scene_effect_autosize(struct blacksway_scene_effect *effect) {
	if (!effect) {
		return;
	}
	struct wlr_box all = {0};
	struct wlr_box captured = {0};
	struct wl_list *children = &effect->tree.children;
	struct blacksway_scene_node *child;
	wl_list_for_each(child, children, link) {
		scene_effect_collect_bounds(child, child->x, child->y,
			BLACKSWAY_SCENE_EFFECT_PART_NONE, effect->include_parts,
			&all, &captured);
	}
	int effect_gx = 0, effect_gy = 0;
	bool effect_visible = blacksway_scene_node_coords(&effect->tree.node,
		&effect_gx, &effect_gy);
	struct blacksway_scene_effect_extra *extra;
	wl_list_for_each(extra, &effect->extra_nodes, link) {
		if (!extra->node) {
			continue;
		}
		int nx = 0, ny = 0;
		blacksway_scene_node_coords(extra->node, &nx, &ny);
		int rel_x = effect_visible ? nx - effect_gx : nx;
		int rel_y = effect_visible ? ny - effect_gy : ny;
		scene_effect_collect_bounds(extra->node, rel_x, rel_y,
			extra->part, effect->include_parts, &all, &captured);
	}
	if (wlr_box_equal(&all, &effect->bounds) &&
			wlr_box_equal(&captured, &effect->capture_bounds)) {
		return;
	}
	int ex, ey;
	bool visible = blacksway_scene_node_coords(&effect->tree.node, &ex, &ey);
	struct wlr_box old_box;
	scene_effect_geometry_box(effect, &old_box);
	pixman_region32_t old_region;
	pixman_region32_init(&old_region);
	if (visible && old_box.width > 0 && old_box.height > 0) {
		pixman_region32_union_rect(&old_region, &old_region,
			ex + old_box.x, ey + old_box.y, old_box.width, old_box.height);
	}
	effect->bounds = all;
	effect->capture_bounds = captured;
	scene_effect_invalidate_captures(effect);
	if (pixman_region32_not_empty(&old_region)) {
		scene_node_update(&effect->tree.node, &old_region);
	} else {
		scene_node_update(&effect->tree.node, NULL);
	}
}

void blacksway_scene_effect_set_shader(struct blacksway_scene_effect *effect,
		struct blacksway_fx_shader *shader) {
	if (!effect || effect->shader == shader) {
		return;
	}
	effect->shader = shader;
	scene_effect_update_extra_skip(effect);
	scene_node_update(&effect->tree.node, NULL);
}

static void scene_effect_extra_node_destroy(struct wl_listener *listener,
		void *data) {
	struct blacksway_scene_effect_extra *extra =
		wl_container_of(listener, extra, node_destroy);
	struct blacksway_scene_effect *effect = extra->effect;
	wl_list_remove(&extra->link);
	wl_list_remove(&extra->node_destroy.link);
	if (extra->node) {
		extra->node->skip_render = false;
	}
	free(extra);
	if (effect) {
		blacksway_scene_effect_autosize(effect);
		blacksway_scene_effect_invalidate(effect);
	}
}

void blacksway_scene_effect_add_extra(struct blacksway_scene_effect *effect,
		struct blacksway_scene_node *node, uint32_t part) {
	if (!effect || !node) {
		return;
	}
	struct blacksway_scene_effect_extra *extra;
	wl_list_for_each(extra, &effect->extra_nodes, link) {
		if (extra->node == node) {
			extra->part = part;
			node->effect_part = part;
			blacksway_scene_effect_autosize(effect);
			return;
		}
	}
	extra = calloc(1, sizeof(*extra));
	if (!extra) {
		return;
	}
	extra->effect = effect;
	extra->node = node;
	extra->part = part;
	node->effect_part = part;
	extra->node_destroy.notify = scene_effect_extra_node_destroy;
	wl_signal_add(&node->events.destroy, &extra->node_destroy);
	wl_list_insert(&effect->extra_nodes, &extra->link);
	scene_effect_update_extra_skip(effect);
	blacksway_scene_effect_autosize(effect);
	blacksway_scene_effect_invalidate(effect);
}

void blacksway_scene_effect_remove_extra(struct blacksway_scene_effect *effect,
		struct blacksway_scene_node *node) {
	if (!effect || !node) {
		return;
	}
	struct blacksway_scene_effect_extra *extra, *tmp;
	wl_list_for_each_safe(extra, tmp, &effect->extra_nodes, link) {
		if (extra->node == node) {
			wl_list_remove(&extra->link);
			wl_list_remove(&extra->node_destroy.link);
			node->skip_render = false;
			free(extra);
			blacksway_scene_effect_autosize(effect);
			blacksway_scene_effect_invalidate(effect);
			return;
		}
	}
}

void blacksway_scene_effect_update_extra(struct blacksway_scene_effect *effect,
		struct blacksway_scene_node *node) {
	if (!effect || !node) {
		return;
	}
	blacksway_scene_effect_autosize(effect);
	blacksway_scene_effect_invalidate(effect);
}

void blacksway_scene_effect_set_include_parts(
		struct blacksway_scene_effect *effect, uint32_t include_parts) {
	if (!effect || effect->include_parts == include_parts) {
		return;
	}
	effect->include_parts = include_parts;
	blacksway_scene_effect_autosize(effect);
}

void blacksway_scene_effect_set_size(struct blacksway_scene_effect *effect,
		int width, int height) {
	if (!effect) {
		return;
	}
	if (width < 0) {
		width = 0;
	}
	if (height < 0) {
		height = 0;
	}
	if (effect->width == width && effect->height == height) {
		return;
	}
	effect->width = width;
	effect->height = height;
	blacksway_scene_effect_invalidate(effect);
}

void blacksway_scene_effect_invalidate(struct blacksway_scene_effect *effect) {
	if (!effect) {
		return;
	}
	scene_effect_invalidate_captures(effect);
	scene_node_update(&effect->tree.node, NULL);
}

void blacksway_scene_effect_set_animation(struct blacksway_scene_effect *effect,
		const struct blacksway_scene_animation *animation) {
	if (!effect) {
		return;
	}
	struct wlr_box old_box;
	scene_effect_geometry_box(effect, &old_box);
	int ex, ey;
	bool visible = blacksway_scene_node_coords(&effect->tree.node, &ex, &ey);
	pixman_region32_t old_region;
	pixman_region32_init(&old_region);
	if (visible && old_box.width > 0 && old_box.height > 0) {
		pixman_region32_union_rect(&old_region, &old_region,
			ex + old_box.x, ey + old_box.y,
			old_box.width, old_box.height);
	}
	bool was_active = effect->animation.active;
	if (animation && animation->active) {
		effect->animation = *animation;
	} else {
		memset(&effect->animation, 0, sizeof(effect->animation));
		scene_effect_invalidate_captures(effect);
		if (was_active) {
			scene_effect_release_capture_caches(effect,
				scene_node_get_root(&effect->tree.node));
		}
	}
	scene_effect_update_extra_skip(effect);
	if (pixman_region32_not_empty(&old_region)) {
		scene_node_update(&effect->tree.node, &old_region);
	} else {
		scene_node_update(&effect->tree.node, NULL);
	}
}

void blacksway_scene_node_set_effect_part(struct blacksway_scene_node *node,
		uint32_t effect_part) {
	if (node) {
		node->effect_part = effect_part;
	}
}

void blacksway_scene_node_set_enabled(struct blacksway_scene_node *node, bool enabled) {
	if (node->enabled == enabled) {
		return;
	}

	int x, y;
	pixman_region32_t visible;
	pixman_region32_init(&visible);
	if (blacksway_scene_node_coords(node, &x, &y)) {
		scene_node_visibility(node, &visible);
	}

	node->enabled = enabled;

	scene_node_update(node, &visible);
}

void blacksway_scene_node_set_position(struct blacksway_scene_node *node, int x, int y) {
	if (node->x == x && node->y == y) {
		return;
	}

	node->x = x;
	node->y = y;
	scene_node_update(node, NULL);
}

void blacksway_scene_node_place_above(struct blacksway_scene_node *node,
		struct blacksway_scene_node *sibling) {
	assert(node != sibling);
	assert(node->parent == sibling->parent);

	if (node->link.prev == &sibling->link) {
		return;
	}

	wl_list_remove(&node->link);
	wl_list_insert(&sibling->link, &node->link);
	scene_node_update(node, NULL);
}

void blacksway_scene_node_place_below(struct blacksway_scene_node *node,
		struct blacksway_scene_node *sibling) {
	assert(node != sibling);
	assert(node->parent == sibling->parent);

	if (node->link.next == &sibling->link) {
		return;
	}

	wl_list_remove(&node->link);
	wl_list_insert(sibling->link.prev, &node->link);
	scene_node_update(node, NULL);
}

void blacksway_scene_node_raise_to_top(struct blacksway_scene_node *node) {
	struct blacksway_scene_node *current_top = wl_container_of(
		node->parent->children.prev, current_top, link);
	if (node == current_top) {
		return;
	}
	blacksway_scene_node_place_above(node, current_top);
}

void blacksway_scene_node_lower_to_bottom(struct blacksway_scene_node *node) {
	struct blacksway_scene_node *current_bottom = wl_container_of(
		node->parent->children.next, current_bottom, link);
	if (node == current_bottom) {
		return;
	}
	blacksway_scene_node_place_below(node, current_bottom);
}

void blacksway_scene_node_reparent(struct blacksway_scene_node *node,
		struct blacksway_scene_tree *new_parent) {
	assert(new_parent != NULL);

	if (node->parent == new_parent) {
		return;
	}

	/* Ensure that a node cannot become its own ancestor */
	for (struct blacksway_scene_tree *ancestor = new_parent; ancestor != NULL;
			ancestor = ancestor->node.parent) {
		assert(&ancestor->node != node);
	}

	int x, y;
	pixman_region32_t visible;
	pixman_region32_init(&visible);
	if (blacksway_scene_node_coords(node, &x, &y)) {
		scene_node_visibility(node, &visible);
	}

	wl_list_remove(&node->link);
	node->parent = new_parent;
	wl_list_insert(new_parent->children.prev, &node->link);
	scene_node_update(node, &visible);
}

bool blacksway_scene_node_coords(struct blacksway_scene_node *node,
		int *lx_ptr, int *ly_ptr) {
	assert(node);

	int lx = 0, ly = 0;
	bool enabled = true;
	while (true) {
		lx += node->x;
		ly += node->y;
		enabled = enabled && node->enabled;
		if (node->parent == NULL) {
			break;
		}

		node = &node->parent->node;
	}

	*lx_ptr = lx;
	*ly_ptr = ly;
	return enabled;
}

static void scene_node_for_each_scene_buffer(struct blacksway_scene_node *node,
		int lx, int ly, blacksway_scene_buffer_iterator_func_t user_iterator,
		void *user_data) {
	if (!node->enabled) {
		return;
	}

	lx += node->x;
	ly += node->y;

	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);
		user_iterator(scene_buffer, lx, ly, user_data);
	} else {
		struct wl_list *children = scene_node_get_children(node);
		if (children) {
			struct blacksway_scene_node *child;
			wl_list_for_each(child, children, link) {
				scene_node_for_each_scene_buffer(child, lx, ly, user_iterator, user_data);
			}
		}
	}
}

void blacksway_scene_node_for_each_buffer(struct blacksway_scene_node *node,
		blacksway_scene_buffer_iterator_func_t user_iterator, void *user_data) {
	scene_node_for_each_scene_buffer(node, 0, 0, user_iterator, user_data);
}

struct node_at_data {
	double lx, ly;
	double rx, ry;
	struct blacksway_scene_node *node;
};

static bool scene_node_at_iterator(struct blacksway_scene_node *node,
		int lx, int ly, void *data) {
	struct node_at_data *at_data = data;

	double rx = at_data->lx - lx;
	double ry = at_data->ly - ly;

	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);

		if (scene_buffer->point_accepts_input &&
				!scene_buffer->point_accepts_input(scene_buffer, &rx, &ry)) {
			return false;
		}
	} else if (node->type == BLACKSWAY_SCENE_NODE_RECT) {
		struct blacksway_scene_rect *rect = blacksway_scene_rect_from_node(node);
		if (!rect->accepts_input) {
			return false;
		} else if (!wlr_box_empty(&rect->clipped_region.area)
				&& wlr_box_contains_point(&rect->clipped_region.area, rx, ry)) {
			// Inside clipped region
			return false;
		}
	} else if (node->type == BLACKSWAY_SCENE_NODE_SHADOW
			|| node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR
			|| node->type == BLACKSWAY_SCENE_NODE_BLUR) {
		// Disable interaction
		return false;
	}

	at_data->rx = rx;
	at_data->ry = ry;
	at_data->node = node;
	return true;
}

struct blacksway_scene_node *blacksway_scene_node_at(struct blacksway_scene_node *node,
		double lx, double ly, double *nx, double *ny) {
	struct wlr_box box = {
		.x = floor(lx),
		.y = floor(ly),
		.width = 1,
		.height = 1
	};

	struct node_at_data data = {
		.lx = lx,
		.ly = ly
	};

	if (scene_nodes_in_box(node, &box, scene_node_at_iterator, &data)) {
		if (nx) {
			*nx = data.rx;
		}
		if (ny) {
			*ny = data.ry;
		}
		return data.node;
	}

	return NULL;
}

struct render_list_entry {
	struct blacksway_scene_node *node;
	bool highlight_transparent_region;
	int x, y;
};

static float get_luminance_multiplier(const struct wlr_color_luminances *src_lum,
		const struct wlr_color_luminances *dst_lum) {
	return (dst_lum->reference / src_lum->reference) * (src_lum->max / dst_lum->max);
}

static void scene_render_shadow_direct(struct blacksway_scene_shadow *shadow,
		int lx, int ly, const struct render_data *data,
		const struct blacksway_scene_animation *anim) {
	if (!shadow || !anim || !anim->active) {
		return;
	}
	float opacity = isfinite(anim->opacity) ? anim->opacity : 1.0f;
	if (opacity <= 0.0f) {
		return;
	}
	if (opacity > 1.0f) {
		opacity = 1.0f;
	}
	double scale_x = isfinite(anim->scale_x) && anim->scale_x > 0.0 ?
		anim->scale_x : 1.0;
	double scale_y = isfinite(anim->scale_y) && anim->scale_y > 0.0 ?
		anim->scale_y : 1.0;
	double offset_x = isfinite(anim->offset_x) ? anim->offset_x : 0.0;
	double offset_y = isfinite(anim->offset_y) ? anim->offset_y : 0.0;
	double anim_scale = (scale_x + scale_y) * 0.5;

	int local_x = lx - data->logical.x;
	int local_y = ly - data->logical.y;
	int base_w = shadow->width;
	int base_h = shadow->height;
	if (base_w <= 0 || base_h <= 0) {
		return;
	}
	int anim_w = (int)lround(base_w * scale_x);
	int anim_h = (int)lround(base_h * scale_y);
	if (anim_w < 1) {
		anim_w = 1;
	}
	if (anim_h < 1) {
		anim_h = 1;
	}
	int anim_x = local_x + (int)lround((base_w - anim_w) / 2.0 + offset_x);
	int anim_y = local_y + (int)lround((base_h - anim_h) / 2.0 + offset_y);

	pixman_region32_t render_region;
	pixman_region32_init_rect(&render_region, anim_x, anim_y,
		anim_w, anim_h);
	logical_to_buffer_coords(&render_region, data, true);
	pixman_region32_intersect(&render_region, &render_region, &data->damage);
	if (pixman_region32_empty(&render_region)) {
		pixman_region32_fini(&render_region);
		return;
	}

	struct wlr_box dst_box = {
		.x = anim_x,
		.y = anim_y,
		.width = anim_w,
		.height = anim_h,
	};
	transform_output_box(&dst_box, data);
	enum wl_output_transform node_transform =
		wlr_output_transform_compose(WL_OUTPUT_TRANSFORM_NORMAL,
			data->transform);

	struct wlr_box clipped_box = shadow->clipped_region.area;
	clipped_box.x = anim_x + (int)lround(clipped_box.x * scale_x);
	clipped_box.y = anim_y + (int)lround(clipped_box.y * scale_y);
	clipped_box.width = (int)lround(clipped_box.width * scale_x);
	clipped_box.height = (int)lround(clipped_box.height * scale_y);
	transform_output_box(&clipped_box, data);
	struct fx_corner_radii clipped_corners = corner_radii_new(
		(int)lround(shadow->clipped_region.corners.top_left * anim_scale),
		(int)lround(shadow->clipped_region.corners.top_right * anim_scale),
		(int)lround(shadow->clipped_region.corners.bottom_right * anim_scale),
		(int)lround(shadow->clipped_region.corners.bottom_left * anim_scale));
	fx_corner_radii_transform(node_transform, &clipped_corners);

	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(data->render_pass);
	struct fx_render_box_shadow_options shadow_options = {
		.box = dst_box,
		.clipped_region = {
			.area = clipped_box,
			.corners = fx_corner_radii_scale(clipped_corners,
				data->scale),
		},
		.blur_sigma = shadow->blur_sigma * (float)anim_scale,
		.corner_radius = shadow->corner_radius * data->scale *
			(float)anim_scale,
		.color = {
			.r = shadow->color[0] * opacity,
			.g = shadow->color[1] * opacity,
			.b = shadow->color[2] * opacity,
			.a = shadow->color[3] * opacity,
		},
		.clip = &render_region,
	};
	fx_render_pass_add_box_shadow(fx_pass, &shadow_options);
	pixman_region32_fini(&render_region);
}

static void scene_render_effect_shadows_direct(
		struct blacksway_scene_node *node, int lx, int ly,
		const struct render_data *data,
		const struct blacksway_scene_animation *anim,
		uint32_t inherited_part) {
	if (!node || !node->enabled || node->skip_render) {
		return;
	}
	uint32_t part = node->effect_part ? node->effect_part : inherited_part;
	if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
		struct blacksway_scene_tree *tree =
			blacksway_scene_tree_from_node(node);
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &tree->children, link) {
			scene_render_effect_shadows_direct(child,
				lx + child->x, ly + child->y, data, anim, part);
		}
		return;
	}
	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &effect->tree.children, link) {
			scene_render_effect_shadows_direct(child,
				lx + child->x, ly + child->y, data, anim, part);
		}
		return;
	}
	if (node->type == BLACKSWAY_SCENE_NODE_SHADOW &&
			(part & BLACKSWAY_SCENE_EFFECT_PART_SHADOW)) {
		scene_render_shadow_direct(
			blacksway_scene_shadow_from_node(node), lx, ly, data, anim);
	}
}

static void effect_render_node(struct blacksway_scene_node *node,
		int lx, int ly, const struct render_data *data,
		uint32_t inherited_part, uint32_t include_mask,
		bool render_included) {
	if (!node->enabled) {
		return;
	}
	uint32_t part = node->effect_part ? node->effect_part : inherited_part;
	if (part != BLACKSWAY_SCENE_EFFECT_PART_NONE) {
		bool included = (part & include_mask) != 0;
		if (included != render_included) {
			return;
		}
	}

	if (node->type == BLACKSWAY_SCENE_NODE_TREE ||
			node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct wl_list *children = scene_node_get_children(node);
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			effect_render_node(child, lx + child->x, ly + child->y, data,
				part, include_mask, render_included);
		}
		return;
	}

	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(data->render_pass);
	int width = 0, height = 0;
	scene_node_get_size(node, &width, &height);
	if (width <= 0 || height <= 0) {
		return;
	}

	int local_x = lx - data->logical.x;
	int local_y = ly - data->logical.y;
	pixman_region32_t render_region;
	pixman_region32_init_rect(&render_region, local_x, local_y, width, height);
	logical_to_buffer_coords(&render_region, data, true);
	pixman_region32_intersect(&render_region, &render_region, &data->damage);
	if (pixman_region32_empty(&render_region)) {
		pixman_region32_fini(&render_region);
		return;
	}

	struct wlr_box dst_box = {
		.x = local_x,
		.y = local_y,
		.width = width,
		.height = height,
	};
	transform_output_box(&dst_box, data);
	enum wl_output_transform node_transform =
		wlr_output_transform_compose(WL_OUTPUT_TRANSFORM_NORMAL, data->transform);

	switch (node->type) {
	case BLACKSWAY_SCENE_NODE_TREE:
	case BLACKSWAY_SCENE_NODE_EFFECT:
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:
	case BLACKSWAY_SCENE_NODE_BLUR:
		break;
	case BLACKSWAY_SCENE_NODE_RECT:;
		struct blacksway_scene_rect *scene_rect =
			blacksway_scene_rect_from_node(node);
		struct fx_corner_radii rect_corners = scene_rect->corners;
		fx_corner_radii_transform(node_transform, &rect_corners);

		struct wlr_box clipped_box = scene_rect->clipped_region.area;
		struct fx_corner_radii clipped_corners =
			scene_rect->clipped_region.corners;
		clipped_box.x += local_x;
		clipped_box.y += local_y;
		transform_output_box(&clipped_box, data);
		fx_corner_radii_transform(node_transform, &clipped_corners);

		struct wlr_render_color rect_color = { 0.0, 0.0, 0.0, 1.0 };
		if (scene_rect->fill.type == FILL_SOLID_COLOR) {
			rect_color.r = scene_rect->fill.solid_color[0];
			rect_color.g = scene_rect->fill.solid_color[1];
			rect_color.b = scene_rect->fill.solid_color[2];
			rect_color.a = scene_rect->fill.solid_color[3];
		}
		struct fx_render_rect_options rect_options = {
			.base = {
				.box = dst_box,
				.color = rect_color,
				.clip = &render_region,
			},
			.clipped_region = {
				.area = clipped_box,
				.corners = fx_corner_radii_scale(clipped_corners,
					data->scale),
			},
			.fill_type = scene_rect->fill.type,
			.gradient = scene_rect->fill.gradient,
		};
		if (!fx_corner_radii_is_empty(&rect_corners)) {
			struct fx_render_rounded_rect_options rounded = {
				.base = rect_options.base,
				.corners = fx_corner_radii_scale(rect_corners,
					data->scale),
				.clipped_region = rect_options.clipped_region,
				.fill_type = rect_options.fill_type,
				.gradient = rect_options.gradient,
			};
			fx_render_pass_add_rounded_rect(fx_pass, &rounded);
		} else {
			fx_render_pass_add_rect(fx_pass, &rect_options);
		}
		break;
	case BLACKSWAY_SCENE_NODE_BUFFER:;
		struct blacksway_scene_buffer *scene_buffer =
			blacksway_scene_buffer_from_node(node);
		if (scene_buffer->is_single_pixel_buffer) {
			wlr_render_pass_add_rect(data->render_pass,
				&(struct wlr_render_rect_options){
				.box = dst_box,
				.color = {
					.r = (float)scene_buffer->single_pixel_buffer_color[0] / (float)UINT32_MAX,
					.g = (float)scene_buffer->single_pixel_buffer_color[1] / (float)UINT32_MAX,
					.b = (float)scene_buffer->single_pixel_buffer_color[2] / (float)UINT32_MAX,
					.a = (float)scene_buffer->single_pixel_buffer_color[3] /
						(float)UINT32_MAX * scene_buffer->opacity,
				},
				.clip = &render_region,
			});
			break;
		}
		struct wlr_texture *texture = scene_buffer_get_texture(
			scene_buffer, data->output->output->renderer);
		if (texture == NULL) {
			scene_output_damage(data->output, &render_region);
			break;
		}
		struct fx_corner_radii buffer_corners = scene_buffer->corners;
		enum wl_output_transform transform =
			wlr_output_transform_invert(scene_buffer->transform);
		transform = wlr_output_transform_compose(transform, data->transform);
		fx_corner_radii_transform(transform, &buffer_corners);

		struct wlr_color_primaries primaries = {0};
		if (scene_buffer->primaries != 0) {
			wlr_color_primaries_from_named(&primaries, scene_buffer->primaries);
		}
		struct wlr_color_luminances src_lum, srgb_lum;
		wlr_color_transfer_function_get_default_luminance(
			scene_buffer->transfer_function, &src_lum);
		wlr_color_transfer_function_get_default_luminance(
			WLR_COLOR_TRANSFER_FUNCTION_SRGB, &srgb_lum);
		float luminance_multiplier = get_luminance_multiplier(&src_lum,
			&srgb_lum);

		struct fx_render_texture_options tex_options = {
			.base = (struct wlr_render_texture_options){
				.texture = texture,
				.src_box = scene_buffer->src_box,
				.dst_box = dst_box,
				.transform = transform,
				.clip = &render_region,
				.alpha = &scene_buffer->opacity,
				.filter_mode = scene_buffer->filter_mode,
				.blend_mode = WLR_RENDER_BLEND_MODE_PREMULTIPLIED,
				.transfer_function = scene_buffer->transfer_function,
				.primaries = scene_buffer->primaries != 0 ? &primaries : NULL,
				.color_encoding = scene_buffer->color_encoding,
				.color_range = scene_buffer->color_range,
				.luminance_multiplier = &luminance_multiplier,
				.wait_timeline = scene_buffer->wait_timeline,
				.wait_point = scene_buffer->wait_point,
			},
			.clip_box = &dst_box,
			.corners = fx_corner_radii_scale(buffer_corners, data->scale),
			.clipped_region = {0},
		};
		fx_render_pass_add_texture(fx_pass, &tex_options);
		struct blacksway_scene_output_sample_event sample_event = {
			.output = data->output,
			.direct_scanout = false,
			.release_timeline = data->output->in_timeline,
			.release_point = data->output->in_point,
		};
		wl_signal_emit_mutable(&scene_buffer->events.output_sample,
			&sample_event);
		break;
	case BLACKSWAY_SCENE_NODE_SHADOW:;
		struct blacksway_scene_shadow *scene_shadow =
			blacksway_scene_shadow_from_node(node);
		struct wlr_box shadow_clipped_box =
			scene_shadow->clipped_region.area;
		struct fx_corner_radii shadow_clipped_corners =
			scene_shadow->clipped_region.corners;
		shadow_clipped_box.x += local_x;
		shadow_clipped_box.y += local_y;
		transform_output_box(&shadow_clipped_box, data);
		fx_corner_radii_transform(node_transform,
			&shadow_clipped_corners);
		struct fx_render_box_shadow_options shadow_options = {
			.box = dst_box,
			.clipped_region = {
				.area = shadow_clipped_box,
				.corners = fx_corner_radii_scale(
					shadow_clipped_corners, data->scale),
			},
			.blur_sigma = scene_shadow->blur_sigma,
			.corner_radius = scene_shadow->corner_radius * data->scale,
			.color = {
				.r = scene_shadow->color[0],
				.g = scene_shadow->color[1],
				.b = scene_shadow->color[2],
				.a = scene_shadow->color[3],
			},
			.clip = &render_region,
		};
		fx_render_pass_add_box_shadow(fx_pass, &shadow_options);
		break;
	}

	pixman_region32_fini(&render_region);
}

static bool effect_shader_usable(struct fx_renderer *fxr,
		const struct blacksway_fx_shader *shader) {
	if (!fxr || !shader) {
		return false;
	}
	struct fx_custom_shader *compiled = fx_custom_shader_get(fxr, shader);
	return compiled && !compiled->failed && compiled->program;
}

static void scene_render_effect_extras(struct blacksway_scene_effect *effect,
		const struct render_data *data, uint32_t include_mask,
		bool render_included) {
	struct blacksway_scene_effect_extra *extra;
	wl_list_for_each(extra, &effect->extra_nodes, link) {
		if (!extra->node) {
			continue;
		}
		int lx = 0, ly = 0;
		blacksway_scene_node_coords(extra->node, &lx, &ly);
		effect_render_node(extra->node, lx, ly, data,
			extra->part, include_mask, render_included);
	}
}

static void scene_render_effect_direct_all(struct blacksway_scene_effect *effect,
		const struct render_list_entry *entry, const struct render_data *data,
		uint32_t include_mask, bool render_included) {
	struct blacksway_scene_node *child;
	wl_list_for_each(child, &effect->tree.children, link) {
		effect_render_node(child, entry->x + child->x,
			entry->y + child->y, data,
			BLACKSWAY_SCENE_EFFECT_PART_NONE,
			include_mask, render_included);
	}
	scene_render_effect_extras(effect, data, include_mask, render_included);
}

static void scene_render_effect_builtin_animation(
		struct blacksway_scene_effect *effect, struct fx_framebuffer *source,
		int capture_origin_x, int capture_origin_y,
		struct wlr_box capture, const struct render_data *data,
		pixman_region32_t *render_region) {
	const struct blacksway_scene_animation *anim = &effect->animation;
	if (anim->opacity <= 0.0f) {
		return;
	}
	double scale_x = isfinite(anim->scale_x) && anim->scale_x > 0.0 ?
		anim->scale_x : 1.0;
	double scale_y = isfinite(anim->scale_y) && anim->scale_y > 0.0 ?
		anim->scale_y : 1.0;
	int width = (int)lround(capture.width * scale_x);
	int height = (int)lround(capture.height * scale_y);
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}
	int x = capture_origin_x +
		(int)lround((capture.width - width) / 2.0 + anim->offset_x);
	int y = capture_origin_y +
		(int)lround((capture.height - height) / 2.0 + anim->offset_y);
	struct wlr_box dst_box = {
		.x = x - data->logical.x,
		.y = y - data->logical.y,
		.width = width,
		.height = height,
	};
	transform_output_box(&dst_box, data);
	float alpha = anim->opacity;
	if (alpha > 1.0f) {
		alpha = 1.0f;
	}
	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(data->render_pass);
	fx_render_pass_add_framebuffer_texture(fx_pass, source, dst_box,
		data->transform, render_region, alpha);
}

static void scene_render_effect(struct blacksway_scene_node *node,
		const struct render_list_entry *entry, const struct render_data *data,
		pixman_region32_t *render_region) {
	struct blacksway_scene_effect *effect =
		blacksway_scene_effect_from_node(node);
	struct wlr_renderer *renderer = data->output->output->renderer;
	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(data->render_pass);
	struct fx_renderer *fxr = wlr_renderer_is_fx(renderer) ?
		fx_get_renderer(renderer) : NULL;
	struct blacksway_fx_shader *window_shader = effect->shader;
	bool anim_active = effect->animation.active;
	bool window_usable = effect_shader_usable(fxr, window_shader);
	bool anim_usable = anim_active &&
		effect_shader_usable(fxr, effect->animation.shader);
	bool direct_shadow = anim_active && !anim_usable && !window_usable;

	if (!anim_active && !window_usable) {
		scene_render_effect_direct_all(effect, entry, data,
			BLACKSWAY_SCENE_EFFECT_PART_ALL, true);
		return;
	}

	bool capture_all = anim_active;
	struct wlr_box capture = capture_all ? effect->bounds :
		effect->capture_bounds;
	uint32_t include_mask = capture_all ? BLACKSWAY_SCENE_EFFECT_PART_ALL :
		effect->include_parts;
	if (capture.width <= 0 || capture.height <= 0) {
		scene_render_effect_direct_all(effect, entry, data,
			BLACKSWAY_SCENE_EFFECT_PART_ALL, true);
		return;
	}

	if (direct_shadow) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, &effect->tree.children, link) {
			scene_render_effect_shadows_direct(child,
				entry->x + child->x, entry->y + child->y,
				data, &effect->animation,
				BLACKSWAY_SCENE_EFFECT_PART_NONE);
		}
	}
	uint32_t capture_include_mask = include_mask;
	if (direct_shadow) {
		capture_include_mask &=
			~BLACKSWAY_SCENE_EFFECT_PART_SHADOW;
	}

	if (!capture_all) {
		// Excluded parts are rendered directly on the output around the
		// window shader capture.
		scene_render_effect_direct_all(effect, entry, data, include_mask,
			false);
	}

	double scale = data->scale > 0 ? data->scale : 1.0;
	int buf_w = (int)ceil(capture.width * scale);
	int buf_h = (int)ceil(capture.height * scale);
	if (buf_w < 1) {
		buf_w = 1;
	}
	if (buf_h < 1) {
		buf_h = 1;
	}
	int capture_origin_x = entry->x + capture.x;
	int capture_origin_y = entry->y + capture.y;

	bool capture_cache = anim_active;
	bool capture_cache_hit = false;
	struct fx_framebuffer *raw = NULL;
	struct blacksway_scene_effect_capture_cache *cache = NULL;
	if (capture_cache) {
		int cache_index = -1;
		for (size_t i = 0;
				i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
			struct blacksway_scene_effect_capture_cache *candidate =
				&effect->capture_caches[i];
			if (candidate->renderer_id == fxr->instance_id &&
					candidate->width == capture.width &&
					candidate->height == capture.height &&
					candidate->buffer_width == buf_w &&
					candidate->buffer_height == buf_h &&
					candidate->scale == scale &&
					candidate->include_mask == capture_include_mask) {
				cache_index = (int)i;
				break;
			}
		}
		if (cache_index < 0) {
			uint64_t oldest = UINT64_MAX;
			for (size_t i = 0;
					i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
				struct blacksway_scene_effect_capture_cache *candidate =
					&effect->capture_caches[i];
				if (candidate->renderer_id == 0) {
					cache_index = (int)i;
					break;
				}
				if (candidate->last_used < oldest) {
					oldest = candidate->last_used;
					cache_index = (int)i;
				}
			}
			cache = &effect->capture_caches[cache_index];
			if (cache->renderer_id == fxr->instance_id) {
				fx_renderer_release_effect_buffer_slot(fxr,
					(int)(effect->capture_cache_slot_base +
						cache_index));
			}
			memset(cache, 0, sizeof(*cache));
			cache->renderer_id = fxr->instance_id;
			cache->width = capture.width;
			cache->height = capture.height;
			cache->buffer_width = buf_w;
			cache->buffer_height = buf_h;
			cache->scale = scale;
			cache->include_mask = capture_include_mask;
		}
		cache = &effect->capture_caches[cache_index];
		cache->last_used = next_effect_capture_use++;
		raw = fx_renderer_get_effect_buffer_slot(fxr,
			data->output->output->allocator, buf_w, buf_h,
			(int)(effect->capture_cache_slot_base + cache_index));
		if (raw) {
			capture_cache_hit = cache->valid && cache->fb == raw;
		}
	} else {
		raw = fx_renderer_get_effect_buffer_slot(fxr,
			data->output->output->allocator, buf_w, buf_h, 0);
	}
	if (scene_animation_trace_enabled()) {
		wlr_log(WLR_INFO, "ANIMTRACE capture output=%s logical=%dx%d "
			"buffer=%dx%d scale=%.2f window_shader=%d anim_shader=%d "
			"cache=%s",
			data->output->output->name, capture.width, capture.height,
			buf_w, buf_h, scale, window_usable ? 1 : 0,
			anim_usable ? 1 : 0, !capture_cache ? "off" :
			(capture_cache_hit ? "hit" : "miss"));
	}
	if (!raw) {
		if (capture_cache && cache) {
			cache->valid = false;
		}
		scene_render_effect_direct_all(effect, entry, data, include_mask,
			true);
		if (!capture_all) {
			scene_render_effect_direct_all(effect, entry, data,
				BLACKSWAY_SCENE_EFFECT_PART_ALL, true);
		}
		return;
	}

	struct fx_framebuffer *saved_buffer = fx_pass->buffer;
	float saved_proj[9];
	memcpy(saved_proj, fx_pass->projection_matrix, sizeof(saved_proj));
	int parent_w = saved_buffer->buffer->width;
	int parent_h = saved_buffer->buffer->height;

	if (!capture_cache_hit) {
		fx_pass->buffer = raw;
		matrix_projection(fx_pass->projection_matrix, buf_w, buf_h,
			WL_OUTPUT_TRANSFORM_FLIPPED_180);
		fx_framebuffer_bind(raw);
		glViewport(0, 0, buf_w, buf_h);
		glDisable(GL_BLEND);
		glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		struct render_data cap_data = *data;
		cap_data.transform = WL_OUTPUT_TRANSFORM_NORMAL;
		cap_data.logical = (struct wlr_box){
			.x = capture_origin_x,
			.y = capture_origin_y,
			.width = capture.width,
			.height = capture.height,
		};
		cap_data.trans_width = buf_w;
		cap_data.trans_height = buf_h;
		cap_data.damage = (pixman_region32_t){0};
		pixman_region32_init_rect(&cap_data.damage, 0, 0, buf_w, buf_h);

		struct blacksway_scene_node *child;
		wl_list_for_each(child, &effect->tree.children, link) {
			effect_render_node(child, entry->x + child->x,
				entry->y + child->y, &cap_data,
				BLACKSWAY_SCENE_EFFECT_PART_NONE,
				capture_include_mask, true);
		}
		scene_render_effect_extras(effect, &cap_data,
			capture_include_mask, true);
		pixman_region32_fini(&cap_data.damage);

		fx_pass->buffer = saved_buffer;
		memcpy(fx_pass->projection_matrix, saved_proj, sizeof(saved_proj));
		fx_framebuffer_bind(saved_buffer);
		glViewport(0, 0, parent_w, parent_h);

		if (capture_cache && cache) {
			cache->valid = true;
			cache->fb = raw;
		}
	}

	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	float now_sec = (float)now.tv_sec + (float)now.tv_nsec / 1000000000.0f;

	struct fx_framebuffer *final_source = raw;
	if (anim_active && window_usable) {
		struct fx_framebuffer *shaded =
			fx_renderer_get_effect_buffer_slot(fxr,
				data->output->output->allocator, buf_w, buf_h, 1);
		if (shaded) {
			fx_pass->buffer = shaded;
			matrix_projection(fx_pass->projection_matrix, buf_w, buf_h,
				WL_OUTPUT_TRANSFORM_FLIPPED_180);
			fx_framebuffer_bind(shaded);
			glViewport(0, 0, buf_w, buf_h);
			glDisable(GL_BLEND);
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			pixman_region32_t full_region;
			pixman_region32_init_rect(&full_region, 0, 0,
				buf_w, buf_h);
			struct fx_render_effect_shader_options win_opts = {
				.shader = window_shader,
				.source = raw,
				.dst_box = { .width = buf_w, .height = buf_h },
				.transform = WL_OUTPUT_TRANSFORM_NORMAL,
				.clip = &full_region,
				.logical_width = effect->width,
				.logical_height = effect->height,
				.scale = data->scale,
				.time = now_sec,
			};
			if (fx_render_pass_add_effect_shader(fx_pass, &win_opts)) {
				final_source = shaded;
			}
			pixman_region32_fini(&full_region);
			fx_pass->buffer = saved_buffer;
			memcpy(fx_pass->projection_matrix, saved_proj,
				sizeof(saved_proj));
			fx_framebuffer_bind(saved_buffer);
			glViewport(0, 0, parent_w, parent_h);
		}
	}

	struct wlr_box capture_dst = {
		.x = capture_origin_x - data->logical.x,
		.y = capture_origin_y - data->logical.y,
		.width = capture.width,
		.height = capture.height,
	};
	transform_output_box(&capture_dst, data);

	if (anim_active) {
		const struct blacksway_scene_animation *anim = &effect->animation;
		bool drawn = false;
		if (anim_usable) {
			struct fx_render_effect_shader_options anim_opts = {
				.shader = anim->shader,
				.source = final_source,
				.dst_box = capture_dst,
				.transform = data->transform,
				.clip = render_region,
				.logical_width = effect->width,
				.logical_height = effect->height,
				.scale = data->scale,
				.time = anim->time > 0.0f ? anim->time : now_sec,
				.anim_progress = anim->progress,
				.anim_linear_progress = anim->linear_progress,
				.anim_direction = anim->direction,
				.anim_random_seed = {
					anim->random_seed[0], anim->random_seed[1],
					anim->random_seed[2], anim->random_seed[3],
				},
			};
			drawn = fx_render_pass_add_effect_shader(fx_pass, &anim_opts);
		}
		if (!drawn) {
			scene_render_effect_builtin_animation(effect,
				final_source, capture_origin_x, capture_origin_y,
				capture, data, render_region);
		}
		return;
	}

	struct fx_render_effect_shader_options opts = {
		.shader = window_shader,
		.source = final_source,
		.dst_box = capture_dst,
		.transform = data->transform,
		.clip = render_region,
		.logical_width = effect->width,
		.logical_height = effect->height,
		.scale = data->scale,
		.time = now_sec,
	};
	if (!fx_render_pass_add_effect_shader(fx_pass, &opts)) {
		scene_render_effect_direct_all(effect, entry, data, include_mask,
			true);
	}
}

static void scene_entry_render(struct render_list_entry *entry, const struct render_data *data) {
	struct blacksway_scene_node *node = entry->node;
	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(data->render_pass);

	pixman_region32_t render_region;
	pixman_region32_init(&render_region);
	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		struct wlr_box box;
		scene_effect_geometry_box(effect, &box);
		if (box.width > 0 && box.height > 0) {
			pixman_region32_init_rect(&render_region,
				entry->x + box.x, entry->y + box.y,
				box.width, box.height);
		}
	} else if (node->type == BLACKSWAY_SCENE_NODE_BLUR &&
			blacksway_scene_blur_from_node(node)->animation.active) {
		struct blacksway_scene_blur *blur =
			blacksway_scene_blur_from_node(node);
		struct wlr_box box;
		scene_blur_geometry_box(blur, &box);
		if (box.width > 0 && box.height > 0) {
			pixman_region32_init_rect(&render_region,
				entry->x + box.x, entry->y + box.y,
				box.width, box.height);
		}
	} else {
		pixman_region32_copy(&render_region, &node->visible);
	}
	pixman_region32_translate(&render_region, -data->logical.x, -data->logical.y);
	logical_to_buffer_coords(&render_region, data, true);
	pixman_region32_intersect(&render_region, &render_region, &data->damage);
	if (node->type == BLACKSWAY_SCENE_NODE_BLUR) {
		struct blacksway_scene_blur *blur =
			blacksway_scene_blur_from_node(node);
		if (blur->region_set) {
			pixman_region32_t clip;
			pixman_region32_init(&clip);
			pixman_region32_copy(&clip, &blur->region);
			pixman_region32_translate(&clip,
				entry->x - data->logical.x,
				entry->y - data->logical.y);
			logical_to_buffer_coords(&clip, data, true);
			pixman_region32_intersect(&render_region,
				&render_region, &clip);
			pixman_region32_fini(&clip);
		}
	}
	if (pixman_region32_empty(&render_region)) {
		pixman_region32_fini(&render_region);
		return;
	}

	int x = entry->x - data->logical.x;
	int y = entry->y - data->logical.y;

	struct wlr_box dst_box = {
		.x = x,
		.y = y,
	};
	scene_node_get_size(node, &dst_box.width, &dst_box.height);
	transform_output_box(&dst_box, data);

	pixman_region32_t opaque;
	pixman_region32_init(&opaque);
	scene_node_opaque_region(node, x, y, &opaque);
	logical_to_buffer_coords(&opaque, data, false);
	pixman_region32_subtract(&opaque, &render_region, &opaque);

	enum wl_output_transform node_transform =
		wlr_output_transform_compose(WL_OUTPUT_TRANSFORM_NORMAL, data->transform);

	struct blacksway_scene *scene = data->output->scene;
	// TODO: function for each case?
	switch (node->type) {
	case BLACKSWAY_SCENE_NODE_TREE:
		assert(false);
		break;
	case BLACKSWAY_SCENE_NODE_EFFECT:
		scene_render_effect(node, entry, data, &render_region);
		break;
	case BLACKSWAY_SCENE_NODE_RECT:;
		struct blacksway_scene_rect *scene_rect = blacksway_scene_rect_from_node(node);
		struct fx_corner_radii rect_corners = scene_rect->corners;

		fx_corner_radii_transform(node_transform, &rect_corners);

		struct wlr_box rect_clipped_region_box = scene_rect->clipped_region.area;
		struct fx_corner_radii rect_clipped_corners = scene_rect->clipped_region.corners;

		// Node relative -> Root relative
		rect_clipped_region_box.x += x;
		rect_clipped_region_box.y += y;

		transform_output_box(&rect_clipped_region_box, data);
		fx_corner_radii_transform(node_transform, &rect_clipped_corners);

		struct wlr_render_color rect_color = { 0.0, 0.0, 0.0, 1.0 };
		if (scene_rect->fill.type == FILL_SOLID_COLOR) {
			rect_color.r = scene_rect->fill.solid_color[0];
			rect_color.g = scene_rect->fill.solid_color[1];
			rect_color.b = scene_rect->fill.solid_color[2];
			rect_color.a = scene_rect->fill.solid_color[3];
		}

		struct fx_render_rect_options rect_options = {
			.base = {
				.box = dst_box,
				.color = rect_color,
				.clip = &render_region,
			},
			.clipped_region = {
				.area = rect_clipped_region_box,
				.corners = fx_corner_radii_scale(rect_clipped_corners, data->scale),
			},
			.fill_type = scene_rect->fill.type,
			.gradient = scene_rect->fill.gradient,
		};

		// TODO: Use the base wlr_render_pass_add_rect as a fast-path in the future
		if (!fx_corner_radii_is_empty(&rect_corners)) {
			struct fx_render_rounded_rect_options rounded_rect_options = {
				.base = rect_options.base,
				.corners = fx_corner_radii_scale(rect_corners, data->scale),
				.clipped_region = rect_options.clipped_region,
				.fill_type = scene_rect->fill.type,
				.gradient = scene_rect->fill.gradient,
			};
			fx_render_pass_add_rounded_rect(fx_pass, &rounded_rect_options);
		} else {
			fx_render_pass_add_rect(fx_pass, &rect_options);
		}
		break;
	case BLACKSWAY_SCENE_NODE_BUFFER:;
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);
		struct fx_corner_radii buffer_corners = scene_buffer->corners;

		if (scene_buffer->is_single_pixel_buffer) {
			// TODO: Render blur/rounded corners/etc here:

			// Render the buffer as a rect, this is likely to be more efficient
			wlr_render_pass_add_rect(data->render_pass, &(struct wlr_render_rect_options){
				.box = dst_box,
				.color = {
					.r = (float)scene_buffer->single_pixel_buffer_color[0] / (float)UINT32_MAX,
					.g = (float)scene_buffer->single_pixel_buffer_color[1] / (float)UINT32_MAX,
					.b = (float)scene_buffer->single_pixel_buffer_color[2] / (float)UINT32_MAX,
					.a = (float)scene_buffer->single_pixel_buffer_color[3] /
						(float)UINT32_MAX * scene_buffer->opacity,
				},
				.clip = &render_region,
			});
			break;
		}

		struct wlr_texture *texture = scene_buffer_get_texture(scene_buffer,
			data->output->output->renderer);
		if (texture == NULL) {
			scene_output_damage(data->output, &render_region);
			break;
		}

		enum wl_output_transform transform =
			wlr_output_transform_invert(scene_buffer->transform);
		transform = wlr_output_transform_compose(transform, data->transform);
		fx_corner_radii_transform(transform, &buffer_corners);

		struct wlr_color_primaries primaries = {0};
		if (scene_buffer->primaries != 0) {
			wlr_color_primaries_from_named(&primaries, scene_buffer->primaries);
		}

		struct wlr_color_luminances src_lum, srgb_lum;
		wlr_color_transfer_function_get_default_luminance(
			scene_buffer->transfer_function, &src_lum);
		wlr_color_transfer_function_get_default_luminance(
			WLR_COLOR_TRANSFER_FUNCTION_SRGB, &srgb_lum);
		float luminance_multiplier = get_luminance_multiplier(&src_lum, &srgb_lum);

		struct fx_render_texture_options tex_options = {
			.base = (struct wlr_render_texture_options){
				.texture = texture,
				.src_box = scene_buffer->src_box,
				.dst_box = dst_box,
				.transform = transform,
				.clip = &render_region, // Render with the smaller region, clipping CSD
				.alpha = &scene_buffer->opacity,
				.filter_mode = scene_buffer->filter_mode,
				.blend_mode = !data->output->scene->calculate_visibility ||
					!pixman_region32_empty(&opaque) ?
					WLR_RENDER_BLEND_MODE_PREMULTIPLIED : WLR_RENDER_BLEND_MODE_NONE,
				.transfer_function = scene_buffer->transfer_function,
				.primaries = scene_buffer->primaries != 0 ? &primaries : NULL,
				.color_encoding = scene_buffer->color_encoding,
				.color_range = scene_buffer->color_range,
				.luminance_multiplier = &luminance_multiplier,
				.wait_timeline = scene_buffer->wait_timeline,
				.wait_point = scene_buffer->wait_point,
			},
			.clip_box = &dst_box,
			.corners = fx_corner_radii_scale(buffer_corners, data->scale),
			.clipped_region = {0},
		};

		// TODO: Use the base wlr_render_pass_add_texture as a fast-path in the future
		fx_render_pass_add_texture(fx_pass, &tex_options);

		struct blacksway_scene_output_sample_event sample_event = {
			.output = data->output,
			.direct_scanout = false,
			.release_timeline = data->output->in_timeline,
			.release_point = data->output->in_point,
		};
		wl_signal_emit_mutable(&scene_buffer->events.output_sample, &sample_event);

		if (entry->highlight_transparent_region) {
			wlr_render_pass_add_rect(data->render_pass, &(struct wlr_render_rect_options){
					.box = dst_box,
					.color = { .r = 0, .g = 0.3, .b = 0, .a = 0.3 },
					.clip = &opaque,
			});
		}
		break;
	case BLACKSWAY_SCENE_NODE_SHADOW:;
		struct blacksway_scene_shadow *scene_shadow = blacksway_scene_shadow_from_node(node);

		struct wlr_box shadow_clipped_region_box = scene_shadow->clipped_region.area;
		struct fx_corner_radii shadow_clipped_corners = scene_shadow->clipped_region.corners;

		// Node relative -> Root relative
		shadow_clipped_region_box.x += x;
		shadow_clipped_region_box.y += y;

		transform_output_box(&shadow_clipped_region_box, data);
		fx_corner_radii_transform(node_transform, &shadow_clipped_corners);

		struct fx_render_box_shadow_options shadow_options = {
			.box = dst_box,
			.clipped_region = {
				.area = shadow_clipped_region_box,
				.corners = fx_corner_radii_scale(shadow_clipped_corners, data->scale),
			},
			.blur_sigma = scene_shadow->blur_sigma,
			.corner_radius = scene_shadow->corner_radius * data->scale,
			.color = {
				.r = scene_shadow->color[0],
				.g = scene_shadow->color[1],
				.b = scene_shadow->color[2],
				.a = scene_shadow->color[3],
			},
			.clip = &render_region,
		};
		fx_render_pass_add_box_shadow(fx_pass, &shadow_options);
		break;
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:;
		struct blacksway_scene_optimized_blur *scene_blur = blacksway_scene_optimized_blur_from_node(node);
		// Re-render the optimized blur buffer when needed. Retry rendering
		// until there's a visible blur_node.
		if (fx_pass->has_blur && is_scene_blur_enabled(&scene->blur_data)
				&& scene_blur->dirty) {
			const float opacity = 1.0f;
			enum wl_output_transform transform =
				wlr_output_transform_invert(data->transform);
			transform = wlr_output_transform_compose(transform, data->transform);
			struct fx_render_blur_pass_options blur_options = {
				.tex_options = {
					.base = {
						.transform = transform,
						.alpha = &opacity,
						.blend_mode = WLR_RENDER_BLEND_MODE_NONE,
						.dst_box = dst_box,
					},
					.clip_box = &dst_box,
					.discard_transparent = false,
					.clipped_region = {0}
				},
				.blur_data = &scene->blur_data,
				.blur_strength = 1.0f,
			};
			bool result = fx_render_pass_add_optimized_blur(fx_pass, &blur_options);
			if (result) {
				scene_blur->dirty = false;
			}
		}
		break;
	case BLACKSWAY_SCENE_NODE_BLUR:;
		struct blacksway_scene_blur *blur = blacksway_scene_blur_from_node(node);
		float blur_alpha = blur->alpha;
		float blur_corner_scale = 1.0f;
		if (blur->animation.active) {
			const struct blacksway_scene_animation *anim = &blur->animation;
			float opacity = isfinite(anim->opacity) ? anim->opacity : 1.0f;
			if (opacity <= 0.0f) {
				break;
			}
			if (opacity > 1.0f) {
				opacity = 1.0f;
			}
			blur_alpha *= opacity;
			double scale_x = isfinite(anim->scale_x) &&
				anim->scale_x > 0.0 ? anim->scale_x : 1.0;
			double scale_y = isfinite(anim->scale_y) &&
				anim->scale_y > 0.0 ? anim->scale_y : 1.0;
			double offset_x = isfinite(anim->offset_x) ?
				anim->offset_x : 0.0;
			double offset_y = isfinite(anim->offset_y) ?
				anim->offset_y : 0.0;
			int base_w = blur->width;
			int base_h = blur->height;
			int anim_w = (int)lround(base_w * scale_x);
			int anim_h = (int)lround(base_h * scale_y);
			if (anim_w < 1) {
				anim_w = 1;
			}
			if (anim_h < 1) {
				anim_h = 1;
			}
			int anim_x = x + (int)lround((base_w - anim_w) / 2.0 +
				offset_x);
			int anim_y = y + (int)lround((base_h - anim_h) / 2.0 +
				offset_y);
			dst_box = (struct wlr_box){
				.x = anim_x,
				.y = anim_y,
				.width = anim_w,
				.height = anim_h,
			};
			transform_output_box(&dst_box, data);
			blur_corner_scale = (float)((scale_x + scale_y) * 0.5);
		}

		struct wlr_texture *tex = NULL;
		struct blacksway_scene_buffer *mask = blacksway_scene_blur_get_transparency_mask_source(blur);

		enum wl_output_transform mask_transform = WL_OUTPUT_TRANSFORM_NORMAL;

		struct wlr_fbox mask_src_box = {0};
		if (mask != NULL) {
			tex = scene_buffer_get_texture(mask, data->output->output->renderer);
			mask_transform = wlr_output_transform_invert(mask->transform);
			mask_transform = wlr_output_transform_compose(mask_transform, data->transform);
			mask_src_box = mask->src_box;
		}

		struct blur_data blur_data = scene->blur_data;
		if (blur->noise >= 0) {
			blur_data.noise = blur->noise;
		}
		if (blur->saturation >= 0) {
			blur_data.saturation = blur->saturation;
		}

		struct fx_corner_radii blur_corners = blur->corners;
		fx_corner_radii_transform(node_transform, &blur_corners);

		struct fx_render_blur_pass_options blur_options = {
			.tex_options = {
				.base = (struct wlr_render_texture_options) {
					.texture = tex,
					.src_box = mask_src_box,
					.dst_box = dst_box,
					.transform = mask_transform,
					.clip = &render_region,
					.alpha = &blur_alpha,
					.filter_mode = WLR_SCALE_FILTER_BILINEAR,
					.blend_mode = WLR_RENDER_BLEND_MODE_PREMULTIPLIED,
				},
				.clip_box = &dst_box,
				.corners = fx_corner_radii_scale(blur_corners,
					data->scale * blur_corner_scale),
				.discard_transparent = false,
			},
			.use_optimized_blur = blur->should_only_blur_bottom_layer,
			.blur_data = &blur_data,
			.ignore_transparent = mask != NULL,
			.ignore_alpha_threshold = blur->ignore_alpha_threshold,
			.blur_strength = blur->strength,
		};
		fx_render_pass_add_blur_with_effects(fx_pass, &blur_options,
			scene_blur_has_own_effects(blur));
		break;
	}

	pixman_region32_fini(&opaque);
	pixman_region32_fini(&render_region);
}

static void scene_handle_linux_dmabuf_v1_destroy(struct wl_listener *listener,
		void *data) {
	struct blacksway_scene *scene =
		wl_container_of(listener, scene, linux_dmabuf_v1_destroy);
	wl_list_remove(&scene->linux_dmabuf_v1_destroy.link);
	wl_list_init(&scene->linux_dmabuf_v1_destroy.link);
	scene->linux_dmabuf_v1 = NULL;
}

void blacksway_scene_set_linux_dmabuf_v1(struct blacksway_scene *scene,
		struct wlr_linux_dmabuf_v1 *linux_dmabuf_v1) {
	assert(scene->linux_dmabuf_v1 == NULL);
	scene->linux_dmabuf_v1 = linux_dmabuf_v1;
	scene->linux_dmabuf_v1_destroy.notify = scene_handle_linux_dmabuf_v1_destroy;
	wl_signal_add(&linux_dmabuf_v1->events.destroy, &scene->linux_dmabuf_v1_destroy);
}

static void scene_handle_gamma_control_manager_v1_set_gamma(struct wl_listener *listener,
		void *data) {
	const struct wlr_gamma_control_manager_v1_set_gamma_event *event = data;
	struct blacksway_scene *scene =
		wl_container_of(listener, scene, gamma_control_manager_v1_set_gamma);
	struct blacksway_scene_output *output = blacksway_scene_get_scene_output(scene, event->output);
	if (!output) {
		// this scene might not own this output.
		return;
	}

	output->gamma_lut_changed = true;
	output->gamma_lut = event->control;
	wlr_color_transform_unref(output->gamma_lut_color_transform);
	output->gamma_lut_color_transform = wlr_gamma_control_v1_get_color_transform(event->control);
	wlr_output_schedule_frame(output->output);
}

static void scene_handle_gamma_control_manager_v1_destroy(struct wl_listener *listener,
		void *data) {
	struct blacksway_scene *scene =
		wl_container_of(listener, scene, gamma_control_manager_v1_destroy);
	wl_list_remove(&scene->gamma_control_manager_v1_destroy.link);
	wl_list_init(&scene->gamma_control_manager_v1_destroy.link);
	wl_list_remove(&scene->gamma_control_manager_v1_set_gamma.link);
	wl_list_init(&scene->gamma_control_manager_v1_set_gamma.link);
	scene->gamma_control_manager_v1 = NULL;

	struct blacksway_scene_output *output;
	wl_list_for_each(output, &scene->outputs, link) {
		output->gamma_lut_changed = false;
		output->gamma_lut = NULL;
		wlr_color_transform_unref(output->gamma_lut_color_transform);
		output->gamma_lut_color_transform = NULL;
	}
}

void blacksway_scene_set_gamma_control_manager_v1(struct blacksway_scene *scene,
	    struct wlr_gamma_control_manager_v1 *gamma_control) {
	assert(scene->gamma_control_manager_v1 == NULL);
	scene->gamma_control_manager_v1 = gamma_control;

	scene->gamma_control_manager_v1_destroy.notify =
		scene_handle_gamma_control_manager_v1_destroy;
	wl_signal_add(&gamma_control->events.destroy, &scene->gamma_control_manager_v1_destroy);
	scene->gamma_control_manager_v1_set_gamma.notify =
		scene_handle_gamma_control_manager_v1_set_gamma;
	wl_signal_add(&gamma_control->events.set_gamma, &scene->gamma_control_manager_v1_set_gamma);
}

static void scene_handle_color_manager_v1_destroy(struct wl_listener *listener, void *data) {
	struct blacksway_scene *scene = wl_container_of(listener, scene, color_manager_v1_destroy);
	wl_list_remove(&scene->color_manager_v1_destroy.link);
	wl_list_init(&scene->color_manager_v1_destroy.link);
	scene->color_manager_v1 = NULL;
}

void blacksway_scene_set_color_manager_v1(struct blacksway_scene *scene, struct wlr_color_manager_v1 *manager) {
	assert(scene->color_manager_v1 == NULL);
	scene->color_manager_v1 = manager;

	scene->color_manager_v1_destroy.notify = scene_handle_color_manager_v1_destroy;
	wl_signal_add(&manager->events.destroy, &scene->color_manager_v1_destroy);
}

static void scene_output_handle_destroy(struct wlr_addon *addon) {
	struct blacksway_scene_output *scene_output =
		wl_container_of(addon, scene_output, addon);
	blacksway_scene_output_destroy(scene_output);
}

static const struct wlr_addon_interface output_addon_impl = {
	.name = "blacksway_scene_output",
	.destroy = scene_output_handle_destroy,
};

static void scene_node_output_update(struct blacksway_scene_node *node,
		struct wl_list *outputs, struct blacksway_scene_output *ignore,
		struct blacksway_scene_output *force) {
	struct wl_list *children = scene_node_get_children(node);
	if (children) {
		struct blacksway_scene_node *child;
		wl_list_for_each(child, children, link) {
			scene_node_output_update(child, outputs, ignore, force);
		}
		return;
	}

	update_node_update_outputs(node, outputs, ignore, force);
}

static void scene_output_update_geometry(struct blacksway_scene_output *scene_output,
		bool force_update) {
	scene_output_damage_whole(scene_output);

	scene_node_output_update(&scene_output->scene->tree.node,
			&scene_output->scene->outputs, NULL, force_update ? scene_output : NULL);
}

static void scene_output_handle_commit(struct wl_listener *listener, void *data) {
	struct blacksway_scene_output *scene_output = wl_container_of(listener,
		scene_output, output_commit);
	struct wlr_output_event_commit *event = data;
	const struct wlr_output_state *state = event->state;

	// if the output has been committed with a certain damage, we know that region
	// will be acknowledged by the backend so we don't need to keep track of it
	// anymore
	if (state->committed & WLR_OUTPUT_STATE_BUFFER) {
		if (state->committed & WLR_OUTPUT_STATE_DAMAGE) {
			pixman_region32_subtract(&scene_output->pending_commit_damage,
				&scene_output->pending_commit_damage, &state->damage);
		} else {
			pixman_region32_fini(&scene_output->pending_commit_damage);
			pixman_region32_init(&scene_output->pending_commit_damage);
		}
	}

	bool force_update = state->committed & (
		WLR_OUTPUT_STATE_TRANSFORM |
		WLR_OUTPUT_STATE_SCALE |
		WLR_OUTPUT_STATE_SUBPIXEL);

	if (force_update || state->committed & (WLR_OUTPUT_STATE_MODE |
			WLR_OUTPUT_STATE_ENABLED)) {
		scene_output_update_geometry(scene_output, force_update);
	}

	if (scene_output->scene->debug_damage_option == BLACKSWAY_SCENE_DEBUG_DAMAGE_HIGHLIGHT &&
			!wl_list_empty(&scene_output->damage_highlight_regions)) {
		wlr_output_schedule_frame(scene_output->output);
	}

	TRACY_WHEN_CONNECTED({
		// Queue a new frame as soon as possible when profiling
		wlr_output_schedule_frame(scene_output->output);
	})

	// Next time the output is enabled, try to re-apply the gamma LUT
	if (scene_output->scene->gamma_control_manager_v1 &&
			(state->committed & WLR_OUTPUT_STATE_ENABLED) &&
			!scene_output->output->enabled) {
		scene_output->gamma_lut_changed = true;
	}
}

static void scene_output_handle_damage(struct wl_listener *listener, void *data) {
	struct blacksway_scene_output *scene_output = wl_container_of(listener,
		scene_output, output_damage);
	struct wlr_output *output = scene_output->output;
	struct wlr_output_event_damage *event = data;

	int width, height;
	wlr_output_transformed_resolution(output, &width, &height);

	pixman_region32_t damage;
	pixman_region32_init(&damage);
	pixman_region32_copy(&damage, event->damage);
	wlr_region_transform(&damage, &damage,
		wlr_output_transform_invert(output->transform), width, height);
	scene_output_damage(scene_output, &damage);
	pixman_region32_fini(&damage);
}

static void scene_output_handle_needs_frame(struct wl_listener *listener, void *data) {
	struct blacksway_scene_output *scene_output = wl_container_of(listener,
		scene_output, output_needs_frame);
	wlr_output_schedule_frame(scene_output->output);
}

struct blacksway_scene_output *blacksway_scene_output_create(struct blacksway_scene *scene,
		struct wlr_output *output) {
	struct blacksway_scene_output *scene_output = calloc(1, sizeof(*scene_output));
	if (scene_output == NULL) {
		return NULL;
	}

	scene_output->output = output;
	scene_output->scene = scene;
	wlr_addon_init(&scene_output->addon, &output->addons, scene, &output_addon_impl);

	wlr_damage_ring_init(&scene_output->damage_ring);
	pixman_region32_init(&scene_output->pending_commit_damage);
	wl_list_init(&scene_output->damage_highlight_regions);

	int prev_output_index = -1;
	struct wl_list *prev_output_link = &scene->outputs;

	struct blacksway_scene_output *current_output;
	wl_list_for_each(current_output, &scene->outputs, link) {
		if (prev_output_index + 1 != current_output->index) {
			break;
		}

		prev_output_index = current_output->index;
		prev_output_link = &current_output->link;
	}

	int drm_fd = wlr_backend_get_drm_fd(output->backend);
	if (drm_fd >= 0 && output->backend->features.timeline &&
			output->renderer != NULL && output->renderer->features.timeline) {
		scene_output->in_timeline = wlr_drm_syncobj_timeline_create(drm_fd);
		scene_output->out_timeline = wlr_drm_syncobj_timeline_create(drm_fd);
		if (scene_output->in_timeline == NULL || scene_output->out_timeline == NULL) {
			wlr_drm_syncobj_timeline_unref(scene_output->in_timeline);
			wlr_drm_syncobj_timeline_unref(scene_output->out_timeline);
			return NULL;
		}
	}

	scene_output->index = prev_output_index + 1;
	assert(scene_output->index < 64);
	wl_list_insert(prev_output_link, &scene_output->link);

	wl_signal_init(&scene_output->events.destroy);

	scene_output->output_commit.notify = scene_output_handle_commit;
	wl_signal_add(&output->events.commit, &scene_output->output_commit);

	scene_output->output_damage.notify = scene_output_handle_damage;
	wl_signal_add(&output->events.damage, &scene_output->output_damage);

	scene_output->output_needs_frame.notify = scene_output_handle_needs_frame;
	wl_signal_add(&output->events.needs_frame, &scene_output->output_needs_frame);

	scene_output_update_geometry(scene_output, false);

	return scene_output;
}

static void highlight_region_destroy(struct highlight_region *damage) {
	wl_list_remove(&damage->link);
	pixman_region32_fini(&damage->region);
	free(damage);
}

void blacksway_scene_output_destroy(struct blacksway_scene_output *scene_output) {
	if (scene_output == NULL) {
		return;
	}

	wl_signal_emit_mutable(&scene_output->events.destroy, NULL);

	scene_node_output_update(&scene_output->scene->tree.node,
		&scene_output->scene->outputs, scene_output, NULL);

	assert(wl_list_empty(&scene_output->events.destroy.listener_list));

	struct highlight_region *damage, *tmp_damage;
	wl_list_for_each_safe(damage, tmp_damage, &scene_output->damage_highlight_regions, link) {
		highlight_region_destroy(damage);
	}

	wlr_addon_finish(&scene_output->addon);
	wlr_damage_ring_finish(&scene_output->damage_ring);
	pixman_region32_fini(&scene_output->pending_commit_damage);
	wl_list_remove(&scene_output->link);
	wl_list_remove(&scene_output->output_commit.link);
	wl_list_remove(&scene_output->output_damage.link);
	wl_list_remove(&scene_output->output_needs_frame.link);
	if (scene_output->in_timeline != NULL) {
		wlr_drm_syncobj_timeline_signal(scene_output->in_timeline, UINT64_MAX);
		wlr_drm_syncobj_timeline_unref(scene_output->in_timeline);
	}
	if (scene_output->out_timeline != NULL) {
		wlr_drm_syncobj_timeline_signal(scene_output->out_timeline, UINT64_MAX);
		wlr_drm_syncobj_timeline_unref(scene_output->out_timeline);
	}
	wlr_color_transform_unref(scene_output->gamma_lut_color_transform);
	wlr_color_transform_unref(scene_output->prev_gamma_lut_color_transform);
	wlr_color_transform_unref(scene_output->prev_supplied_color_transform);
	wlr_color_transform_unref(scene_output->combined_color_transform);
	wl_array_release(&scene_output->render_list);
	free(scene_output);
}

struct blacksway_scene_output *blacksway_scene_get_scene_output(struct blacksway_scene *scene,
		struct wlr_output *output) {
	struct wlr_addon *addon =
		wlr_addon_find(&output->addons, scene, &output_addon_impl);
	if (addon == NULL) {
		return NULL;
	}
	struct blacksway_scene_output *scene_output =
		wl_container_of(addon, scene_output, addon);
	return scene_output;
}

void blacksway_scene_output_set_position(struct blacksway_scene_output *scene_output,
		int lx, int ly) {
	if (scene_output->x == lx && scene_output->y == ly) {
		return;
	}

	scene_output->x = lx;
	scene_output->y = ly;

	scene_output_update_geometry(scene_output, false);
}

static bool scene_node_invisible(struct blacksway_scene_node *node) {
	if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
		return true;
	} else if (node->type == BLACKSWAY_SCENE_NODE_RECT) {
		struct blacksway_scene_rect *rect = blacksway_scene_rect_from_node(node);
		// TODO: Check if clipped region covers whole rect?
		return blacksway_scene_rect_fill_is_invisible(&rect->fill);
	} else if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *buffer = blacksway_scene_buffer_from_node(node);

		return buffer->buffer == NULL && buffer->texture == NULL;
	} else if (node->type == BLACKSWAY_SCENE_NODE_SHADOW) {
		struct blacksway_scene_shadow *shadow = blacksway_scene_shadow_from_node(node);

		return shadow->color[3] == 0.f;
	} else if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		return !scene_effect_is_active(effect);
	}

	return false;
}

struct render_list_constructor_data {
	struct wlr_box box;
	struct wl_array *render_list;
	bool calculate_visibility;
	bool highlight_transparent_region;
	bool fractional_scale;
	bool has_blur;
};

static bool scene_buffer_is_black_opaque(struct blacksway_scene_buffer *scene_buffer) {
	return scene_buffer->is_single_pixel_buffer &&
		scene_buffer->single_pixel_buffer_color[0] == 0 &&
		scene_buffer->single_pixel_buffer_color[1] == 0 &&
		scene_buffer->single_pixel_buffer_color[2] == 0 &&
		scene_buffer->single_pixel_buffer_color[3] == UINT32_MAX &&
		scene_buffer->opacity == 1.0 &&
		fx_corner_radii_is_empty(&scene_buffer->corners);
}

static bool scene_rect_is_black_opaque(struct blacksway_scene_rect *scene_rect) {
	return blacksway_scene_rect_fill_is_opaque(&scene_rect->fill) &&
		blacksway_scene_rect_fill_is_black(&scene_rect->fill) &&
		fx_corner_radii_is_empty(&scene_rect->corners) &&
		fx_corner_radii_is_empty(&scene_rect->clipped_region.corners) &&
		wlr_box_empty(&scene_rect->clipped_region.area);
}

static bool construct_render_list_iterator(struct blacksway_scene_node *node,
		int lx, int ly, void *_data) {
	struct render_list_constructor_data *data = _data;

	if (node->skip_render) {
		return false;
	}

	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		if (!scene_effect_is_active(effect) ||
				effect->bounds.width <= 0 || effect->bounds.height <= 0) {
			return false;
		}
		struct render_list_entry *entry =
			wl_array_add(data->render_list, sizeof(*entry));
		if (entry) {
			*entry = (struct render_list_entry){
				.node = node,
				.x = lx,
				.y = ly,
				.highlight_transparent_region =
					data->highlight_transparent_region,
			};
		}
		return false;
	}

	if (scene_node_invisible(node)) {
		return false;
	}

	// While rendering, the background should always be black. If we see a
	// black rect, we can ignore rendering everything under the rect, and
	// unless fractional scale is used even the rect itself (to avoid running
	// into issues regarding damage region expansion).
	if (node->type == BLACKSWAY_SCENE_NODE_RECT && data->calculate_visibility &&
			(!data->fractional_scale || data->render_list->size == 0)) {
		struct blacksway_scene_rect *rect = blacksway_scene_rect_from_node(node);

		if (scene_rect_is_black_opaque(rect)) {
			return false;
		}
	}

	// Apply the same special-case to black opaque single-pixel buffers
	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER && data->calculate_visibility &&
			(!data->fractional_scale || data->render_list->size == 0)) {
		struct blacksway_scene_buffer *scene_buffer = blacksway_scene_buffer_from_node(node);

		if (scene_buffer_is_black_opaque(scene_buffer)) {
			return false;
		}
	}

	const pixman_box32_t *extents =
		pixman_region32_extents(&node->visible);
	int64_t box_x2 = (int64_t)data->box.x + data->box.width;
	int64_t box_y2 = (int64_t)data->box.y + data->box.height;
	if (extents->x1 >= extents->x2 || extents->y1 >= extents->y2 ||
			extents->x2 <= data->box.x || extents->x1 >= box_x2 ||
			extents->y2 <= data->box.y || extents->y1 >= box_y2) {
		return false;
	}
	// Most node visible regions are a single rectangle; only pay for a full
	// region intersection when their bounding box can hide an empty overlap.
	if (pixman_region32_n_rects(&node->visible) > 1) {
		pixman_region32_t intersection;
		pixman_region32_init(&intersection);
		pixman_region32_intersect_rect(&intersection, &node->visible,
				data->box.x, data->box.y,
				data->box.width, data->box.height);
		if (pixman_region32_empty(&intersection)) {
			pixman_region32_fini(&intersection);
			return false;
		}
		pixman_region32_fini(&intersection);
	}

	if (node->type == BLACKSWAY_SCENE_NODE_BLUR ||
			node->type == BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR) {
		data->has_blur = true;
	}

	struct render_list_entry *entry = wl_array_add(data->render_list, sizeof(*entry));
	if (!entry) {
		return false;
	}

	*entry = (struct render_list_entry){
		.node = node,
		.x = lx,
		.y = ly,
		.highlight_transparent_region = data->highlight_transparent_region,
	};

	return false;
}

static bool _scene_render_list_nodes_in_box(struct blacksway_scene_node *node,
		struct wlr_box *box,
		bool (*iterator)(struct blacksway_scene_node *node, int lx, int ly,
			void *data), void *user_data, int lx, int ly) {
	if (!node->enabled || node->skip_render) {
		return false;
	}
	if (node->type == BLACKSWAY_SCENE_NODE_EFFECT) {
		struct blacksway_scene_effect *effect =
			blacksway_scene_effect_from_node(node);
		if (scene_effect_is_active(effect)) {
			if (effect->bounds.width <= 0 || effect->bounds.height <= 0) {
				return false;
			}
			struct wlr_box effect_box = {
				.x = lx + effect->bounds.x,
				.y = ly + effect->bounds.y,
				.width = effect->bounds.width,
				.height = effect->bounds.height,
			};
			struct wlr_box intersection;
			if (wlr_box_intersection(&intersection, &effect_box, box)) {
				return iterator(node, lx, ly, user_data);
			}
			return false;
		}
		struct blacksway_scene_node *child;
		wl_list_for_each_reverse(child, &effect->tree.children, link) {
			if (_scene_render_list_nodes_in_box(child, box, iterator,
					user_data, lx + child->x, ly + child->y)) {
				return true;
			}
		}
		return false;
	}
	if (node->type == BLACKSWAY_SCENE_NODE_TREE) {
		struct blacksway_scene_tree *tree =
			blacksway_scene_tree_from_node(node);
		struct blacksway_scene_node *child;
		wl_list_for_each_reverse(child, &tree->children, link) {
			if (_scene_render_list_nodes_in_box(child, box, iterator,
					user_data, lx + child->x, ly + child->y)) {
				return true;
			}
		}
		return false;
	}
	struct wlr_box node_box = { .x = lx, .y = ly };
	scene_node_get_size(node, &node_box.width, &node_box.height);
	struct wlr_box intersection;
	if (wlr_box_intersection(&intersection, &node_box, box) &&
			iterator(node, lx, ly, user_data)) {
		return true;
	}
	return false;
}

static bool scene_render_list_nodes_in_box(struct blacksway_scene_node *node,
		struct wlr_box *box,
		bool (*iterator)(struct blacksway_scene_node *node, int lx, int ly,
			void *data), void *user_data) {
	int x, y;
	blacksway_scene_node_coords(node, &x, &y);
	return _scene_render_list_nodes_in_box(node, box, iterator, user_data,
		x, y);
}

static void scene_buffer_send_dmabuf_feedback(const struct blacksway_scene *scene,
		struct blacksway_scene_buffer *scene_buffer,
		const struct wlr_linux_dmabuf_feedback_v1_init_options *options) {
	if (!scene->linux_dmabuf_v1) {
		return;
	}

	struct blacksway_scene_surface *surface = blacksway_scene_surface_try_from_buffer(scene_buffer);
	if (!surface) {
		return;
	}

	// compare to the previous options so that we don't send
	// duplicate feedback events.
	if (memcmp(options, &scene_buffer->prev_feedback_options, sizeof(*options)) == 0) {
		return;
	}

	scene_buffer->prev_feedback_options = *options;

	struct wlr_linux_dmabuf_feedback_v1 feedback = {0};
	if (!wlr_linux_dmabuf_feedback_v1_init_with_options(&feedback, options)) {
		return;
	}

	enum wl_output_transform preferred_buffer_transform = WL_OUTPUT_TRANSFORM_NORMAL;
	if (options->scanout_primary_output != NULL) {
		preferred_buffer_transform = options->scanout_primary_output->transform;
	}

	// TODO: also send wl_surface.preferred_buffer_transform when running with
	// pure software rendering
	wlr_surface_set_preferred_buffer_transform(surface->surface, preferred_buffer_transform);
	wlr_linux_dmabuf_v1_set_surface_feedback(scene->linux_dmabuf_v1,
		surface->surface, &feedback);

	wlr_linux_dmabuf_feedback_v1_finish(&feedback);
}

static bool color_management_is_scanout_allowed(const struct wlr_output_image_description *img_desc,
		const struct blacksway_scene_buffer *buffer) {
	// Disallow scanout if the output has colorimetry information but buffer
	// doesn't; allow it only if the output also lacks it.
	if (buffer->transfer_function == 0 && buffer->primaries == 0) {
		return img_desc == NULL;
	}

	// If the output has colorimetry information, the buffer must match it for
	// direct scanout to be allowed.
	if (img_desc != NULL) {
		return img_desc->transfer_function == buffer->transfer_function &&
				img_desc->primaries == buffer->primaries;
	}
	// If the output doesn't have colorimetry image description set, we can only
	// scan out buffers with default colorimetry (gamma2.2 transfer and sRGB
	// primaries) used in wlroots.
	return buffer->transfer_function == WLR_COLOR_TRANSFER_FUNCTION_GAMMA22 &&
			buffer->primaries == WLR_COLOR_NAMED_PRIMARIES_SRGB;
}

enum scene_direct_scanout_result {
	// This scene node is not a candidate for scanout
	SCANOUT_INELIGIBLE,

	// This scene node is a candidate for scanout, but is currently
	// incompatible due to e.g. buffer mismatch, and if possible we'd like to
	// resolve this incompatibility.
	SCANOUT_CANDIDATE,

	// Scanout is successful.
	SCANOUT_SUCCESS,
};

static enum scene_direct_scanout_result scene_entry_try_direct_scanout(
		struct render_list_entry *entry, struct wlr_output_state *state,
		const struct render_data *data) {
	struct blacksway_scene_output *scene_output = data->output;
	struct blacksway_scene_node *node = entry->node;

	if (!scene_output->scene->direct_scanout) {
		return SCANOUT_INELIGIBLE;
	}

	if (node->type != BLACKSWAY_SCENE_NODE_BUFFER) {
		return SCANOUT_INELIGIBLE;
	}

	if (state->committed & (WLR_OUTPUT_STATE_MODE |
			WLR_OUTPUT_STATE_ENABLED |
			WLR_OUTPUT_STATE_RENDER_FORMAT)) {
		// Legacy DRM will explode if we try to modeset with a direct scanout buffer
		return SCANOUT_INELIGIBLE;
	}

	if (!wlr_output_is_direct_scanout_allowed(scene_output->output)) {
		return SCANOUT_INELIGIBLE;
	}

	struct blacksway_scene_buffer *buffer = blacksway_scene_buffer_from_node(node);
	if (buffer->buffer == NULL) {
		return SCANOUT_INELIGIBLE;
	}

	// The native size of the buffer after any transform is applied
	int default_width = buffer->buffer->width;
	int default_height = buffer->buffer->height;
	wlr_output_transform_coords(buffer->transform, &default_width, &default_height);
	struct wlr_fbox default_box = {
		.width = default_width,
		.height = default_height,
	};

	if (buffer->transform != data->transform) {
		return SCANOUT_INELIGIBLE;
	}

	const struct wlr_output_image_description *img_desc = output_pending_image_description(scene_output->output, state);
	if (!color_management_is_scanout_allowed(img_desc, buffer)) {
		return SCANOUT_INELIGIBLE;
	}

	bool is_color_repr_none = buffer->color_encoding == WLR_COLOR_ENCODING_NONE &&
			buffer->color_range == WLR_COLOR_RANGE_NONE;
	bool is_color_repr_identity_full = buffer->color_encoding == WLR_COLOR_ENCODING_IDENTITY &&
			buffer->color_range == WLR_COLOR_RANGE_FULL;

	if (!(is_color_repr_none || is_color_repr_identity_full)) {
		return SCANOUT_INELIGIBLE;
	}

	// We want to ensure optimal buffer selection, but as direct-scanout can be enabled and disabled
	// on a frame-by-frame basis, we wait for a few frames to send the new format recommendations.
	// Maybe we should only send feedback in this case if tests fail.
	if (scene_output->dmabuf_feedback_debounce >= DMABUF_FEEDBACK_DEBOUNCE_FRAMES
			&& buffer->primary_output == scene_output) {
		struct wlr_linux_dmabuf_feedback_v1_init_options options = {
			.main_renderer = scene_output->output->renderer,
			.scanout_primary_output = scene_output->output,
		};

		scene_buffer_send_dmabuf_feedback(scene_output->scene, buffer, &options);
	}

	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	if (!wlr_output_state_copy(&pending, state)) {
		return SCANOUT_CANDIDATE;
	}

	if (!wlr_fbox_empty(&buffer->src_box) &&
			!wlr_fbox_equal(&buffer->src_box, &default_box)) {
		pending.buffer_src_box = buffer->src_box;
	}

	// Translate the position from scene coordinates to output coordinates
	pending.buffer_dst_box.x = entry->x - scene_output->x;
	pending.buffer_dst_box.y = entry->y - scene_output->y;

	scene_node_get_size(node, &pending.buffer_dst_box.width, &pending.buffer_dst_box.height);
	transform_output_box(&pending.buffer_dst_box, data);

	struct wlr_buffer *wlr_buffer = buffer->buffer;
	struct wlr_client_buffer *client_buffer = wlr_client_buffer_get(wlr_buffer);
	if (client_buffer != NULL && client_buffer->source != NULL && client_buffer->source->n_locks > 0) {
		wlr_buffer = client_buffer->source;
	}

	wlr_output_state_set_buffer(&pending, wlr_buffer);
	if (buffer->wait_timeline != NULL) {
		wlr_output_state_set_wait_timeline(&pending, buffer->wait_timeline, buffer->wait_point);
	}

	if (scene_output->out_timeline) {
		scene_output->out_point++;
		wlr_output_state_set_signal_timeline(&pending, scene_output->out_timeline, scene_output->out_point);
	}

	if (!wlr_output_test_state(scene_output->output, &pending)) {
		wlr_output_state_finish(&pending);
		return SCANOUT_CANDIDATE;
	}

	wlr_output_state_copy(state, &pending);
	wlr_output_state_finish(&pending);

	struct blacksway_scene_output_sample_event sample_event = {
		.output = scene_output,
		.direct_scanout = true,
		.release_timeline = data->output->out_timeline,
		.release_point = data->output->out_point,
	};
	wl_signal_emit_mutable(&buffer->events.output_sample, &sample_event);
	return SCANOUT_SUCCESS;
}

bool blacksway_scene_output_needs_frame(struct blacksway_scene_output *scene_output) {
	return scene_output->output->needs_frame ||
		!pixman_region32_empty(&scene_output->pending_commit_damage) ||
		scene_output->gamma_lut_changed;
}

static bool should_blur_node_extend_damage(struct blacksway_scene_node *node,
		struct fx_gles_render_pass *fx_pass, struct blur_data *blur_data) {
	switch (node->type) {
	case BLACKSWAY_SCENE_NODE_BLUR:;
		struct blacksway_scene_blur *blur_node = blacksway_scene_blur_from_node(node);
		// No artifact prevention needed when the whole blur is already
		// rendered
		if (blur_node->should_only_blur_bottom_layer && blur_node->strength == 1.0 &&
				!scene_blur_has_own_effects(blur_node)) {
			fx_pass->has_blur = true;
			return false;
		}
		// Apply the blur strength to avoid rendering more blur than
		// what's needed
		if (blur_node->strength < 1.0f) {
			*blur_data = blur_data_apply_strength(blur_data, blur_node->strength);
		}
		break;
	case BLACKSWAY_SCENE_NODE_OPTIMIZED_BLUR:;
		struct blacksway_scene_optimized_blur *optimized_node =
			blacksway_scene_optimized_blur_from_node(node);
		if (!optimized_node->dirty) {
			return false;
		}
		break;
	default:
		return false;
	}

	return is_scene_blur_enabled(blur_data);
}

static bool apply_blur_region(struct blacksway_scene_node *node, struct blur_data *blur_data,
		struct render_data *render_data, struct wlr_output_state *output_state,
		const pixman_region32_t *original_damage, pixman_region32_t *blur_padding_region) {
	bool should_compensate_blur = false;
	const int sample_size = blur_data_calc_size(blur_data);

	pixman_region32_t node_visible_region;
	pixman_region32_init(&node_visible_region);
	pixman_region32_copy(&node_visible_region, &node->visible);
	pixman_region32_translate(&node_visible_region, -render_data->output->x, -render_data->output->y);
	logical_to_buffer_coords(&node_visible_region, render_data, false);

	pixman_region32_t expanded_damage;
	pixman_region32_init(&expanded_damage);
	wlr_region_expand(&expanded_damage, original_damage, sample_size);

	pixman_region32_t intersection;
	pixman_region32_init(&intersection);
	if (pixman_region32_intersect(&intersection, &expanded_damage, &node_visible_region)) {
		struct wlr_output *output = render_data->output->output;
		pixman_region32_intersect_rect(&intersection, &intersection,
			0, 0, output->width, output->height);
	}

	if (!pixman_region32_empty(&intersection)) {
		should_compensate_blur = true;

		// Expand the render damage to re-render surrounding blur nodes
		pixman_region32_union(&render_data->damage, &render_data->damage, &intersection);
		// Also make sure that the backend also knows about the new
		// damage. Very important
		output_state->committed |= WLR_OUTPUT_STATE_DAMAGE;
		pixman_region32_union(&output_state->damage, &output_state->damage, &intersection);

		// Expand it once more to get the blur padding region
		// which is key for artifact removal :)
		wlr_region_expand(&intersection, &intersection, sample_size);
		// Don't re-add already added rectangles
		pixman_region32_subtract(&intersection, &intersection, blur_padding_region);
		pixman_region32_union(blur_padding_region, blur_padding_region, &intersection);
	}

	pixman_region32_fini(&intersection);
	pixman_region32_fini(&expanded_damage);
	pixman_region32_fini(&node_visible_region);
	return should_compensate_blur;
}

bool blacksway_scene_output_commit(struct blacksway_scene_output *scene_output,
		const struct blacksway_scene_output_state_options *options) {
	if (!blacksway_scene_output_needs_frame(scene_output)) {
		return true;
	}

	bool ok = false;
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	if (!blacksway_scene_output_build_state(scene_output, &state, options)) {
		goto out;
	}

	ok = wlr_output_commit_state(scene_output->output, &state);
	if (!ok) {
		goto out;
	}

out:
	wlr_output_state_finish(&state);
	return ok;
}

static void scene_output_state_attempt_gamma(struct blacksway_scene_output *scene_output,
		struct wlr_output_state *state) {
	if (!scene_output->gamma_lut_changed) {
		return;
	}

	struct wlr_output_state gamma_pending = {0};
	if (!wlr_output_state_copy(&gamma_pending, state)) {
		return;
	}

	wlr_output_state_set_color_transform(&gamma_pending, scene_output->gamma_lut_color_transform);
	scene_output->gamma_lut_changed = false;

	if (!wlr_output_test_state(scene_output->output, &gamma_pending)) {
		wlr_gamma_control_v1_send_failed_and_destroy(scene_output->gamma_lut);

		scene_output->gamma_lut = NULL;
		wlr_color_transform_unref(scene_output->gamma_lut_color_transform);
		scene_output->gamma_lut_color_transform = NULL;
		wlr_output_state_finish(&gamma_pending);
		return;
	}

	wlr_output_state_copy(state, &gamma_pending);
	wlr_output_state_finish(&gamma_pending);
}

static bool scene_output_combine_color_transforms(
		struct blacksway_scene_output *scene_output, struct wlr_color_transform *supplied,
		const struct wlr_output_image_description *img_desc, bool render_gamma_lut) {
	bool result = false;
	struct wlr_color_transform *color_matrix = NULL;
	struct wlr_color_transform *inv_eotf = NULL;
	struct wlr_color_transform *user_gamma = NULL;

	if (img_desc != NULL) {
		assert(supplied == NULL);
		struct wlr_color_primaries primaries_srgb;
		wlr_color_primaries_from_named(&primaries_srgb, WLR_COLOR_NAMED_PRIMARIES_SRGB);
		struct wlr_color_primaries primaries;
		wlr_color_primaries_from_named(&primaries, img_desc->primaries);
		float matrix[9];
		wlr_color_primaries_transform_absolute_colorimetric(&primaries_srgb, &primaries, matrix);

		struct wlr_color_luminances srgb_lum, dst_lum;
		wlr_color_transfer_function_get_default_luminance(
			WLR_COLOR_TRANSFER_FUNCTION_SRGB, &srgb_lum);
		wlr_color_transfer_function_get_default_luminance(img_desc->transfer_function, &dst_lum);
		float luminance_multiplier = get_luminance_multiplier(&srgb_lum, &dst_lum);
		for (int i = 0; i < 9; ++i) {
			matrix[i] *= luminance_multiplier;
		}

		color_matrix = wlr_color_transform_init_matrix(matrix);
		inv_eotf = wlr_color_transform_init_linear_to_inverse_eotf(img_desc->transfer_function);
		if (color_matrix == NULL || inv_eotf == NULL) {
			goto cleanup_transforms;
		}
	} else if (supplied != NULL) {
		inv_eotf = wlr_color_transform_ref(supplied);
	} else {
		inv_eotf = wlr_color_transform_init_linear_to_inverse_eotf(
			WLR_COLOR_TRANSFER_FUNCTION_GAMMA22);
		if (inv_eotf == NULL) {
			goto cleanup_transforms;
		}
	}

	struct wlr_color_transform *gamma_lut = scene_output->gamma_lut_color_transform;
	if (gamma_lut != NULL && render_gamma_lut) {
		user_gamma = wlr_color_transform_ref(gamma_lut);
	}

	struct wlr_color_transform *combined;
	struct wlr_color_transform *transforms[] = {
		color_matrix,
		inv_eotf,
		user_gamma,
	};
	const size_t transforms_len = sizeof(transforms) / sizeof(transforms[0]);
	if (!color_transform_compose(&combined, transforms, transforms_len)) {
		goto cleanup_transforms;
	}

	wlr_color_transform_unref(scene_output->prev_gamma_lut_color_transform);
	scene_output->prev_gamma_lut_color_transform = gamma_lut ? wlr_color_transform_ref(gamma_lut) : NULL;
	wlr_color_transform_unref(scene_output->prev_supplied_color_transform);
	scene_output->prev_supplied_color_transform = supplied ? wlr_color_transform_ref(supplied) : NULL;
	wlr_color_transform_unref(scene_output->combined_color_transform);
	scene_output->combined_color_transform = combined;

	result = true;

cleanup_transforms:
	wlr_color_transform_unref(color_matrix);
	wlr_color_transform_unref(inv_eotf);
	wlr_color_transform_unref(user_gamma);
	return result;
}

bool blacksway_scene_output_build_state(struct blacksway_scene_output *scene_output,
		struct wlr_output_state *state, const struct blacksway_scene_output_state_options *options) {
	struct blacksway_scene_output_state_options default_options = {0};
	if (!options) {
		options = &default_options;
	}
	struct blacksway_scene_timer *timer = options->timer;
	struct timespec start_time;
	if (timer) {
		clock_gettime(CLOCK_MONOTONIC, &start_time);
		blacksway_scene_timer_finish(timer);
		*timer = (struct blacksway_scene_timer){0};
	}

	if ((state->committed & WLR_OUTPUT_STATE_ENABLED) && !state->enabled) {
		// if the state is being disabled, do nothing.
		return true;
	}

	struct wlr_output *output = scene_output->output;
	enum blacksway_scene_debug_damage_option debug_damage =
		scene_output->scene->debug_damage_option;

	bool render_gamma_lut = false;
	if (wlr_output_get_gamma_size(output) == 0 && output->renderer->features.output_color_transform) {
		if (scene_output->gamma_lut_color_transform != scene_output->prev_gamma_lut_color_transform) {
			scene_output_damage_whole(scene_output);
		}
		if (scene_output->gamma_lut_color_transform != NULL) {
			render_gamma_lut = true;
		}
	}

	struct render_data render_data = {
		.transform = output->transform,
		.scale = output->scale,
		.logical = { .x = scene_output->x, .y = scene_output->y },
		.output = scene_output,
	};

	int resolution_width, resolution_height;
	output_pending_resolution(output, state,
		&resolution_width, &resolution_height);

	if (state->committed & WLR_OUTPUT_STATE_TRANSFORM) {
		if (render_data.transform != state->transform) {
			scene_output_damage_whole(scene_output);
		}

		render_data.transform = state->transform;
	}

	if (state->committed & WLR_OUTPUT_STATE_SCALE) {
		if (render_data.scale != state->scale) {
			scene_output_damage_whole(scene_output);
		}

		render_data.scale = state->scale;
	}

	render_data.trans_width = resolution_width;
	render_data.trans_height = resolution_height;
	wlr_output_transform_coords(render_data.transform,
		&render_data.trans_width, &render_data.trans_height);

	render_data.logical.width = render_data.trans_width / render_data.scale;
	render_data.logical.height = render_data.trans_height / render_data.scale;

	struct render_list_constructor_data list_con = {
		.box = render_data.logical,
		.render_list = &scene_output->render_list,
		.calculate_visibility = scene_output->scene->calculate_visibility,
		.highlight_transparent_region = scene_output->scene->highlight_transparent_region,
		.fractional_scale = floor(render_data.scale) != render_data.scale,
		.has_blur = false,
	};

	bool perf_stats = scene_perf_stats_enabled();
	struct timespec perf_list_start = {0};
	if (perf_stats) {
		clock_gettime(CLOCK_MONOTONIC, &perf_list_start);
	}
	list_con.render_list->size = 0;
	scene_render_list_nodes_in_box(&scene_output->scene->tree.node,
		&list_con.box, construct_render_list_iterator, &list_con);
	array_realloc(list_con.render_list, list_con.render_list->size);

	struct render_list_entry *list_data = list_con.render_list->data;
	int list_len = list_con.render_list->size / sizeof(*list_data);
	bool has_blur = list_con.has_blur;
	uint64_t perf_list_ns = 0;
	uint64_t perf_blur_nodes = 0;
	if (perf_stats) {
		struct timespec perf_list_end, perf_list_duration;
		clock_gettime(CLOCK_MONOTONIC, &perf_list_end);
		timespec_sub(&perf_list_duration, &perf_list_end, &perf_list_start);
		perf_list_ns = (uint64_t)timespec_to_nsec(&perf_list_duration);
		for (int i = 0; i < list_len; i++) {
			if (list_data[i].node->type == BLACKSWAY_SCENE_NODE_BLUR) {
				perf_blur_nodes++;
			}
		}
	}

	if (debug_damage == BLACKSWAY_SCENE_DEBUG_DAMAGE_RERENDER) {
		scene_output_damage_whole(scene_output);
	}

	struct timespec now;
	if (debug_damage == BLACKSWAY_SCENE_DEBUG_DAMAGE_HIGHLIGHT) {
		struct wl_list *regions = &scene_output->damage_highlight_regions;
		clock_gettime(CLOCK_MONOTONIC, &now);

		// add the current frame's damage if there is damage
		if (!pixman_region32_empty(&scene_output->damage_ring.current)) {
			struct highlight_region *current_damage = calloc(1, sizeof(*current_damage));
			if (current_damage) {
				pixman_region32_init(&current_damage->region);
				pixman_region32_copy(&current_damage->region,
					&scene_output->damage_ring.current);
				current_damage->when = now;
				wl_list_insert(regions, &current_damage->link);
			}
		}

		pixman_region32_t acc_damage;
		pixman_region32_init(&acc_damage);
		struct highlight_region *damage, *tmp_damage;
		wl_list_for_each_safe(damage, tmp_damage, regions, link) {
			// remove overlapping damage regions
			pixman_region32_subtract(&damage->region, &damage->region, &acc_damage);
			pixman_region32_union(&acc_damage, &acc_damage, &damage->region);

			// if this damage is too old or has nothing in it, get rid of it
			struct timespec time_diff;
			timespec_sub(&time_diff, &now, &damage->when);
			if (timespec_to_msec(&time_diff) >= HIGHLIGHT_DAMAGE_FADEOUT_TIME ||
					pixman_region32_empty(&damage->region)) {
				highlight_region_destroy(damage);
			}
		}

		scene_output_damage(scene_output, &acc_damage);
		pixman_region32_fini(&acc_damage);
	}

	wlr_output_state_set_damage(state, &scene_output->pending_commit_damage);

	// We only want to try direct scanout if:
	// - There is only one entry in the render list
	// - There are no color transforms that need to be applied
	// - Damage highlight debugging is not enabled
	enum scene_direct_scanout_result scanout_result = SCANOUT_INELIGIBLE;
	if (options->color_transform == NULL && !render_gamma_lut && list_len == 1
			&& debug_damage != BLACKSWAY_SCENE_DEBUG_DAMAGE_HIGHLIGHT) {
		scanout_result = scene_entry_try_direct_scanout(&list_data[0], state, &render_data);
	}

	if (scanout_result == SCANOUT_INELIGIBLE) {
		if (scene_output->dmabuf_feedback_debounce > 0) {
			// We cannot scan out, so count down towards sending composition dmabuf feedback
			scene_output->dmabuf_feedback_debounce--;
		}
	} else if (scene_output->dmabuf_feedback_debounce < DMABUF_FEEDBACK_DEBOUNCE_FRAMES) {
		// We either want to scan out or successfully scanned out, so count up towards sending
		// scanout dmabuf feedback
		scene_output->dmabuf_feedback_debounce++;
	}

	bool scanout = scanout_result == SCANOUT_SUCCESS;
	if (scene_output->prev_scanout != scanout) {
		scene_output->prev_scanout = scanout;
		wlr_log(WLR_DEBUG, "Direct scan-out %s",
			scanout ? "enabled" : "disabled");
	}

	if (scanout) {
		scene_output_state_attempt_gamma(scene_output, state);

		if (timer) {
			struct timespec end_time, duration;
			clock_gettime(CLOCK_MONOTONIC, &end_time);
			timespec_sub(&duration, &end_time, &start_time);
			timer->pre_render_duration = timespec_to_nsec(&duration);
		}

		scene_perf_stats_record(scene_output, list_len, perf_list_ns,
			perf_blur_nodes);
		TRACY_MARK_FRAME;
		return true;
	}

	struct wlr_swapchain *swapchain = options->swapchain;
	if (!swapchain) {
		if (!wlr_output_configure_primary_swapchain(output, state, &output->swapchain)) {
			TRACY_MARK_FRAME;
			return false;
		}

		swapchain = output->swapchain;
	}

	struct wlr_buffer *buffer = wlr_swapchain_acquire(swapchain);
	if (buffer == NULL) {
		TRACY_MARK_FRAME;
		return false;
	}

	assert(buffer->width == resolution_width && buffer->height == resolution_height);

	if (timer) {
		timer->render_timer = wlr_render_timer_create(output->renderer);

		struct timespec end_time, duration;
		clock_gettime(CLOCK_MONOTONIC, &end_time);
		timespec_sub(&duration, &end_time, &start_time);
		timer->pre_render_duration = timespec_to_nsec(&duration);
	}

	if ((render_gamma_lut
			&& scene_output->gamma_lut_color_transform != scene_output->prev_gamma_lut_color_transform)
			|| scene_output->prev_supplied_color_transform != options->color_transform
			|| (state->committed & WLR_OUTPUT_STATE_IMAGE_DESCRIPTION)) {
		const struct wlr_output_image_description *output_description =
			output_pending_image_description(output, state);
		if (!scene_output_combine_color_transforms(scene_output, options->color_transform,
				output_description, render_gamma_lut)) {
			wlr_buffer_unlock(buffer);
			return false;
		}
	}

	scene_output->in_point++;
	struct wlr_render_pass *render_pass = wlr_renderer_begin_buffer_pass(output->renderer, buffer,
			&(struct wlr_buffer_pass_options){
		.timer = timer ? timer->render_timer : NULL,
		.color_transform = scene_output->combined_color_transform,
		.signal_timeline = scene_output->in_timeline,
		.signal_point = scene_output->in_point,
	});
	if (render_pass == NULL) {
		wlr_buffer_unlock(buffer);

		TRACY_MARK_FRAME;
		return false;
	}

	render_data.render_pass = render_pass;

	pixman_region32_init(&render_data.damage);
	wlr_damage_ring_rotate_buffer(&scene_output->damage_ring, buffer,
		&render_data.damage);

	struct fx_gles_render_pass *fx_pass = fx_get_render_pass(render_pass);
	bool should_compensate_blur = false;
	if (has_blur &&
			fx_render_pass_init_offscreen_buffers(render_pass, output)
			&& pixman_region32_not_empty(&render_data.damage)) {
		// Blur artifact prevention
		// Note: Supports individual blur node blur_data
		pixman_region32_t original_damage;
		pixman_region32_init(&original_damage);
		pixman_region32_copy(&original_damage, &render_data.damage);

		// Only compensate for blur artifacts when the damage doesn't cover
		// the whole output
		const pixman_box32_t output_box = {
			.x1 = 0,
			.y1 = 0,
			.x2 = buffer->width,
			.y2 = buffer->height,
		};
		const bool full_damage =
			pixman_region32_contains_rectangle(&original_damage, &output_box) ==
			PIXMAN_REGION_IN;

		// The extra region we copy and paste onto the framebuffer after render
		// for artifact removal
		pixman_region32_t blur_padding_region;
		pixman_region32_init(&blur_padding_region);

		// Check if the original damage expanded by the to-be-rendered blur
		// nodes sampling size intersects with said nodes visible region. The
		// intersection gets expanded once more which becomes the region to be
		// copied before render and pasted onto the framebuffer after render
		// (the region where artifacts will be visible). This method fixes blur
		// nodes not updating properly when nearby, non-blurred nodes get
		// damaged while avoiding to re-render the whole nodes blur region. It
		// also allows for node-individual blur_data if needed in the future.
		for (int i = list_len - 1; i >= 0; i--) {
			struct render_list_entry *entry = &list_data[i];
			struct blacksway_scene_node *node = entry->node;
			struct blur_data blur_data = scene_output->scene->blur_data;
			if (!should_blur_node_extend_damage(node, fx_pass, &blur_data)) {
				continue;
			}

			// End early. No need to compensate for blur if the whole output
			// is damaged anyway, but still make sure to let the renderer know that
			// there's blur nodes to render.
			if (full_damage) {
				should_compensate_blur = false;
				fx_pass->has_blur = true;
				break;
			}

			if (apply_blur_region(node, &blur_data, &render_data, state,
						&original_damage, &blur_padding_region)) {
				should_compensate_blur = true;
				fx_pass->has_blur = true;
			}
		}

		// Expand the damage to compensate for blur
		if (should_compensate_blur) {
			// Capture the padding pixels around the blur where artifacts will be drawn
			pixman_region32_subtract(&fx_pass->blur_padding_region,
					&blur_padding_region, &render_data.damage);
			// Make sure that the padding and damage doesn't exceed the output bounds
			pixman_region32_intersect_rect(&fx_pass->blur_padding_region, &fx_pass->blur_padding_region,
					0, 0, output->width, output->height);

			// Combine with the render damage (we need to redraw the padding area as well)
			pixman_region32_union(&render_data.damage,
					&render_data.damage, &fx_pass->blur_padding_region);
			pixman_region32_intersect_rect(&render_data.damage, &render_data.damage,
					0, 0, output->width, output->height);

			// Copy the surrounding content where the blur would display artifacts
			// and draw it above the artifacts. Otherwise The old rendered
			// content would be included into the new blur. This means that
			// content like a high z-index toplevel would be included into the
			// blur of a toplevel with a low z-index.
			fx_render_pass_read_to_buffer(fx_pass, &fx_pass->blur_padding_region,
					fx_pass->fx_offscreen_buffers->blur_saved_pixels_buffer, fx_pass->buffer);
		}

		pixman_region32_fini(&blur_padding_region);
		pixman_region32_fini(&original_damage);
	}

	pixman_region32_t background;
	pixman_region32_init(&background);
	pixman_region32_copy(&background, &render_data.damage);

	// Cull areas of the background that are occluded by opaque regions of
	// scene nodes above. Those scene nodes will just render atop having us
	// never see the background.
	if (scene_output->scene->calculate_visibility) {
		for (int i = list_len - 1; i >= 0; i--) {
			struct render_list_entry *entry = &list_data[i];

			// We must only cull opaque regions that are visible by the node.
			// The node's visibility will have the knowledge of a black rect
			// that may have been omitted from the render list via the black
			// rect optimization. In order to ensure we don't cull background
			// rendering in that black rect region, consider the node's visibility.
			pixman_region32_t opaque;
			pixman_region32_init(&opaque);
			scene_node_opaque_region(entry->node, entry->x, entry->y, &opaque);
			pixman_region32_intersect(&opaque, &opaque, &entry->node->visible);

			pixman_region32_translate(&opaque, -scene_output->x, -scene_output->y);
			logical_to_buffer_coords(&opaque, &render_data, false);
			pixman_region32_subtract(&background, &background, &opaque);
			pixman_region32_fini(&opaque);
		}

		if (floor(render_data.scale) != render_data.scale) {
			wlr_region_expand(&background, &background, 1);

			// reintersect with the damage because we never want to render
			// outside of the damage region
			pixman_region32_intersect(&background, &background, &render_data.damage);
		}
	}

	wlr_render_pass_add_rect(render_pass, &(struct wlr_render_rect_options){
		.box = { .width = buffer->width, .height = buffer->height },
		.color = { .r = 0, .g = 0, .b = 0, .a = 1 },
		.clip = &background,
	});
	pixman_region32_fini(&background);

	for (int i = list_len - 1; i >= 0; i--) {
		struct render_list_entry *entry = &list_data[i];
		scene_entry_render(entry, &render_data);

		if (entry->node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
			struct blacksway_scene_buffer *buffer = blacksway_scene_buffer_from_node(entry->node);

			// Direct scanout counts up to DMABUF_FEEDBACK_DEBOUNCE_FRAMES before sending new dmabuf
			// feedback, and on composition we wait until it hits zero again. If we knew that an
			// entry could never be a scanout candidate, we could send feedback to it
			// unconditionally without debounce, but for now it is all or nothing
			if (scene_output->dmabuf_feedback_debounce == 0 && buffer->primary_output == scene_output) {
				struct wlr_linux_dmabuf_feedback_v1_init_options options = {
					.main_renderer = output->renderer,
					.scanout_primary_output = NULL,
				};

				scene_buffer_send_dmabuf_feedback(scene_output->scene, buffer, &options);
			}
		}
	}

	if (debug_damage == BLACKSWAY_SCENE_DEBUG_DAMAGE_HIGHLIGHT) {
		struct highlight_region *damage;
		wl_list_for_each(damage, &scene_output->damage_highlight_regions, link) {
			struct timespec time_diff;
			timespec_sub(&time_diff, &now, &damage->when);
			int64_t time_diff_ms = timespec_to_msec(&time_diff);
			float alpha = 1.0 - (double)time_diff_ms / HIGHLIGHT_DAMAGE_FADEOUT_TIME;

			wlr_render_pass_add_rect(render_pass, &(struct wlr_render_rect_options){
				.box = { .width = buffer->width, .height = buffer->height },
				.color = { .r = alpha * 0.5, .g = 0, .b = 0, .a = alpha * 0.5 },
				.clip = &damage->region,
			});
		}
	}

	wlr_output_add_software_cursors_to_render_pass(output, render_pass, &render_data.damage);

	if (should_compensate_blur) {
		// Render the saved pixels over the blur artifacts
		fx_render_pass_read_to_buffer(fx_pass, &fx_pass->blur_padding_region,
				fx_pass->buffer, fx_pass->fx_offscreen_buffers->blur_saved_pixels_buffer);
	}

	pixman_region32_fini(&render_data.damage);

	if (!wlr_render_pass_submit(render_pass)) {
		wlr_buffer_unlock(buffer);

		// if we failed to render the buffer, it will have undefined contents
		// Trash the damage ring
		wlr_damage_ring_add_whole(&scene_output->damage_ring);

		TRACY_MARK_FRAME;
		return false;
	}

	wlr_output_state_set_buffer(state, buffer);
	wlr_buffer_unlock(buffer);

	if (scene_output->in_timeline != NULL) {
		wlr_output_state_set_wait_timeline(state, scene_output->in_timeline,
			scene_output->in_point);
		scene_output->out_point++;
		wlr_output_state_set_signal_timeline(state, scene_output->out_timeline,
			scene_output->out_point);
	}

	if (!render_gamma_lut) {
		scene_output_state_attempt_gamma(scene_output, state);
	}

	scene_perf_stats_record(scene_output, list_len, perf_list_ns,
		perf_blur_nodes);
	TRACY_MARK_FRAME;
	return true;
}

int64_t blacksway_scene_timer_get_duration_ns(struct blacksway_scene_timer *timer) {
	int64_t pre_render = timer->pre_render_duration;
	if (!timer->render_timer) {
		return pre_render;
	}
	int64_t render = wlr_render_timer_get_duration_ns(timer->render_timer);
	return render != -1 ? pre_render + render : -1;
}

void blacksway_scene_timer_finish(struct blacksway_scene_timer *timer) {
	if (timer->render_timer) {
		wlr_render_timer_destroy(timer->render_timer);
	}
}

static void scene_node_send_frame_done(struct blacksway_scene_node *node,
		struct blacksway_scene_output *scene_output, struct timespec *now) {
	if (!node->enabled) {
		return;
	}

	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct blacksway_scene_buffer *scene_buffer =
			blacksway_scene_buffer_from_node(node);
		struct blacksway_scene_frame_done_event event = {
			.output = scene_output,
			.when = *now,
		};
		blacksway_scene_buffer_send_frame_done(scene_buffer, &event);
	} else {
		struct wl_list *children = scene_node_get_children(node);
		if (children) {
			struct blacksway_scene_node *child;
			wl_list_for_each(child, children, link) {
				scene_node_send_frame_done(child, scene_output, now);
			}
		}
	}
}

void blacksway_scene_output_send_frame_done(struct blacksway_scene_output *scene_output,
		struct timespec *now) {
	scene_node_send_frame_done(&scene_output->scene->tree.node,
		scene_output, now);
}

static void scene_output_for_each_scene_buffer(const struct wlr_box *output_box,
		struct blacksway_scene_node *node, int lx, int ly,
		blacksway_scene_buffer_iterator_func_t user_iterator, void *user_data) {
	if (!node->enabled) {
		return;
	}

	lx += node->x;
	ly += node->y;

	if (node->type == BLACKSWAY_SCENE_NODE_BUFFER) {
		struct wlr_box node_box = { .x = lx, .y = ly };
		scene_node_get_size(node, &node_box.width, &node_box.height);

		struct wlr_box intersection;
		if (wlr_box_intersection(&intersection, output_box, &node_box)) {
			struct blacksway_scene_buffer *scene_buffer =
				blacksway_scene_buffer_from_node(node);
			user_iterator(scene_buffer, lx, ly, user_data);
		}
	} else {
		struct wl_list *children = scene_node_get_children(node);
		if (children) {
			struct blacksway_scene_node *child;
			wl_list_for_each(child, children, link) {
				scene_output_for_each_scene_buffer(output_box, child, lx, ly,
					user_iterator, user_data);
			}
		}
	}
}

void blacksway_scene_output_for_each_buffer(struct blacksway_scene_output *scene_output,
		blacksway_scene_buffer_iterator_func_t iterator, void *user_data) {
	struct wlr_box box = { .x = scene_output->x, .y = scene_output->y };
	wlr_output_effective_resolution(scene_output->output,
		&box.width, &box.height);
	scene_output_for_each_scene_buffer(&box, &scene_output->scene->tree.node, 0, 0,
		iterator, user_data);
}
