#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <wlr/backend.h>
#include <wlr/backend/multi.h>
#include <wlr/backend/session.h>
#include <wlr/config.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include "log.h"
#include "sway/drm_policy.h"
#include "util.h"

#if WLR_HAS_DRM_BACKEND
#include <wlr/backend/drm.h>
#endif
#if WLR_HAS_LIBINPUT_BACKEND
#include <wlr/backend/libinput.h>
#endif

#define SESSION_ACTIVE_TIMEOUT_MS 10000

struct ignored_list {
	char **items;
	size_t len;
};

struct sway_drm_monitor {
	struct wlr_backend *multi;
	struct wlr_backend *primary;
	struct wlr_session *session;
	bool started;

	struct wl_listener add_card;
	struct wl_listener session_destroy;
	struct wl_listener primary_destroy;
	struct wl_listener multi_destroy;
};

static struct ignored_list ignored_pci;
static struct ignored_list ignored_devices;
static struct sway_drm_monitor *monitor;

static int64_t monotonic_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void ignored_list_clear(struct ignored_list *list) {
	for (size_t i = 0; i < list->len; ++i) {
		free(list->items[i]);
	}
	free(list->items);
	list->items = NULL;
	list->len = 0;
}

static char *trim_whitespace(char *value) {
	while (isspace((unsigned char)*value)) {
		value++;
	}
	char *end = value + strlen(value);
	while (end > value && isspace((unsigned char)end[-1])) {
		end--;
	}
	*end = '\0';
	return value;
}

static void parse_ignored_list(const char *value, struct ignored_list *list,
		bool lowercase) {
	if (value == NULL || *value == '\0') {
		return;
	}
	char *copy = strdup(value);
	if (copy == NULL) {
		return;
	}

	char *saveptr;
	for (char *token = strtok_r(copy, ",", &saveptr); token != NULL;
			token = strtok_r(NULL, ",", &saveptr)) {
		token = trim_whitespace(token);
		if (*token == '\0') {
			continue;
		}
		if (lowercase) {
			for (char *c = token; *c != '\0'; ++c) {
				*c = (char)tolower((unsigned char)*c);
			}
		}
		char **items = realloc(list->items,
			(list->len + 1) * sizeof(list->items[0]));
		if (items == NULL) {
			continue;
		}
		list->items = items;
		list->items[list->len] = strdup(token);
		if (list->items[list->len] == NULL) {
			continue;
		}
		list->len++;
	}
	free(copy);
}

static bool policy_requested(void) {
	const char *pci = getenv("SWAY_DRM_IGNORED_PCI_ADDRESSES");
	const char *devices = getenv("SWAY_DRM_IGNORED_DEVICES");
	return (pci != NULL && *pci != '\0') ||
		(devices != NULL && *devices != '\0');
}

static void format_pci_address(const drmDevice *device, char *buf,
		size_t buf_len) {
	buf[0] = '\0';
	if (device->bustype != DRM_BUS_PCI || device->businfo.pci == NULL) {
		return;
	}
	const drmPciBusInfo *pci = device->businfo.pci;
	snprintf(buf, buf_len, "%04x:%02x:%02x.%x",
		pci->domain, pci->bus, pci->dev, pci->func);
}

static bool list_contains(const struct ignored_list *list, const char *value) {
	for (size_t i = 0; i < list->len; ++i) {
		if (strcasecmp(list->items[i], value) == 0) {
			return true;
		}
	}
	return false;
}

static bool path_matches_ignored_device(const char *path) {
	struct stat candidate;
	if (stat(path, &candidate) != 0) {
		return false;
	}
	for (size_t i = 0; i < ignored_devices.len; ++i) {
		struct stat ignored;
		if (stat(ignored_devices.items[i], &ignored) == 0 &&
				ignored.st_rdev == candidate.st_rdev) {
			return true;
		}
	}
	return false;
}

static bool drm_device_is_ignored(const drmDevice *device,
		const char *preferred_path) {
	char pci[32];
	format_pci_address(device, pci, sizeof(pci));
	if (pci[0] != '\0' && list_contains(&ignored_pci, pci)) {
		sway_log(SWAY_INFO, "Ignoring DRM device %s (matched PCI %s)",
			preferred_path, pci);
		return true;
	}

	for (int node = 0; node < DRM_NODE_MAX; ++node) {
		if (!(device->available_nodes & (1 << node)) ||
				device->nodes[node] == NULL) {
			continue;
		}
		if (path_matches_ignored_device(device->nodes[node])) {
			sway_log(SWAY_INFO, "Ignoring DRM device %s (matched ignored "
				"device path)", preferred_path);
			return true;
		}
	}
	return false;
}

#if WLR_HAS_DRM_BACKEND && WLR_HAS_SESSION
static bool env_bool_enabled(const char *name) {
	const char *value = getenv(name);
	return value != NULL && parse_boolean(value, false);
}

static bool wait_for_active_session(struct wlr_session *session) {
	if (session->active) {
		return true;
	}

	sway_log(SWAY_INFO, "Waiting for the session to become active");
	int64_t started_at = monotonic_ms();
	int64_t deadline = started_at + SESSION_ACTIVE_TIMEOUT_MS;
	while (session != NULL && !session->active) {
		int64_t remaining = deadline - monotonic_ms();
		if (remaining <= 0) {
			break;
		}
		if (wl_event_loop_dispatch(session->event_loop,
				(int)remaining) < 0) {
			sway_log(SWAY_ERROR, "Failed while waiting for the session");
			return false;
		}
	}
	if (!session->active) {
		sway_log(SWAY_ERROR, "Timeout waiting for the session to become active");
		return false;
	}
	return true;
}

static struct wlr_backend *create_drm_backend(struct wlr_session *session,
		struct wlr_backend *parent, const char *path, const char *pci) {
	struct stat st;
	if (stat(path, &st) != 0) {
		sway_log(SWAY_ERROR, "Failed to stat DRM device %s", path);
		return NULL;
	}

	struct wlr_device *device = wlr_session_open_file(session, path);
	if (device == NULL) {
		return NULL;
	}
	if (device->dev != st.st_rdev) {
		sway_log(SWAY_INFO, "DRM device %s changed identity while opening; "
			"skipping it", path);
		wlr_session_close_file(session, device);
		return NULL;
	}
	if (!drmIsKMS(device->fd)) {
		sway_log(SWAY_INFO, "Ignoring DRM device %s: not a KMS device", path);
		wlr_session_close_file(session, device);
		return NULL;
	}

	struct wlr_backend *backend = wlr_drm_backend_create(session, device, parent);
	if (backend == NULL) {
		sway_log(SWAY_ERROR, "Failed to create DRM backend for %s", path);
		return NULL;
	}

	if (pci != NULL && pci[0] != '\0') {
		sway_log(SWAY_INFO, "Using DRM device %s (PCI %s)", path, pci);
	} else {
		sway_log(SWAY_INFO, "Using DRM device %s", path);
	}
	return backend;
}

static bool is_boot_vga(const char *card_node) {
	const char *base = strrchr(card_node, '/');
	base = base != NULL ? base + 1 : card_node;
	char path[PATH_MAX];
	int ret = snprintf(path, sizeof(path), "/sys/class/drm/%s/device/boot_vga",
		base);
	if (ret < 0 || (size_t)ret >= sizeof(path)) {
		return false;
	}

	FILE *f = fopen(path, "r");
	if (f == NULL) {
		return false;
	}
	int value = 0;
	if (fscanf(f, "%d", &value) != 1) {
		value = 0;
	}
	fclose(f);
	return value == 1;
}

static drmDevicePtr find_drm_device_for_path(const char *path) {
	struct stat st;
	if (stat(path, &st) != 0) {
		return NULL;
	}
	drmDevicePtr device = NULL;
	if (drmGetDeviceFromDevId(st.st_rdev, 0, &device) != 0) {
		return NULL;
	}
	return device;
}

static struct wlr_backend *add_initial_drm_backends(struct wlr_backend *multi,
		struct wlr_session *session, struct wlr_backend **primary_out) {
	int count = drmGetDevices2(0, NULL, 0);
	if (count < 0) {
		sway_log(SWAY_ERROR, "drmGetDevices2 failed: %s",
			strerror(-count));
		return NULL;
	}
	if (count == 0) {
		sway_log(SWAY_ERROR, "No DRM devices found");
		return NULL;
	}

	drmDevicePtr *devices = calloc((size_t)count, sizeof(devices[0]));
	if (devices == NULL) {
		return NULL;
	}
	count = drmGetDevices2(0, devices, count);
	if (count < 0) {
		sway_log(SWAY_ERROR, "drmGetDevices2 failed: %s", strerror(-count));
		free(devices);
		return NULL;
	}

	struct wlr_backend *primary = NULL;
	bool any_allowed = false;
	// Prefer the boot GPU as primary, like wlroots does.
	for (int pass = 0; pass < 2; ++pass) {
		bool want_boot_vga = pass == 0;
		for (int i = 0; i < count; ++i) {
			drmDevicePtr device = devices[i];
			if (!(device->available_nodes & (1 << DRM_NODE_PRIMARY)) ||
					device->nodes[DRM_NODE_PRIMARY] == NULL) {
				continue;
			}
			const char *path = device->nodes[DRM_NODE_PRIMARY];
			if (is_boot_vga(path) != want_boot_vga) {
				continue;
			}

			char pci[32];
			format_pci_address(device, pci, sizeof(pci));
			if (drm_device_is_ignored(device, path)) {
				continue;
			}
			any_allowed = true;

			struct wlr_backend *drm =
				create_drm_backend(session, primary, path, pci);
			if (drm == NULL) {
				continue;
			}
			if (!wlr_multi_backend_add(multi, drm)) {
				sway_log(SWAY_ERROR, "Failed to add DRM backend for %s",
					path);
				wlr_backend_destroy(drm);
				continue;
			}
			if (primary == NULL) {
				primary = drm;
			}
		}
	}

	if (primary == NULL) {
		if (!any_allowed) {
			sway_log(SWAY_ERROR, "All DRM devices are ignored by the "
				"configured DRM device policy");
		} else {
			sway_log(SWAY_ERROR, "Could not create a backend on any "
				"allowed DRM device");
		}
	}
	*primary_out = primary;

	for (int i = 0; i < count; ++i) {
		drmFreeDevice(&devices[i]);
	}
	free(devices);
	return primary;
}

static void monitor_destroy(struct sway_drm_monitor *drm_monitor) {
	if (drm_monitor == NULL) {
		return;
	}
	wl_list_remove(&drm_monitor->add_card.link);
	wl_list_remove(&drm_monitor->session_destroy.link);
	wl_list_remove(&drm_monitor->primary_destroy.link);
	wl_list_remove(&drm_monitor->multi_destroy.link);
	if (monitor == drm_monitor) {
		monitor = NULL;
	}
	free(drm_monitor);
	ignored_list_clear(&ignored_pci);
	ignored_list_clear(&ignored_devices);
}

static void handle_multi_destroy(struct wl_listener *listener, void *data) {
	struct sway_drm_monitor *drm_monitor =
		wl_container_of(listener, drm_monitor, multi_destroy);
	monitor_destroy(drm_monitor);
}

static void handle_primary_destroy(struct wl_listener *listener, void *data) {
	struct sway_drm_monitor *drm_monitor =
		wl_container_of(listener, drm_monitor, primary_destroy);
	wlr_backend_destroy(drm_monitor->multi);
}

static void handle_session_destroy(struct wl_listener *listener, void *data) {
	struct sway_drm_monitor *drm_monitor =
		wl_container_of(listener, drm_monitor, session_destroy);
	monitor_destroy(drm_monitor);
}

static void handle_add_drm_card(struct wl_listener *listener, void *data) {
	struct sway_drm_monitor *drm_monitor =
		wl_container_of(listener, drm_monitor, add_card);
	struct wlr_session_add_event *event = data;
	if (event == NULL || event->path == NULL) {
		return;
	}

	drmDevicePtr device = find_drm_device_for_path(event->path);
	if (device == NULL) {
		sway_log(SWAY_INFO, "Ignoring DRM add event for %s: unable to "
			"identify the device", event->path);
		return;
	}
	bool ignored = drm_device_is_ignored(device, event->path);
	drmFreeDevice(&device);
	if (ignored) {
		return;
	}

	char pci[32];
	pci[0] = '\0';
	device = find_drm_device_for_path(event->path);
	if (device != NULL) {
		format_pci_address(device, pci, sizeof(pci));
		drmFreeDevice(&device);
	}

	struct wlr_backend *drm = create_drm_backend(drm_monitor->session,
		drm_monitor->primary, event->path, pci);
	if (drm == NULL) {
		return;
	}
	if (!wlr_multi_backend_add(drm_monitor->multi, drm)) {
		sway_log(SWAY_ERROR, "Failed to add hotplugged DRM backend %s",
			event->path);
		wlr_backend_destroy(drm);
		return;
	}
	if (drm_monitor->started && !wlr_backend_start(drm)) {
		sway_log(SWAY_ERROR, "Failed to start hotplugged DRM backend %s",
			event->path);
		wlr_backend_destroy(drm);
	}
}

static struct sway_drm_monitor *monitor_create(struct wlr_backend *multi,
		struct wlr_backend *primary, struct wlr_session *session) {
	struct sway_drm_monitor *drm_monitor = calloc(1, sizeof(*drm_monitor));
	if (drm_monitor == NULL) {
		return NULL;
	}
	drm_monitor->multi = multi;
	drm_monitor->primary = primary;
	drm_monitor->session = session;

	drm_monitor->add_card.notify = handle_add_drm_card;
	wl_signal_add(&session->events.add_drm_card, &drm_monitor->add_card);
	drm_monitor->session_destroy.notify = handle_session_destroy;
	wl_signal_add(&session->events.destroy, &drm_monitor->session_destroy);
	drm_monitor->primary_destroy.notify = handle_primary_destroy;
	wl_signal_add(&primary->events.destroy, &drm_monitor->primary_destroy);
	drm_monitor->multi_destroy.notify = handle_multi_destroy;
	wl_signal_add(&multi->events.destroy, &drm_monitor->multi_destroy);
	return drm_monitor;
}

enum backend_env_result {
	BACKEND_ENV_INACTIVE,
	BACKEND_ENV_NATIVE,
	BACKEND_ENV_UNSUPPORTED,
};

struct backend_env {
	bool create_drm;
	bool create_libinput;
	bool libinput_first;
};

static enum backend_env_result parse_backend_env(struct backend_env *env) {
	memset(env, 0, sizeof(*env));

	const char *names = getenv("WLR_BACKENDS");
	if (names == NULL) {
		if (getenv("WAYLAND_DISPLAY") != NULL ||
				getenv("WAYLAND_SOCKET") != NULL ||
				getenv("DISPLAY") != NULL) {
			return BACKEND_ENV_INACTIVE;
		}
		env->create_drm = true;
		env->create_libinput = true;
		env->libinput_first = true;
		return BACKEND_ENV_NATIVE;
	}

	bool drm_seen = false;
	bool libinput_seen = false;
	bool supported = true;
	char *copy = strdup(names);
	if (copy == NULL) {
		return BACKEND_ENV_UNSUPPORTED;
	}

	char *saveptr;
	for (char *name = strtok_r(copy, ",", &saveptr); name != NULL;
			name = strtok_r(NULL, ",", &saveptr)) {
		name = trim_whitespace(name);
		if (*name == '\0') {
			continue;
		}
		if (strcmp(name, "drm") == 0 && !drm_seen) {
			drm_seen = true;
		} else if (strcmp(name, "libinput") == 0 && !libinput_seen) {
			libinput_seen = true;
			if (!drm_seen) {
				env->libinput_first = true;
			}
		} else {
			supported = false;
		}
	}
	free(copy);

	if (!drm_seen) {
		return BACKEND_ENV_INACTIVE;
	}
	if (!supported) {
		return BACKEND_ENV_UNSUPPORTED;
	}
	env->create_drm = true;
	env->create_libinput = libinput_seen;
	return BACKEND_ENV_NATIVE;
}

static bool create_libinput_backend(struct wlr_backend *multi,
		struct wlr_session *session) {
#if WLR_HAS_LIBINPUT_BACKEND
	struct wlr_backend *libinput = wlr_libinput_backend_create(session);
	if (libinput != NULL) {
		if (!wlr_multi_backend_add(multi, libinput)) {
			sway_log(SWAY_ERROR, "Failed to add libinput backend");
			wlr_backend_destroy(libinput);
			return false;
		}
		return true;
	}
	if (env_bool_enabled("WLR_LIBINPUT_NO_DEVICES")) {
		sway_log(SWAY_INFO, "WLR_LIBINPUT_NO_DEVICES is set, starting "
			"without the libinput backend");
		return true;
	}
	sway_log(SWAY_ERROR, "Failed to start the libinput backend");
	sway_log(SWAY_ERROR, "Set WLR_LIBINPUT_NO_DEVICES=1 to skip libinput");
	return false;
#else
	sway_log(SWAY_ERROR, "Cannot create libinput backend: disabled at "
		"compile-time");
	return false;
#endif
}

static struct wlr_backend *create_filtered_backend(struct wl_event_loop *loop,
		const struct backend_env *env, struct wlr_session **session_ptr) {
	struct wlr_backend *multi = wlr_multi_backend_create(loop);
	if (multi == NULL) {
		sway_log(SWAY_ERROR, "Failed to create multi backend");
		ignored_list_clear(&ignored_pci);
		ignored_list_clear(&ignored_devices);
		return NULL;
	}

	struct wlr_session *session = wlr_session_create(loop);
	if (session == NULL) {
		sway_log(SWAY_ERROR, "Failed to create a native session");
		wlr_backend_destroy(multi);
		ignored_list_clear(&ignored_pci);
		ignored_list_clear(&ignored_devices);
		return NULL;
	}
	if (!wait_for_active_session(session)) {
		wlr_backend_destroy(multi);
		wlr_session_destroy(session);
		ignored_list_clear(&ignored_pci);
		ignored_list_clear(&ignored_devices);
		return NULL;
	}

	if (env->create_libinput && env->libinput_first) {
		if (!create_libinput_backend(multi, session)) {
			wlr_backend_destroy(multi);
			wlr_session_destroy(session);
			ignored_list_clear(&ignored_pci);
			ignored_list_clear(&ignored_devices);
			return NULL;
		}
	}

	struct wlr_backend *primary = NULL;
	if (env->create_drm) {
		if (add_initial_drm_backends(multi, session, &primary) == NULL) {
			wlr_backend_destroy(multi);
			wlr_session_destroy(session);
			ignored_list_clear(&ignored_pci);
			ignored_list_clear(&ignored_devices);
			return NULL;
		}
	}

	if (env->create_libinput && !env->libinput_first) {
		if (!create_libinput_backend(multi, session)) {
			wlr_backend_destroy(multi);
			wlr_session_destroy(session);
			ignored_list_clear(&ignored_pci);
			ignored_list_clear(&ignored_devices);
			return NULL;
		}
	}

	if (primary != NULL) {
		monitor = monitor_create(multi, primary, session);
		if (monitor == NULL) {
			sway_log(SWAY_ERROR, "Failed to create DRM monitor");
			wlr_backend_destroy(multi);
			wlr_session_destroy(session);
			ignored_list_clear(&ignored_pci);
			ignored_list_clear(&ignored_devices);
			return NULL;
		}
	}

	if (session_ptr != NULL) {
		*session_ptr = session;
	}
	return multi;
}
#endif

struct wlr_backend *sway_backend_autocreate(struct wl_event_loop *loop,
		struct wlr_session **session_ptr) {
	if (session_ptr != NULL) {
		*session_ptr = NULL;
	}
	if (!policy_requested()) {
		return wlr_backend_autocreate(loop, session_ptr);
	}

#if WLR_HAS_DRM_BACKEND && WLR_HAS_SESSION
	struct backend_env env;
	enum backend_env_result result = parse_backend_env(&env);
	if (result == BACKEND_ENV_INACTIVE) {
		sway_log(SWAY_INFO, "DRM device exclusion is inactive because the "
			"selected backend is not a native DRM session");
		return wlr_backend_autocreate(loop, session_ptr);
	}
	if (result == BACKEND_ENV_UNSUPPORTED) {
		sway_log(SWAY_ERROR, "DRM device exclusion only supports native "
			"sessions with WLR_BACKENDS=drm (optionally with libinput)");
		return NULL;
	}

	if (getenv("WLR_DRM_DEVICES") != NULL) {
		sway_log(SWAY_ERROR, "Ignoring WLR_DRM_DEVICES because "
			"SWAY_DRM_IGNORED_PCI_ADDRESSES or SWAY_DRM_IGNORED_DEVICES "
			"is set");
	}

	ignored_list_clear(&ignored_pci);
	ignored_list_clear(&ignored_devices);
	parse_ignored_list(getenv("SWAY_DRM_IGNORED_PCI_ADDRESSES"),
		&ignored_pci, true);
	parse_ignored_list(getenv("SWAY_DRM_IGNORED_DEVICES"),
		&ignored_devices, false);

	if (ignored_pci.len == 0 && ignored_devices.len == 0) {
		sway_log(SWAY_INFO, "DRM device exclusion list is empty; using "
			"automatic backend discovery");
		return wlr_backend_autocreate(loop, session_ptr);
	}

	sway_log(SWAY_INFO, "Native DRM device exclusion active "
		"(%zu PCI address(es), %zu device path(s))",
		ignored_pci.len, ignored_devices.len);
	return create_filtered_backend(loop, &env, session_ptr);
#else
	sway_log(SWAY_ERROR, "DRM device exclusion requires the wlroots DRM "
		"backend and session support");
	return NULL;
#endif
}

bool sway_backend_start(struct wlr_backend *backend) {
	bool ok = wlr_backend_start(backend);
#if WLR_HAS_DRM_BACKEND && WLR_HAS_SESSION
	if (ok && monitor != NULL && monitor->multi == backend) {
		monitor->started = true;
	}
#endif
	return ok;
}
