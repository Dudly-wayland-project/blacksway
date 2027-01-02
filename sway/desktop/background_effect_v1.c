#include <stdlib.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/util/addon.h>
#include <wlr/util/log.h>
#include "ext-background-effect-v1-protocol.h"
#include "sway/background_effect_v1.h"
#include "sway/layers.h"

struct sway_background_effect {
	struct wl_resource *resource;
	struct wlr_surface *surface;
	struct wl_listener surface_destroy;
	struct wl_listener surface_commit;
	struct wlr_addon addon;
	pixman_region32_t pending;
	pixman_region32_t current;
	bool committed;
};

static const int background_effect_addon_key;
static struct wl_global *background_effect_global;

static void background_effect_update_layer(struct wlr_surface *surface) {
	if (!surface) {
		return;
	}
	struct wlr_layer_surface_v1 *layer_surface =
		wlr_layer_surface_v1_try_from_wlr_surface(surface);
	if (!layer_surface || !layer_surface->data) {
		return;
	}
	layer_configure_surface_effects(layer_surface->data, NULL);
}

static void background_effect_addon_destroy(struct wlr_addon *addon) {
	struct sway_background_effect *effect =
		wl_container_of(addon, effect, addon);
	wl_list_remove(&effect->surface_destroy.link);
	wl_list_remove(&effect->surface_commit.link);
	if (effect->resource) {
		wl_resource_set_user_data(effect->resource, NULL);
	}
	pixman_region32_fini(&effect->pending);
	pixman_region32_fini(&effect->current);
	free(effect);
}

static const struct wlr_addon_interface background_effect_addon_impl = {
	.name = "sway_background_effect_v1",
	.destroy = background_effect_addon_destroy,
};

static void background_effect_handle_surface_destroy(
		struct wl_listener *listener, void *data) {
	struct sway_background_effect *effect =
		wl_container_of(listener, effect, surface_destroy);
	effect->surface = NULL;
	wlr_addon_finish(&effect->addon);
}

static void background_effect_handle_surface_commit(
		struct wl_listener *listener, void *data) {
	struct sway_background_effect *effect =
		wl_container_of(listener, effect, surface_commit);
	pixman_region32_copy(&effect->current, &effect->pending);
	effect->committed = true;
	background_effect_update_layer(effect->surface);
}

static void background_effect_handle_resource_destroy(
		struct wl_resource *resource) {
	struct sway_background_effect *effect =
		wl_resource_get_user_data(resource);
	if (!effect) {
		return;
	}
	effect->resource = NULL;
	struct wlr_surface *surface = effect->surface;
	if (surface) {
		wlr_addon_finish(&effect->addon);
	}
	background_effect_update_layer(surface);
}

static void background_effect_handle_destroy(struct wl_client *client,
		struct wl_resource *resource) {
	wl_resource_destroy(resource);
}

static void background_effect_handle_set_blur_region(struct wl_client *client,
		struct wl_resource *resource, struct wl_resource *region_resource) {
	struct sway_background_effect *effect =
		wl_resource_get_user_data(resource);
	if (!effect) {
		return;
	}
	if (!region_resource) {
		pixman_region32_clear(&effect->pending);
		return;
	}
	const pixman_region32_t *region =
		wlr_region_from_resource(region_resource);
	if (region) {
		pixman_region32_copy(&effect->pending, region);
	}
}

static const struct ext_background_effect_surface_v1_interface
	background_effect_surface_impl = {
	.destroy = background_effect_handle_destroy,
	.set_blur_region = background_effect_handle_set_blur_region,
};

static void background_effect_manager_handle_destroy(struct wl_client *client,
		struct wl_resource *resource) {
	wl_resource_destroy(resource);
}

static void background_effect_manager_handle_get(struct wl_client *client,
		struct wl_resource *resource, uint32_t id,
		struct wl_resource *surface_resource) {
	struct wlr_surface *surface = wlr_surface_from_resource(surface_resource);
	if (!surface) {
		return;
	}
	if (wlr_addon_find(&surface->addons, &background_effect_addon_key,
			&background_effect_addon_impl)) {
		wl_resource_post_error(resource,
			EXT_BACKGROUND_EFFECT_MANAGER_V1_ERROR_BACKGROUND_EFFECT_EXISTS,
			"surface already has a background effect object");
		return;
	}
	struct sway_background_effect *effect = calloc(1, sizeof(*effect));
	if (!effect) {
		wl_client_post_no_memory(client);
		return;
	}
	struct wl_resource *effect_resource = wl_resource_create(client,
		&ext_background_effect_surface_v1_interface,
		wl_resource_get_version(resource), id);
	if (!effect_resource) {
		free(effect);
		wl_client_post_no_memory(client);
		return;
	}
	effect->resource = effect_resource;
	effect->surface = surface;
	pixman_region32_init(&effect->pending);
	pixman_region32_init(&effect->current);
	wl_resource_set_implementation(effect_resource,
		&background_effect_surface_impl, effect,
		background_effect_handle_resource_destroy);
	wlr_addon_init(&effect->addon, &surface->addons,
		&background_effect_addon_key, &background_effect_addon_impl);
	effect->surface_destroy.notify =
		background_effect_handle_surface_destroy;
	wl_signal_add(&surface->events.destroy, &effect->surface_destroy);
	effect->surface_commit.notify =
		background_effect_handle_surface_commit;
	wl_signal_add(&surface->events.commit, &effect->surface_commit);
}

static const struct ext_background_effect_manager_v1_interface
	background_effect_manager_impl = {
	.destroy = background_effect_manager_handle_destroy,
	.get_background_effect = background_effect_manager_handle_get,
};

static void background_effect_manager_bind(struct wl_client *client,
		void *data, uint32_t version, uint32_t id) {
	struct wl_resource *resource = wl_resource_create(client,
		&ext_background_effect_manager_v1_interface, 1, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource,
		&background_effect_manager_impl, NULL, NULL);
	ext_background_effect_manager_v1_send_capabilities(resource,
		EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR);
}

void sway_background_effect_manager_create(struct wl_display *display) {
	if (background_effect_global) {
		return;
	}
	background_effect_global = wl_global_create(display,
		&ext_background_effect_manager_v1_interface, 1, NULL,
		background_effect_manager_bind);
	if (!background_effect_global) {
		wlr_log(WLR_ERROR,
			"Failed to create ext_background_effect_manager_v1");
	}
}

void sway_background_effect_manager_fini(void) {
	if (background_effect_global) {
		wl_global_destroy(background_effect_global);
		background_effect_global = NULL;
	}
}

bool sway_background_effect_get_blur_region(struct wlr_surface *surface,
		const pixman_region32_t **region) {
	if (!surface) {
		return false;
	}
	struct wlr_addon *addon = wlr_addon_find(&surface->addons,
		&background_effect_addon_key, &background_effect_addon_impl);
	if (!addon) {
		return false;
	}
	struct sway_background_effect *effect =
		wl_container_of(addon, effect, addon);
	if (!effect->committed) {
		return false;
	}
	if (region) {
		*region = &effect->current;
	}
	return true;
}
