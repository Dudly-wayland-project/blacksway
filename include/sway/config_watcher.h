#ifndef _SWAY_CONFIG_WATCHER_H
#define _SWAY_CONFIG_WATCHER_H

#include <stdbool.h>

/**
 * Start watching the active config file and its loaded includes for changes.
 * Returns false if file watching could not be initialized.
 */
bool sway_config_watcher_init(void);

/**
 * Rebuild the watch set from the current config chain. Call after a successful
 * reload so newly included files are watched and removed includes are dropped.
 */
void sway_config_watcher_refresh(void);

/**
 * Stop watching config files and release the inotify descriptor and timer.
 */
void sway_config_watcher_fini(void);

#endif
