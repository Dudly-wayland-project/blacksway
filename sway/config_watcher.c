#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include "sway/config.h"
#include "sway/config_watcher.h"
#include "sway/server.h"
#include "list.h"
#include "log.h"

/* Editors often truncate and rewrite a file in several steps, or save by
 * renaming a temporary file over the target. Batch a short burst of inotify
 * events before validating the new config. */
#define CONFIG_RELOAD_DEBOUNCE_MS 200
#define CONFIG_WATCH_MASK (IN_CLOSE_WRITE | IN_MODIFY | IN_ATTRIB | \
	IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | \
	IN_DELETE_SELF | IN_MOVE_SELF)

struct config_watch_dir {
	char *path;
	int wd;
	list_t *names; // char *
};

static struct wl_event_loop *watch_loop;
static struct wl_event_source *inotify_source;
static struct wl_event_source *reload_timer;
static int inotify_fd = -1;
static list_t *watch_dirs;

static void free_watch_dir(struct config_watch_dir *dir) {
	if (!dir) {
		return;
	}
	free(dir->path);
	list_free_items_and_destroy(dir->names);
	free(dir);
}

static void free_watch_dirs(list_t *dirs) {
	if (!dirs) {
		return;
	}
	for (int i = 0; i < dirs->length; ++i) {
		free_watch_dir(dirs->items[i]);
	}
	list_free(dirs);
}

static void close_inotify(void) {
	if (inotify_source) {
		wl_event_source_remove(inotify_source);
		inotify_source = NULL;
	}
	if (inotify_fd >= 0) {
		close(inotify_fd);
		inotify_fd = -1;
	}
	free_watch_dirs(watch_dirs);
	watch_dirs = NULL;
}

static int handle_inotify_event(int fd, uint32_t mask, void *data);

static struct config_watch_dir *find_watch_dir(list_t *dirs,
		const char *path) {
	for (int i = 0; i < dirs->length; ++i) {
		struct config_watch_dir *dir = dirs->items[i];
		if (strcmp(dir->path, path) == 0) {
			return dir;
		}
	}
	return NULL;
}

static struct config_watch_dir *add_watch_dir(list_t *dirs, int fd,
		const char *path) {
	struct config_watch_dir *dir = calloc(1, sizeof(*dir));
	if (!dir) {
		sway_log(SWAY_ERROR, "Unable to allocate config watch directory");
		return NULL;
	}
	dir->path = strdup(path);
	dir->names = create_list();
	if (!dir->path || !dir->names) {
		sway_log(SWAY_ERROR, "Unable to allocate config watch directory");
		free_watch_dir(dir);
		return NULL;
	}
	dir->wd = inotify_add_watch(fd, dir->path, CONFIG_WATCH_MASK);
	if (dir->wd < 0) {
		sway_log_errno(SWAY_ERROR, "Unable to watch config directory '%s'",
			dir->path);
		free_watch_dir(dir);
		return NULL;
	}
	list_add(dirs, dir);
	return dir;
}

static bool watch_dir_add_name(struct config_watch_dir *dir, const char *name) {
	for (int i = 0; i < dir->names->length; ++i) {
		if (strcmp(dir->names->items[i], name) == 0) {
			return true;
		}
	}
	char *copy = strdup(name);
	if (!copy) {
		sway_log(SWAY_ERROR, "Unable to allocate config watch name");
		return false;
	}
	list_add(dir->names, copy);
	return true;
}

static bool rebuild_watches(void) {
	if (!watch_loop) {
		return false;
	}
	close_inotify();
	if (reload_timer) {
		wl_event_source_timer_update(reload_timer, 0);
	}

	int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (fd < 0) {
		sway_log_errno(SWAY_ERROR, "Unable to initialize config watcher");
		return false;
	}
	list_t *dirs = create_list();
	if (!dirs) {
		sway_log(SWAY_ERROR, "Unable to allocate config watch list");
		close(fd);
		return false;
	}

	if (config && config->config_chain) {
		for (int i = 0; i < config->config_chain->length; ++i) {
			const char *config_path = config->config_chain->items[i];
			if (!config_path) {
				continue;
			}
			const char *slash = strrchr(config_path, '/');
			char *dir_path = NULL;
			const char *basename = NULL;
			if (!slash) {
				dir_path = strdup(".");
				basename = config_path;
			} else if (slash == config_path) {
				dir_path = strdup("/");
				basename = slash + 1;
			} else {
				dir_path = strndup(config_path,
					(size_t)(slash - config_path));
				basename = slash + 1;
			}
			if (!dir_path) {
				sway_log(SWAY_ERROR,
					"Unable to allocate config watch directory");
				close(fd);
				free_watch_dirs(dirs);
				return false;
			}
			if (!basename[0]) {
				free(dir_path);
				continue;
			}

			struct config_watch_dir *dir = find_watch_dir(dirs, dir_path);
			if (!dir) {
				dir = add_watch_dir(dirs, fd, dir_path);
			}
			free(dir_path);
			if (!dir) {
				continue;
			}
			if (!watch_dir_add_name(dir, basename)) {
				close(fd);
				free_watch_dirs(dirs);
				return false;
			}
		}
	}

	inotify_source = wl_event_loop_add_fd(watch_loop, fd, WL_EVENT_READABLE,
		handle_inotify_event, NULL);
	if (!inotify_source) {
		sway_log(SWAY_ERROR, "Unable to add config watcher event source");
		close(fd);
		free_watch_dirs(dirs);
		return false;
	}
	inotify_fd = fd;
	watch_dirs = dirs;
	return true;
}

static struct config_watch_dir *watch_dir_for_wd(int wd) {
	if (!watch_dirs) {
		return NULL;
	}
	for (int i = 0; i < watch_dirs->length; ++i) {
		struct config_watch_dir *dir = watch_dirs->items[i];
		if (dir->wd == wd) {
			return dir;
		}
	}
	return NULL;
}

static bool event_matches_watched_file(const struct inotify_event *event) {
	struct config_watch_dir *dir = watch_dir_for_wd(event->wd);
	if (!dir) {
		return false;
	}
	if (event->len == 0) {
		// Events about the watched directory itself (move/delete).
		return true;
	}
	for (int i = 0; i < dir->names->length; ++i) {
		const char *name = dir->names->items[i];
		if (strcmp(event->name, name) == 0) {
			return true;
		}
	}
	return false;
}

static void schedule_reload(void) {
	if (!reload_timer) {
		return;
	}
	wl_event_source_timer_update(reload_timer, CONFIG_RELOAD_DEBOUNCE_MS);
}

static int handle_inotify_event(int fd, uint32_t mask, void *data) {
	(void)data;
	if (!(mask & WL_EVENT_READABLE)) {
		return 0;
	}

	bool changed = false;
	union {
		max_align_t align;
		char bytes[4096];
	} buf;
	for (;;) {
		ssize_t len = read(fd, buf.bytes, sizeof(buf.bytes));
		if (len < 0) {
			if (errno == EINTR) {
				continue;
			}
			if (errno != EAGAIN && errno != EWOULDBLOCK) {
				sway_log_errno(SWAY_ERROR, "Config watcher read failed");
			}
			break;
		}
		if (len == 0) {
			break;
		}

		size_t offset = 0;
		while (offset + sizeof(struct inotify_event) <= (size_t)len) {
			struct inotify_event *event =
				(struct inotify_event *)(void *)(buf.bytes + offset);
			size_t event_size = sizeof(*event) + event->len;
			if (event_size > (size_t)len - offset) {
				break;
			}
			if (event->mask & IN_Q_OVERFLOW) {
				changed = true;
			} else if (!(event->mask & IN_IGNORED) &&
					event_matches_watched_file(event)) {
				changed = true;
			}
			offset += event_size;
		}
	}
	if (changed) {
		schedule_reload();
	}
	return 0;
}

static int handle_reload_timeout(void *data) {
	(void)data;
	if (!config || !config->active || config->reading ||
			config->validating) {
		return 0;
	}
	sway_log(SWAY_DEBUG, "Config file changed, reloading");
	if (!sway_config_reload_request()) {
		sway_log(SWAY_ERROR, "Config file changed but validation failed; "
			"keeping the current configuration");
	}
	return 0;
}

bool sway_config_watcher_init(void) {
	if (watch_loop) {
		return true;
	}
	if (!server.wl_event_loop) {
		return false;
	}
	watch_loop = server.wl_event_loop;
	if (!rebuild_watches()) {
		watch_loop = NULL;
		return false;
	}
	reload_timer = wl_event_loop_add_timer(watch_loop,
		handle_reload_timeout, NULL);
	if (!reload_timer) {
		sway_log(SWAY_ERROR, "Unable to create config reload timer");
		close_inotify();
		watch_loop = NULL;
		return false;
	}
	return true;
}

void sway_config_watcher_refresh(void) {
	if (!watch_loop) {
		return;
	}
	if (!rebuild_watches()) {
		sway_log(SWAY_ERROR, "Config watcher unavailable after reload");
		close_inotify();
	}
}

void sway_config_watcher_fini(void) {
	if (reload_timer) {
		wl_event_source_remove(reload_timer);
		reload_timer = NULL;
	}
	close_inotify();
	watch_loop = NULL;
}
