#include <stdlib.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/allocator.h>
#include <wlr/render/interface.h>
#include <wlr/util/log.h>

#include "render/egl.h"
#include "render/fx_renderer/fx_renderer.h"

static void handle_buffer_destroy(struct wlr_addon *addon) {
	struct fx_framebuffer *buffer =
		wl_container_of(addon, buffer, addon);
	fx_framebuffer_destroy(buffer);
}

static const struct wlr_addon_interface buffer_addon_impl = {
	.name = "fx_framebuffer",
	.destroy = handle_buffer_destroy,
};

GLuint fx_framebuffer_get_fbo(struct fx_framebuffer *buffer) {
	if (buffer->external_only) {
		wlr_log(WLR_ERROR, "DMA-BUF format is external-only");
		return 0;
	}

	if (buffer->fbo) {
		return buffer->fbo;
	}

	push_fx_debug(buffer->renderer);

	if (buffer->renderer_owned) {
		// Render into the texture that blur passes sample, so both use one GL
		// object instead of separate renderbuffer and texture EGLImage siblings.
		if (!buffer->tex) {
			GLint prev_tex;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
			glGenTextures(1, &buffer->tex);
			glBindTexture(GL_TEXTURE_2D, buffer->tex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			buffer->renderer->procs.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D,
					buffer->image);
			glBindTexture(GL_TEXTURE_2D, prev_tex);
		}
	} else if (!buffer->rbo) {
		glGenRenderbuffers(1, &buffer->rbo);
		glBindRenderbuffer(GL_RENDERBUFFER, buffer->rbo);
		buffer->renderer->procs.glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER,
				buffer->image);
		glBindRenderbuffer(GL_RENDERBUFFER, 0);
	}

	glGenFramebuffers(1, &buffer->fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, buffer->fbo);
	if (buffer->renderer_owned) {
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
				GL_TEXTURE_2D, buffer->tex, 0);
	} else {
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
				GL_RENDERBUFFER, buffer->rbo);
	}
	GLenum fb_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

	// Init stencil buffer
	glGenRenderbuffers(1, &buffer->sb);
	glBindRenderbuffer(GL_RENDERBUFFER, buffer->sb);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8,
			buffer->buffer->width, buffer->buffer->height);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT,
			GL_RENDERBUFFER, buffer->sb);
	fb_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	if (fb_status != GL_FRAMEBUFFER_COMPLETE) {
		wlr_log(WLR_ERROR, "Failed to create FBO");
		glDeleteFramebuffers(1, &buffer->fbo);
		buffer->fbo = 0;
	}

	pop_fx_debug(buffer->renderer);

	return buffer->fbo;
}

void fx_framebuffer_get_or_create_custom(struct fx_renderer *renderer,
		struct wlr_allocator *allocator, int width, int height, bool has_alpha,
		struct fx_framebuffer **fx_framebuffer, bool *failed) {
	if (*failed) {
		return;
	}

	if (*fx_framebuffer != NULL) {
		struct wlr_buffer *wlr_buffer = (*fx_framebuffer)->buffer;
		if (wlr_buffer != NULL) {
			if (wlr_buffer->width == width && wlr_buffer->height == height) {
				return;
			}
			// Create a new wlr_buffer if it's null or if the output size has
			// changed
			wlr_buffer_drop(wlr_buffer);
		} else {
			fx_framebuffer_destroy(*fx_framebuffer);
		}
		*fx_framebuffer = NULL;
	}

	// Get the best supported DRM format (DMABUF if supported)
	const struct wlr_drm_format_set *texture_formats = wlr_renderer_get_texture_formats(
			&renderer->wlr_renderer, renderer->wlr_renderer.render_buffer_caps);
	const struct fx_pixel_format *pix_format =
		get_fx_format_from_gl(GL_RGBA, GL_UNSIGNED_BYTE, has_alpha);
	const struct wlr_drm_format *format = wlr_drm_format_set_get(texture_formats, pix_format->drm_format);
	if (format == NULL) {
		wlr_log(WLR_ERROR, "Failed to get a supported texture format while allocating buffer");
		*failed = true;
		return;
	}

	struct wlr_buffer *wlr_buffer = wlr_allocator_create_buffer(allocator, width, height, format);
	if (wlr_buffer == NULL) {
		wlr_log(WLR_ERROR, "Failed to allocate wlr_buffer");
		*failed = true;
		return;
	}

	*fx_framebuffer = fx_framebuffer_get_or_create(renderer, wlr_buffer);
	if (*fx_framebuffer == NULL) {
		wlr_log(WLR_ERROR, "Failed to allocate fx_buffer");
		wlr_buffer_drop(wlr_buffer);
		*failed = true;
		return;
	}
	(*fx_framebuffer)->renderer_owned = true;
	fx_framebuffer_get_fbo(*fx_framebuffer);
}

struct fx_framebuffer *fx_framebuffer_get_or_create(struct fx_renderer *renderer,
		struct wlr_buffer *wlr_buffer) {
	struct wlr_addon *addon =
		wlr_addon_find(&wlr_buffer->addons, renderer, &buffer_addon_impl);
	if (addon) {
		struct fx_framebuffer *buffer = wl_container_of(addon, buffer, addon);
		return buffer;
	}

	struct fx_framebuffer *buffer = calloc(1, sizeof(*buffer));
	if (buffer == NULL) {
		wlr_log_errno(WLR_ERROR, "Allocation failed");
		return NULL;
	}
	buffer->buffer = wlr_buffer;
	buffer->renderer = renderer;

	struct wlr_dmabuf_attributes dmabuf = {0};
	if (!wlr_buffer_get_dmabuf(wlr_buffer, &dmabuf)) {
		goto error_buffer;
	}

	buffer->image = wlr_egl_create_image_from_dmabuf(renderer->egl,
		&dmabuf, &buffer->external_only);
	if (buffer->image == EGL_NO_IMAGE_KHR) {
		goto error_buffer;
	}

	wlr_addon_init(&buffer->addon, &wlr_buffer->addons, renderer,
		&buffer_addon_impl);

	wl_list_insert(&renderer->buffers, &buffer->link);

	wlr_log(WLR_DEBUG, "Created GL FBO for buffer %dx%d",
		wlr_buffer->width, wlr_buffer->height);

	return buffer;

error_buffer:
	free(buffer);
	return NULL;
}

void fx_framebuffer_bind(struct fx_framebuffer *fx_buffer) {
	glBindFramebuffer(GL_FRAMEBUFFER, fx_framebuffer_get_fbo(fx_buffer));
}

void fx_framebuffer_destroy(struct fx_framebuffer *fx_buffer) {
	if (!fx_buffer) {
		wlr_log(WLR_ERROR, "Trying to destroy an already destroyed fx_framebuffer");
		return;
	}

	// Release the framebuffer
	wl_list_remove(&fx_buffer->link);
	wlr_addon_finish(&fx_buffer->addon);

	struct wlr_egl_context prev_ctx;
	wlr_egl_make_current(fx_buffer->renderer->egl, &prev_ctx);

	glDeleteFramebuffers(1, &fx_buffer->fbo);
	fx_buffer->fbo = -1;
	glDeleteRenderbuffers(1, &fx_buffer->rbo);
	fx_buffer->rbo = -1;
	glDeleteTextures(1, &fx_buffer->tex);
	fx_buffer->tex = -1;
	glDeleteRenderbuffers(1, &fx_buffer->sb);
	fx_buffer->sb = -1;

	wlr_egl_destroy_image(fx_buffer->renderer->egl, fx_buffer->image);

	wlr_egl_restore_context(&prev_ctx);

	free(fx_buffer);
}



#define FX_MAX_EFFECT_BUFFERS 16
#define FX_MAX_EFFECT_BUFFER_BYTES (128ull * 1024ull * 1024ull)

struct fx_framebuffer *fx_renderer_get_effect_buffer_slot(struct fx_renderer *renderer,
		struct wlr_allocator *allocator, int width, int height, int slot) {
	if (!renderer || !allocator || width <= 0 || height <= 0) {
		return NULL;
	}
	int count = 0;
	uint64_t total_bytes = 0;
	struct fx_effect_buffer *entry;
	wl_list_for_each(entry, &renderer->effect_buffers, link) {
		if (entry->slot == slot && entry->width == width &&
				entry->height == height && entry->fb) {
			wl_list_remove(&entry->link);
			wl_list_insert(&renderer->effect_buffers, &entry->link);
			return entry->fb;
		}
		count++;
		total_bytes += (uint64_t)entry->width * (uint64_t)entry->height * 4u;
	}
	uint64_t new_bytes = (uint64_t)width * (uint64_t)height * 4u;
	while (!wl_list_empty(&renderer->effect_buffers) &&
			(count >= FX_MAX_EFFECT_BUFFERS ||
			 total_bytes + new_bytes > FX_MAX_EFFECT_BUFFER_BYTES)) {
		entry = wl_container_of(renderer->effect_buffers.prev, entry, link);
		wl_list_remove(&entry->link);
		total_bytes -= (uint64_t)entry->width * (uint64_t)entry->height * 4u;
		count--;
		if (entry->fb) {
			wlr_buffer_drop(entry->fb->buffer);
		}
		free(entry);
	}
	entry = calloc(1, sizeof(*entry));
	if (!entry) {
		return NULL;
	}
	entry->width = width;
	entry->height = height;
	entry->slot = slot;
	bool failed = false;
	fx_framebuffer_get_or_create_custom(renderer, allocator, width, height,
		true, &entry->fb, &failed);
	if (failed || !entry->fb) {
		free(entry);
		return NULL;
	}
	wl_list_insert(&renderer->effect_buffers, &entry->link);
	return entry->fb;
}

struct fx_framebuffer *fx_renderer_get_effect_buffer(struct fx_renderer *renderer,
		struct wlr_allocator *allocator, int width, int height) {
	return fx_renderer_get_effect_buffer_slot(renderer, allocator, width, height, 0);
}

void fx_renderer_release_effect_buffer_slot(struct fx_renderer *renderer,
		int slot) {
	if (!renderer) {
		return;
	}
	struct fx_effect_buffer *entry, *tmp;
	wl_list_for_each_safe(entry, tmp, &renderer->effect_buffers, link) {
		if (entry->slot != slot) {
			continue;
		}
		wl_list_remove(&entry->link);
		if (entry->fb) {
			wlr_buffer_drop(entry->fb->buffer);
		}
		free(entry);
	}
}

void fx_renderer_effect_buffers_destroy(struct fx_renderer *renderer) {
	struct fx_effect_buffer *entry, *tmp;
	wl_list_for_each_safe(entry, tmp, &renderer->effect_buffers, link) {
		wl_list_remove(&entry->link);
		if (entry->fb) {
			wlr_buffer_drop(entry->fb->buffer);
		}
		free(entry);
	}
}
