#include <GLES2/gl2.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/render/gles2.h>
#include <wlr/render/interface.h>
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
#include <xf86drm.h>
#include "log.h"
#include "sway/config.h"
#include "sway/renderer_proxy.h"

struct sway_renderer_proxy {
	struct wlr_renderer base;
	struct wlr_renderer *real;
	struct wl_listener real_lost;
	struct wl_list free_passes; // sway_render_pass_proxy.link
};

struct sway_render_pass_proxy {
	struct wlr_render_pass base;
	struct wlr_render_pass *real;
	struct sway_renderer_proxy *proxy;
	struct wl_list link; // sway_renderer_proxy.free_passes
	bool need_finish;
};

static bool sync_workaround_enabled(void) {
	return config == NULL || config->nvidia_sync_workaround;
}

static void proxy_handle_real_lost(struct wl_listener *listener, void *data) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(listener, proxy, real_lost);
	wl_signal_emit_mutable(&proxy->base.events.lost, NULL);
}

static void proxy_pass_add_texture(struct wlr_render_pass *wlr_pass,
		const struct wlr_render_texture_options *options) {
	struct sway_render_pass_proxy *pass =
		wl_container_of(wlr_pass, pass, base);
	wlr_render_pass_add_texture(pass->real, options);
}

static void proxy_pass_add_rect(struct wlr_render_pass *wlr_pass,
		const struct wlr_render_rect_options *options) {
	struct sway_render_pass_proxy *pass =
		wl_container_of(wlr_pass, pass, base);
	wlr_render_pass_add_rect(pass->real, options);
}

static bool proxy_pass_submit(struct wlr_render_pass *wlr_pass) {
	static bool logged_finish = false;
	struct sway_render_pass_proxy *pass =
		wl_container_of(wlr_pass, pass, base);

	if (pass->need_finish) {
		if (!logged_finish) {
			logged_finish = true;
			sway_log(SWAY_INFO, "NVIDIA sync workaround: waiting for GPU "
				"completion with glFinish()");
		}
		// The GLES2 renderer keeps its EGL context current for the lifetime
		// of the pass and restores it in the real submit. Wait for rendering
		// here, before delegating the flush.
		glFinish();
	}

	bool ok = wlr_render_pass_submit(pass->real);
	struct sway_renderer_proxy *proxy = pass->proxy;
	pass->real = NULL;
	pass->need_finish = false;
	wl_list_insert(&proxy->free_passes, &pass->link);
	return ok;
}

static const struct wlr_render_pass_impl proxy_pass_impl = {
	.submit = proxy_pass_submit,
	.add_texture = proxy_pass_add_texture,
	.add_rect = proxy_pass_add_rect,
};

static const struct wlr_drm_format_set *proxy_get_texture_formats(
		struct wlr_renderer *renderer, uint32_t buffer_caps) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	return wlr_renderer_get_texture_formats(proxy->real, buffer_caps);
}

static const struct wlr_drm_format_set *proxy_get_render_formats(
		struct wlr_renderer *renderer) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	const struct wlr_renderer_impl *impl = proxy->real->WLR_PRIVATE.impl;
	if (impl->get_render_formats == NULL) {
		return NULL;
	}
	return impl->get_render_formats(proxy->real);
}

static int proxy_get_drm_fd(struct wlr_renderer *renderer) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	return wlr_renderer_get_drm_fd(proxy->real);
}

static struct wlr_texture *proxy_texture_from_buffer(
		struct wlr_renderer *renderer, struct wlr_buffer *buffer) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	return wlr_texture_from_buffer(proxy->real, buffer);
}

static struct wlr_render_pass *proxy_begin_buffer_pass(
		struct wlr_renderer *renderer, struct wlr_buffer *buffer,
		const struct wlr_buffer_pass_options *options) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	struct wlr_render_pass *real_pass =
		wlr_renderer_begin_buffer_pass(proxy->real, buffer, options);
	if (real_pass == NULL) {
		return NULL;
	}

	struct sway_render_pass_proxy *pass;
	if (wl_list_empty(&proxy->free_passes)) {
		pass = calloc(1, sizeof(*pass));
		if (pass == NULL) {
			return real_pass;
		}
		wlr_render_pass_init(&pass->base, &proxy_pass_impl);
		pass->proxy = proxy;
	} else {
		struct wl_list *link = proxy->free_passes.next;
		wl_list_remove(link);
		pass = wl_container_of(link, pass, link);
	}
	pass->real = real_pass;
	pass->need_finish = (options == NULL || options->signal_timeline == NULL) &&
		sync_workaround_enabled();
	return &pass->base;
}

static struct wlr_render_timer *proxy_render_timer_create(
		struct wlr_renderer *renderer) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	return wlr_render_timer_create(proxy->real);
}

static void proxy_destroy(struct wlr_renderer *renderer) {
	struct sway_renderer_proxy *proxy =
		wl_container_of(renderer, proxy, base);
	struct wlr_renderer *real = proxy->real;

	struct sway_render_pass_proxy *pass, *tmp;
	wl_list_for_each_safe(pass, tmp, &proxy->free_passes, link) {
		wl_list_remove(&pass->link);
		free(pass);
	}
	wl_list_remove(&proxy->real_lost.link);
	free(proxy);
	wlr_renderer_destroy(real);
}

static const struct wlr_renderer_impl proxy_renderer_impl = {
	.get_texture_formats = proxy_get_texture_formats,
	.get_render_formats = proxy_get_render_formats,
	.destroy = proxy_destroy,
	.get_drm_fd = proxy_get_drm_fd,
	.texture_from_buffer = proxy_texture_from_buffer,
	.begin_buffer_pass = proxy_begin_buffer_pass,
	.render_timer_create = proxy_render_timer_create,
};

bool sway_renderer_is_nvidia(struct wlr_renderer *renderer) {
	if (renderer == NULL) {
		return false;
	}
	int drm_fd = wlr_renderer_get_drm_fd(renderer);
	if (drm_fd < 0) {
		return false;
	}

	drmVersion *version = drmGetVersion(drm_fd);
	if (version == NULL) {
		return false;
	}
	bool nvidia = strcmp(version->name, "nvidia-drm") == 0;
	drmFreeVersion(version);
	return nvidia;
}

struct wlr_renderer *sway_renderer_proxy_create(struct wlr_renderer *renderer) {
	if (renderer == NULL || !sway_renderer_is_nvidia(renderer)) {
		return renderer;
	}
	if (!wlr_renderer_is_gles2(renderer)) {
		sway_log(SWAY_INFO, "NVIDIA renderer proxy requires the GLES2 renderer; "
			"leaving renderer unmodified");
		return renderer;
	}

	struct sway_renderer_proxy *proxy = calloc(1, sizeof(*proxy));
	if (proxy == NULL) {
		sway_log(SWAY_ERROR, "Failed to allocate NVIDIA renderer proxy");
		return renderer;
	}

	wlr_renderer_init(&proxy->base, &proxy_renderer_impl,
		renderer->render_buffer_caps);
	proxy->base.color_encodings = renderer->color_encodings;
	proxy->base.features = renderer->features;
	proxy->real = renderer;
	wl_list_init(&proxy->free_passes);

	proxy->real_lost.notify = proxy_handle_real_lost;
	wl_signal_add(&renderer->events.lost, &proxy->real_lost);

	sway_log(SWAY_INFO, "NVIDIA GLES2 renderer proxy enabled");
	return &proxy->base;
}
