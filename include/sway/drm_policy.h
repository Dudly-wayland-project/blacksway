#ifndef _SWAY_DRM_POLICY_H
#define _SWAY_DRM_POLICY_H

#include <stdbool.h>
#include <wayland-server-core.h>

struct wlr_backend;
struct wlr_session;

/**
 * Creates the backend for sway, applying the optional native-session DRM
 * device exclusion policy configured through the environment.
 */
struct wlr_backend *sway_backend_autocreate(struct wl_event_loop *loop,
		struct wlr_session **session_ptr);

/**
 * Starts the backend. Used together with sway_backend_autocreate() so
 * hotplugged DRM devices can be started when the main backend is running.
 */
bool sway_backend_start(struct wlr_backend *backend);

#endif
