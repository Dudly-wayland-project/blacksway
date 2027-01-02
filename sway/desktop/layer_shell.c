#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <blackswayfx/types/blacksway_scene.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_shell.h>
#include "log.h"
#include "sway/scene_descriptor.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/layer_criteria.h"
#include "sway/background_effect_v1.h"
#include "sway/layers.h"
#include "sway/perf_stats.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/workspace.h"

struct wlr_layer_surface_v1 *toplevel_layer_surface_from_surface(
		struct wlr_surface *surface) {
	struct wlr_layer_surface_v1 *layer;
	do {
		if (!surface) {
			return NULL;
		}
		// Topmost layer surface
		if ((layer = wlr_layer_surface_v1_try_from_wlr_surface(surface))) {
			return layer;
		}
		// Layer subsurface
		if (wlr_subsurface_try_from_wlr_surface(surface)) {
			surface = wlr_surface_get_root_surface(surface);
			continue;
		}

		// Layer surface popup
		struct wlr_xdg_surface *xdg_surface = NULL;
		if ((xdg_surface = wlr_xdg_surface_try_from_wlr_surface(surface)) &&
				xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP && xdg_surface->popup != NULL) {
			if (!xdg_surface->popup->parent) {
				return NULL;
			}
			surface = wlr_surface_get_root_surface(xdg_surface->popup->parent);
			continue;
		}

		// Return early if the surface is not a layer/xdg_popup/sub surface
		return NULL;
	} while (true);
}

void layer_apply_criteria(struct sway_layer_surface *surface,
		struct layer_criteria *criteria) {
	if (criteria) {
		surface->corner_radius = criteria->corner_radius;
		surface->blur_enabled = criteria->blur_enabled;
		surface->blur_xray = criteria->blur_xray;
		surface->blur_ignore_transparent =
			criteria->blur_ignore_transparent;
		surface->shadow_enabled = criteria->shadow_enabled;
	} else {
		surface->corner_radius = 0;
		surface->blur_enabled = false;
		surface->blur_xray = false;
		surface->blur_ignore_transparent = false;
		surface->shadow_enabled = false;
	}
	surface->effects_dirty = true;
}

void layer_effects_invalidate(struct sway_layer_surface *surface) {
	if (surface) {
		surface->effects_dirty = true;
	}
}

static void layer_parse_criteria(struct sway_layer_surface *surface) {
	if (!surface || !surface->layer_surface ||
			surface->layer_surface->current.layer <
				ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM) {
		return;
	}
	struct layer_criteria criteria;
	if (layer_criteria_for_namespace(surface->layer_surface->namespace,
			&criteria)) {
		layer_apply_criteria(surface, &criteria);
	} else {
		layer_apply_criteria(surface, NULL);
	}
}

static void layer_mark_blur_dirty(struct sway_layer_surface *surface) {
	if (!surface->output || !surface->output->layers.blur_layer) {
		return;
	}
	enum zwlr_layer_shell_v1_layer layer =
		surface->layer_surface->current.layer;
	if (layer == ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND ||
			layer == ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM) {
		blacksway_scene_optimized_blur_mark_dirty(
			surface->output->layers.blur_layer);
	}
}

void layer_configure_surface_effects(struct sway_layer_surface *surface,
		struct blacksway_scene_buffer *buffer) {
	if (!surface || !surface->layer_surface) {
		return;
	}
	if (buffer && buffer != surface->surface_buffer) {
		surface->surface_buffer = buffer;
		surface->effects_dirty = true;
	}
	if (!surface->effects_dirty) {
		return;
	}
	surface->effects_dirty = false;
	if (sway_perf_stats_enabled()) {
		sway_perf_stats_layer_calls++;
	}
	if (!buffer) {
		buffer = surface->surface_buffer;
	}
	int width = surface->layer_surface->surface->current.width;
	int height = surface->layer_surface->surface->current.height;
	int corner_radius = surface->corner_radius;

	if (buffer) {
		blacksway_scene_buffer_set_corner_radii(buffer,
			corner_radii_all(corner_radius));
	}

	if (surface->shadow_node) {
		struct blacksway_scene_shadow *shadow = surface->shadow_node;
		blacksway_scene_node_set_enabled(&shadow->node,
			surface->shadow_enabled);
		if (surface->shadow_enabled) {
			int sigma = config->shadow_blur_radius;
			int shadow_x = (int)config->shadow_offset_x - sigma;
			int shadow_y = (int)config->shadow_offset_y - sigma;
			const float *color = config->shadow_color;
			const float premultiplied[] = {
				color[0] * color[3], color[1] * color[3],
				color[2] * color[3], color[3],
			};
			blacksway_scene_shadow_set_color(shadow, premultiplied);
			blacksway_scene_shadow_set_size(shadow,
				MAX(0, width + sigma * 2),
				MAX(0, height + sigma * 2));
			blacksway_scene_node_set_position(&shadow->node,
				shadow_x, shadow_y);
			blacksway_scene_shadow_set_clipped_region(shadow,
				(struct clipped_region) {
				.corners = corner_radii_all(corner_radius),
				.area = {
					.x = -shadow_x,
					.y = -shadow_y,
					.width = width,
					.height = height,
				},
			});
			blacksway_scene_shadow_set_blur_sigma(shadow,
				(float)sigma);
			blacksway_scene_shadow_set_corner_radius(shadow,
				corner_radius);
		}
	}

	if (surface->blur_node) {
		struct blacksway_scene_blur *blur = surface->blur_node;
		const pixman_region32_t *blur_region = NULL;
		bool has_blur_region = sway_background_effect_get_blur_region(
			surface->layer_surface->surface, &blur_region);
		blacksway_scene_node_set_enabled(&blur->node,
			surface->blur_enabled);
		blacksway_scene_blur_set_size(blur, width, height);
		// A client-provided blur region already carries its own rounded or
		// concave shape. Do not apply the rule's rectangular corner radius on
		// top of it, and clip the blur node to the requested region.
		blacksway_scene_blur_set_corner_radii(blur,
			corner_radii_all(has_blur_region ? 0 : corner_radius));
		blacksway_scene_blur_set_region(blur,
			has_blur_region ? blur_region : NULL);
		blacksway_scene_blur_set_should_only_blur_bottom_layer(blur,
			surface->blur_xray);
		if (buffer) {
			if (surface->blur_ignore_transparent) {
				blacksway_scene_blur_set_transparency_mask_source(
					blur, buffer);
			} else {
				blacksway_scene_blur_set_transparency_mask_source(
					blur, NULL);
			}
		}
	}
	if (surface->effect) {
		blacksway_scene_effect_set_size(surface->effect, width, height);
		blacksway_scene_effect_autosize(surface->effect);
	}
}

static void arrange_surface(struct sway_output *output, const struct wlr_box *full_area,
		struct wlr_box *usable_area, struct blacksway_scene_tree *tree, bool exclusive) {
	struct blacksway_scene_node *node;
	wl_list_for_each(node, &tree->children, link) {
		struct sway_layer_surface *surface = scene_descriptor_try_get(node,
			SWAY_SCENE_DESC_LAYER_SHELL);
		// surface could be null during destruction
		if (!surface) {
			continue;
		}

		if (!surface->scene->layer_surface->initialized) {
			continue;
		}

		if ((surface->scene->layer_surface->current.exclusive_zone > 0) != exclusive) {
			continue;
		}

		layer_configure_surface_effects(surface, NULL);
		blacksway_scene_layer_surface_v1_configure(surface->scene, full_area, usable_area);
	}
}

void arrange_layers(struct sway_output *output) {
	struct wlr_box usable_area = { 0 };
	wlr_output_effective_resolution(output->wlr_output,
			&usable_area.width, &usable_area.height);
	const struct wlr_box full_area = usable_area;

	arrange_surface(output, &full_area, &usable_area, output->layers.shell_overlay, true);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_top, true);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_bottom, true);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_background, true);

	arrange_surface(output, &full_area, &usable_area, output->layers.shell_overlay, false);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_top, false);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_bottom, false);
	arrange_surface(output, &full_area, &usable_area, output->layers.shell_background, false);

	if (!wlr_box_equal(&usable_area, &output->usable_area)) {
		sway_log(SWAY_DEBUG, "Usable area changed, rearranging output");
		output->usable_area = usable_area;
		arrange_output(output);
	} else {
		arrange_popups(root->layers.popup);
	}

	// Find topmost keyboard interactive layer, if such a layer exists
	struct blacksway_scene_tree *layers_above_shell[] = {
		output->layers.shell_overlay,
		output->layers.shell_top,
	};
	size_t nlayers = sizeof(layers_above_shell) / sizeof(layers_above_shell[0]);
	struct blacksway_scene_node *node;
	struct sway_layer_surface *topmost = NULL;
	for (size_t i = 0; i < nlayers; ++i) {
		wl_list_for_each_reverse(node,
				&layers_above_shell[i]->children, link) {
			struct sway_layer_surface *surface = scene_descriptor_try_get(node,
				SWAY_SCENE_DESC_LAYER_SHELL);
			if (surface && surface->layer_surface->current.keyboard_interactive
					== ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE &&
					surface->layer_surface->surface->mapped) {
				topmost = surface;
				break;
			}
		}
		if (topmost != NULL) {
			break;
		}
	}

	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		seat->has_exclusive_layer = false;
		if (topmost != NULL) {
			seat_set_focus_layer(seat, topmost->layer_surface);
		} else if (seat->focused_layer &&
				seat->focused_layer->current.keyboard_interactive
					!= ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
			seat_set_focus_layer(seat, NULL);
		}
	}
}

static struct blacksway_scene_tree *sway_layer_get_scene(struct sway_output *output,
		enum zwlr_layer_shell_v1_layer type) {
	switch (type) {
	case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
		return output->layers.shell_background;
	case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:
		return output->layers.shell_bottom;
	case ZWLR_LAYER_SHELL_V1_LAYER_TOP:
		return output->layers.shell_top;
	case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
		return output->layers.shell_overlay;
	}

	sway_assert(false, "unreachable");
	return NULL;
}

static struct sway_layer_surface *sway_layer_surface_create(
		struct blacksway_scene_layer_surface_v1 *scene) {
	struct sway_layer_surface *surface = calloc(1, sizeof(*surface));
	if (!surface) {
		sway_log(SWAY_ERROR, "Could not allocate a scene_layer surface");
		return NULL;
	}

	struct blacksway_scene_tree *popups = blacksway_scene_tree_create(root->layers.popup);
	if (!popups) {
		sway_log(SWAY_ERROR, "Could not allocate a scene_layer popup node");
		free(surface);
		return NULL;
	}

	surface->desc.relative = &scene->tree->node;

	if (!scene_descriptor_assign(&popups->node,
			SWAY_SCENE_DESC_POPUP, &surface->desc)) {
		sway_log(SWAY_ERROR, "Failed to allocate a popup scene descriptor");
		blacksway_scene_node_destroy(&popups->node);
		free(surface);
		return NULL;
	}

	surface->tree = scene->tree;
	surface->scene = scene;
	surface->layer_surface = scene->layer_surface;
	surface->popups = popups;
	surface->layer_surface->data = surface;

	bool failed = false;
	surface->corner_radius = 0;
	surface->blur_enabled = false;
	surface->blur_xray = false;
	surface->blur_ignore_transparent = false;
	surface->shadow_enabled = false;

	surface->effect = blacksway_scene_effect_create(surface->tree, 0, 0);
	if (!surface->effect) {
		sway_log(SWAY_ERROR, "Failed to allocate a layer effect node");
		failed = true;
	}
	if (!failed) {
		blacksway_scene_effect_set_include_parts(surface->effect,
			BLACKSWAY_SCENE_EFFECT_PART_ALL);
		struct blacksway_scene_node *child, *child_tmp;
		wl_list_for_each_safe(child, child_tmp,
				&surface->tree->children, link) {
			if (child == &surface->effect->tree.node) {
				continue;
			}
			blacksway_scene_node_reparent(child,
				&surface->effect->tree);
		}
	}
	struct blacksway_scene_tree *effect_tree = surface->effect ?
		&surface->effect->tree : surface->tree;
	// Layer blur samples the output backdrop, so keep it outside the effect
	// capture tree and animate it alongside the effect instead.
	surface->blur_node = blacksway_scene_blur_create(surface->tree, 0, 0);
	if (!surface->blur_node) {
		sway_log(SWAY_ERROR, "Failed to allocate a layer blur node");
		failed = true;
	}
	surface->shadow_node = blacksway_scene_shadow_create(effect_tree,
		0, 0, 0, (float)config->shadow_blur_radius,
		(float[4]){0.f, 0.f, 0.f, 0.f});
	if (!surface->shadow_node) {
		sway_log(SWAY_ERROR, "Failed to allocate a layer shadow node");
		failed = true;
	}
	if (failed) {
		blacksway_scene_node_destroy(&popups->node);
		free(surface);
		return NULL;
	}
	blacksway_scene_node_set_enabled(&surface->blur_node->node, false);
	blacksway_scene_node_set_enabled(&surface->shadow_node->node, false);

	return surface;
}

static struct sway_layer_surface *find_mapped_layer_by_client(
		struct wl_client *client, struct sway_output *ignore_output) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (output == ignore_output) {
			continue;
		}
		// For now we'll only check the overlay layer
		struct blacksway_scene_node *node;
		wl_list_for_each (node, &output->layers.shell_overlay->children, link) {
			struct sway_layer_surface *surface = scene_descriptor_try_get(node,
				SWAY_SCENE_DESC_LAYER_SHELL);
			if (!surface) {
				continue;
			}

			struct wlr_layer_surface_v1 *layer_surface = surface->layer_surface;
			struct wl_resource *resource = layer_surface->resource;
			if (wl_resource_get_client(resource) == client
					&& layer_surface->surface->mapped) {
				return surface;
			}
		}
	}
	return NULL;
}

static void handle_node_destroy(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *layer =
		wl_container_of(listener, layer, node_destroy);

	// destroy the scene descriptor straight away if it exists, otherwise
	// we will try to reflow still considering the destroyed node.
	scene_descriptor_destroy(&layer->tree->node, SWAY_SCENE_DESC_LAYER_SHELL);
	sway_animation_cancel_effect(layer->effect);

	// Determine if this layer is being used by an exclusive client. If it is,
	// try and find another layer owned by this client to pass focus to.
	struct sway_seat *seat = input_manager_get_default_seat();
	struct wl_client *client =
		wl_resource_get_client(layer->layer_surface->resource);
	if (!server.session_lock.lock) {
		struct sway_layer_surface *consider_layer =
			find_mapped_layer_by_client(client, layer->output);
		if (consider_layer) {
			seat_set_focus_layer(seat, consider_layer->layer_surface);
		}
	}

	if (layer->output) {
		layer_mark_blur_dirty(layer);
		arrange_layers(layer->output);
		transaction_commit_dirty();
	}

	blacksway_scene_node_destroy(&layer->popups->node);

	wl_list_remove(&layer->map.link);
	wl_list_remove(&layer->unmap.link);
	wl_list_remove(&layer->surface_commit.link);
	wl_list_remove(&layer->node_destroy.link);
	wl_list_remove(&layer->new_popup.link);

	layer->layer_surface->data = NULL;

	wl_list_remove(&layer->link);
	free(layer);
}

static void handle_surface_commit(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface =
		wl_container_of(listener, surface, surface_commit);

	struct wlr_layer_surface_v1 *layer_surface = surface->layer_surface;
	layer_effects_invalidate(surface);
	layer_mark_blur_dirty(surface);
	uint32_t committed = layer_surface->current.committed;
	if (layer_surface->initialized && committed & WLR_LAYER_SURFACE_V1_STATE_LAYER) {
		enum zwlr_layer_shell_v1_layer layer_type = layer_surface->current.layer;
		struct blacksway_scene_tree *output_layer = sway_layer_get_scene(
			surface->output, layer_type);
		blacksway_scene_node_reparent(&surface->scene->tree->node, output_layer);
	}

	if (layer_surface->initial_commit || committed || layer_surface->surface->mapped != surface->mapped) {
		surface->mapped = layer_surface->surface->mapped;
		arrange_layers(surface->output);
		transaction_commit_dirty();
	}
}

static void handle_map(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface = wl_container_of(listener,
			surface, map);

	struct wlr_layer_surface_v1 *layer_surface =
				surface->scene->layer_surface;

	layer_parse_criteria(surface);
	if (surface->shadow_node) {
		blacksway_scene_node_lower_to_bottom(&surface->shadow_node->node);
	}
	if (surface->blur_node) {
		blacksway_scene_node_lower_to_bottom(&surface->blur_node->node);
	}
	layer_mark_blur_dirty(surface);

	// focus on new surface
	if (layer_surface->current.keyboard_interactive &&
			(layer_surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
			layer_surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_TOP)) {
		struct sway_seat *seat;
		wl_list_for_each(seat, &server.input->seats, link) {
			// but only if the currently focused layer has a lower precedence
			if (!seat->focused_layer ||
					seat->focused_layer->current.layer >= layer_surface->current.layer) {
				seat_set_focus_layer(seat, layer_surface);
			}
		}
	}

	arrange_layers(surface->output);
	sway_animation_start_layer(surface, false);
	cursor_rebase_all();
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface = wl_container_of(
			listener, surface, unmap);
	sway_animation_start_layer(surface, true);
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		if (seat->focused_layer == surface->layer_surface) {
			seat_set_focus_layer(seat, NULL);
		}
	}

	cursor_rebase_all();
}

static void popup_handle_destroy(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup =
		wl_container_of(listener, popup, destroy);

	wl_list_remove(&popup->destroy.link);
	wl_list_remove(&popup->new_popup.link);
	wl_list_remove(&popup->commit.link);
	wl_list_remove(&popup->reposition.link);
	free(popup);
}

static void popup_unconstrain(struct sway_layer_popup *popup) {
	struct wlr_xdg_popup *wlr_popup = popup->wlr_popup;
	struct sway_output *output = popup->toplevel->output;

	// if a client tries to create a popup while we are in the process of destroying
	// its output, don't crash.
	if (!output) {
		return;
	}

	int lx, ly;
	blacksway_scene_node_coords(&popup->toplevel->scene->tree->node, &lx, &ly);

	// the output box expressed in the coordinate system of the toplevel parent
	// of the popup
	struct wlr_box output_toplevel_sx_box = {
		.x = output->lx - lx,
		.y = output->ly - ly,
		.width = output->width,
		.height = output->height,
	};

	wlr_xdg_popup_unconstrain_from_box(wlr_popup, &output_toplevel_sx_box);
}

static void popup_handle_commit(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup = wl_container_of(listener, popup, commit);
	if (popup->wlr_popup->base->initial_commit) {
		popup_unconstrain(popup);
	}
}

static void popup_handle_reposition(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup = wl_container_of(listener, popup, reposition);
	popup_unconstrain(popup);
}

static void popup_handle_new_popup(struct wl_listener *listener, void *data);

static struct sway_layer_popup *create_popup(struct wlr_xdg_popup *wlr_popup,
		struct sway_layer_surface *toplevel, struct blacksway_scene_tree *parent) {
	struct sway_layer_popup *popup = calloc(1, sizeof(*popup));
	if (popup == NULL) {
		return NULL;
	}

	popup->toplevel = toplevel;
	popup->wlr_popup = wlr_popup;
	popup->scene = blacksway_scene_xdg_surface_create(parent,
		wlr_popup->base);

	if (!popup->scene) {
		free(popup);
		return NULL;
	}

	popup->destroy.notify = popup_handle_destroy;
	wl_signal_add(&wlr_popup->events.destroy, &popup->destroy);
	popup->new_popup.notify = popup_handle_new_popup;
	wl_signal_add(&wlr_popup->base->events.new_popup, &popup->new_popup);
	popup->commit.notify = popup_handle_commit;
	wl_signal_add(&wlr_popup->base->surface->events.commit, &popup->commit);
	popup->reposition.notify = popup_handle_reposition;
	wl_signal_add(&wlr_popup->events.reposition, &popup->reposition);

	return popup;
}

static void popup_handle_new_popup(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *sway_layer_popup =
		wl_container_of(listener, sway_layer_popup, new_popup);
	struct wlr_xdg_popup *wlr_popup = data;
	create_popup(wlr_popup, sway_layer_popup->toplevel, sway_layer_popup->scene);
}

static void handle_new_popup(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *sway_layer_surface =
		wl_container_of(listener, sway_layer_surface, new_popup);
	struct wlr_xdg_popup *wlr_popup = data;
	create_popup(wlr_popup, sway_layer_surface, sway_layer_surface->popups);
}

void handle_layer_shell_surface(struct wl_listener *listener, void *data) {
	struct wlr_layer_surface_v1 *layer_surface = data;
	sway_log(SWAY_DEBUG, "new layer surface: namespace %s layer %d anchor %" PRIu32
			" size %" PRIu32 "x%" PRIu32 " margin %" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",",
		layer_surface->namespace,
		layer_surface->pending.layer,
		layer_surface->pending.anchor,
		layer_surface->pending.desired_width,
		layer_surface->pending.desired_height,
		layer_surface->pending.margin.top,
		layer_surface->pending.margin.right,
		layer_surface->pending.margin.bottom,
		layer_surface->pending.margin.left);

	if (!layer_surface->output) {
		// Assign last active output
		struct sway_output *output = NULL;
		struct sway_seat *seat = input_manager_get_default_seat();
		if (seat) {
			struct sway_workspace *ws = seat_get_focused_workspace(seat);
			if (ws != NULL) {
				output = ws->output;
			}
		}
		if (!output || output == root->fallback_output) {
			if (!root->outputs->length) {
				sway_log(SWAY_ERROR,
						"no output to auto-assign layer surface '%s' to",
						layer_surface->namespace);
				wlr_layer_surface_v1_destroy(layer_surface);
				return;
			}
			output = root->outputs->items[0];
		}
		layer_surface->output = output->wlr_output;
	}

	struct sway_output *output = layer_surface->output->data;

	enum zwlr_layer_shell_v1_layer layer_type = layer_surface->pending.layer;
	struct blacksway_scene_tree *output_layer = sway_layer_get_scene(
		output, layer_type);
	struct blacksway_scene_layer_surface_v1 *scene_surface =
		blacksway_scene_layer_surface_v1_create(output_layer, layer_surface);
	if (!scene_surface) {
		sway_log(SWAY_ERROR, "Could not allocate a layer_surface_v1");
		return;
	}

	struct sway_layer_surface *surface =
		sway_layer_surface_create(scene_surface);
	if (!surface) {
		wlr_layer_surface_v1_destroy(layer_surface);

		sway_log(SWAY_ERROR, "Could not allocate a sway_layer_surface");
		return;
	}

	if (!scene_descriptor_assign(&scene_surface->tree->node,
			SWAY_SCENE_DESC_LAYER_SHELL, surface)) {
		sway_log(SWAY_ERROR, "Failed to allocate a layer surface descriptor");
		// destroying the layer_surface will also destroy its corresponding
		// scene node
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}

	surface->output = output;
	wl_list_insert(&output->layer_surfaces, &surface->link);

	// now that the surface's output is known, we can advertise its scale
	wlr_fractional_scale_v1_notify_scale(surface->layer_surface->surface,
		layer_surface->output->scale);
	wlr_surface_set_preferred_buffer_scale(surface->layer_surface->surface,
		ceil(layer_surface->output->scale));

	surface->surface_commit.notify = handle_surface_commit;
	wl_signal_add(&layer_surface->surface->events.commit,
		&surface->surface_commit);
	surface->map.notify = handle_map;
	wl_signal_add(&layer_surface->surface->events.map, &surface->map);
	surface->unmap.notify = handle_unmap;
	wl_signal_add(&layer_surface->surface->events.unmap, &surface->unmap);
	surface->new_popup.notify = handle_new_popup;
	wl_signal_add(&layer_surface->events.new_popup, &surface->new_popup);

	surface->node_destroy.notify = handle_node_destroy;
	wl_signal_add(&scene_surface->tree->node.events.destroy, &surface->node_destroy);
}

void destroy_layers(struct sway_output *output) {
	struct sway_layer_surface *layer, *layer_tmp;
	wl_list_for_each_safe(layer, layer_tmp, &output->layer_surfaces, link) {
		layer->output = NULL;
		wlr_layer_surface_v1_destroy(layer->layer_surface);
	}
}
