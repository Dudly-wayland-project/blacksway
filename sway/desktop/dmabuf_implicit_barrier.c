#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <wayland-server-core.h>
#include <wlr/render/dmabuf.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include "log.h"
#include "sway/config.h"
#include "sway/desktop/dmabuf_implicit_barrier.h"
#include "sway/renderer_proxy.h"
#include "sway/server.h"

struct sway_dmabuf_surface_watch {
	struct wl_list link; // sway_dmabuf_surface_watch.link
	struct wlr_surface *surface;
	struct wl_event_loop *event_loop;
	struct wl_list locks; // sway_dmabuf_fence_lock.link

	struct wl_listener client_commit;
	struct wl_listener destroy;
};

struct sway_dmabuf_fence_lock {
	struct wl_list link; // sway_dmabuf_surface_watch.locks
	struct sway_dmabuf_surface_watch *watch;
	struct wl_list plane_waits; // sway_dmabuf_plane_wait.link
	uint32_t seq;
};

struct sway_dmabuf_plane_wait {
	struct wl_list link; // sway_dmabuf_fence_lock.plane_waits
	struct sway_dmabuf_fence_lock *lock;
	struct wl_event_source *source;
};

static struct wl_listener new_surface_listener;
static struct wl_list watches;
static struct wl_event_loop *event_loop;
static bool initialized;
static bool logged_wait;

static bool sync_workaround_enabled(void) {
	return config == NULL || config->nvidia_sync_workaround;
}

static bool fence_is_signalled(int fd) {
	struct pollfd pfd = {
		.fd = fd,
		.events = POLLIN,
	};
	int ret;
	do {
		ret = poll(&pfd, 1, 0);
	} while (ret < 0 && errno == EINTR);
	// An fd that cannot be polled is treated as ready.
	return ret != 0;
}

static bool dmabuf_plane_is_distinct(const struct wlr_dmabuf_attributes *dmabuf,
		int index) {
	int fd = dmabuf->fd[index];
	if (fd < 0) {
		return false;
	}
	for (int i = 0; i < index; ++i) {
		if (dmabuf->fd[i] == fd) {
			return false;
		}
	}
	return true;
}

static void destroy_plane_wait(struct sway_dmabuf_plane_wait *wait) {
	if (wait->source != NULL) {
		wl_event_source_remove(wait->source);
	}
	wl_list_remove(&wait->link);
	free(wait);
}

static void destroy_fence_lock(struct sway_dmabuf_fence_lock *lock,
		bool unlock) {
	struct sway_dmabuf_surface_watch *watch = lock->watch;
	struct sway_dmabuf_plane_wait *wait, *tmp;
	wl_list_for_each_safe(wait, tmp, &lock->plane_waits, link) {
		destroy_plane_wait(wait);
	}
	wl_list_remove(&lock->link);
	uint32_t seq = lock->seq;
	free(lock);
	if (unlock) {
		wlr_surface_unlock_cached(watch->surface, seq);
	}
}

static void destroy_surface_watch(struct sway_dmabuf_surface_watch *watch,
		bool unlock) {
	wl_list_remove(&watch->client_commit.link);
	wl_list_remove(&watch->destroy.link);
	struct sway_dmabuf_fence_lock *lock, *tmp;
	wl_list_for_each_safe(lock, tmp, &watch->locks, link) {
		destroy_fence_lock(lock, unlock);
	}
	wl_list_remove(&watch->link);
	free(watch);
}

static int handle_plane_readable(int fd, uint32_t mask, void *data) {
	struct sway_dmabuf_plane_wait *wait = data;
	struct sway_dmabuf_fence_lock *lock = wait->lock;
	// A signalled DMA-BUF stays readable, so remove the level-triggered
	// source before the event loop reports it again.
	destroy_plane_wait(wait);

	if (!wl_list_empty(&lock->plane_waits)) {
		return 0;
	}

	struct sway_dmabuf_surface_watch *watch = lock->watch;
	struct wlr_surface *surface = watch->surface;
	uint32_t seq = lock->seq;
	wl_list_remove(&lock->link);
	free(lock);
	wlr_surface_unlock_cached(surface, seq);
	return 0;
}

static void handle_surface_client_commit(struct wl_listener *listener,
		void *data) {
	struct sway_dmabuf_surface_watch *watch =
		wl_container_of(listener, watch, client_commit);
	struct wlr_surface *surface = watch->surface;

	if (!sync_workaround_enabled()) {
		return;
	}
	if ((surface->pending.committed & WLR_SURFACE_STATE_BUFFER) == 0 ||
			surface->pending.buffer == NULL) {
		return;
	}
	// Clients using explicit synchronization manage their own fences.
	if (wlr_linux_drm_syncobj_v1_get_surface_state(surface) != NULL) {
		return;
	}

	struct wlr_dmabuf_attributes dmabuf = {0};
	if (!wlr_buffer_get_dmabuf(surface->pending.buffer, &dmabuf)) {
		return;
	}

	struct sway_dmabuf_fence_lock *lock = NULL;
	for (int i = 0; i < dmabuf.n_planes; ++i) {
		if (!dmabuf_plane_is_distinct(&dmabuf, i)) {
			continue;
		}
		int fd = dmabuf.fd[i];
		if (fence_is_signalled(fd)) {
			continue;
		}

		if (lock == NULL) {
			lock = calloc(1, sizeof(*lock));
			if (lock == NULL) {
				return;
			}
			lock->watch = watch;
			wl_list_init(&lock->plane_waits);
		}

		struct sway_dmabuf_plane_wait *wait = calloc(1, sizeof(*wait));
		if (wait == NULL) {
			continue;
		}
		wait->lock = lock;
		wait->source = wl_event_loop_add_fd(watch->event_loop, fd,
			WL_EVENT_READABLE, handle_plane_readable, wait);
		if (wait->source == NULL) {
			free(wait);
			continue;
		}
		wl_list_insert(&lock->plane_waits, &wait->link);
	}

	if (lock == NULL) {
		return;
	}
	if (wl_list_empty(&lock->plane_waits)) {
		free(lock);
		return;
	}

	if (!logged_wait) {
		logged_wait = true;
		sway_log(SWAY_INFO, "NVIDIA implicit DMA-BUF barrier: waiting for "
			"client buffer fences");
	}
	lock->seq = wlr_surface_lock_pending(surface);
	wl_list_insert(&watch->locks, &lock->link);
}

static void handle_surface_destroy(struct wl_listener *listener, void *data) {
	struct sway_dmabuf_surface_watch *watch =
		wl_container_of(listener, watch, destroy);
	// The surface and its cached states are being destroyed; only cancel the
	// fence waits. Unlocking here could apply cached states during teardown.
	destroy_surface_watch(watch, false);
}

static void handle_new_surface(struct wl_listener *listener, void *data) {
	struct wlr_surface *surface = data;
	struct sway_dmabuf_surface_watch *watch = calloc(1, sizeof(*watch));
	if (watch == NULL) {
		return;
	}
	watch->surface = surface;
	watch->event_loop = event_loop;
	wl_list_init(&watch->locks);
	wl_list_insert(&watches, &watch->link);

	watch->client_commit.notify = handle_surface_client_commit;
	wl_signal_add(&surface->events.client_commit, &watch->client_commit);
	watch->destroy.notify = handle_surface_destroy;
	wl_signal_add(&surface->events.destroy, &watch->destroy);
}

void sway_dmabuf_implicit_barrier_init(struct sway_server *server) {
	if (initialized) {
		return;
	}
	if (!sway_renderer_is_nvidia(server->renderer)) {
		return;
	}

	wl_list_init(&watches);
	event_loop = server->wl_event_loop;
	new_surface_listener.notify = handle_new_surface;
	wl_signal_add(&server->compositor->events.new_surface,
		&new_surface_listener);
	initialized = true;

	sway_log(SWAY_INFO, "NVIDIA implicit DMA-BUF synchronization barrier enabled");
}

void sway_dmabuf_implicit_barrier_fini(void) {
	if (!initialized) {
		return;
	}
	wl_list_remove(&new_surface_listener.link);

	struct sway_dmabuf_surface_watch *watch, *tmp;
	wl_list_for_each_safe(watch, tmp, &watches, link) {
		destroy_surface_watch(watch, false);
	}
	initialized = false;
}
