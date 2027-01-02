#ifndef _SWAY_TREE_MAXIMIZE_H
#define _SWAY_TREE_MAXIMIZE_H

#include <stdbool.h>

struct sway_container;
struct sway_workspace;
struct wlr_box;

/**
 * Whether the actual maximize target for this container (floating ancestor,
 * focused leaf, or scrolling column) is currently maximized.
 */
bool container_is_maximized_target(struct sway_container *con);

/**
 * Maximize, unmaximize or toggle (based on the current state) a container.
 * Floating containers maximize to the workspace tiling area, scrolling
 * containers maximize their top-level column, and classic/dwindle/master
 * containers cover the workspace tiling area. Fullscreen and scratchpad
 * windows are left untouched. Returns false only when the target cannot be
 * maximized at all.
 */
bool container_set_maximized(struct sway_container *con, bool maximize);

/**
 * Remove all tiled maximize state from a workspace. Used when its layout mode
 * changes, where restored scrolling extents are no longer meaningful.
 */
void container_clear_workspace_maximized(struct sway_workspace *ws);

/**
 * Clear a classic/dwindle/master tile cover if focus moves to another tiled
 * window. Floating focus, workspace focus and ancestors of the covering tile
 * keep it active.
 */
void container_clear_tile_cover_for_focus(struct sway_workspace *ws,
		struct sway_container *target);

/**
 * Refit a maximized floating container to its workspace's current tiling area.
 * Called from arrange_workspace after gaps and struts have been applied.
 */
void container_refit_maximized_floating(struct sway_container *con);

/**
 * Transform a maximized floating container's restore box along with workspace
 * geometry changes.
 */
void container_transform_maximize_restore(struct sway_container *con,
		struct wlr_box *old, struct wlr_box *new);

/**
 * Restore a maximized tile before an interactive move. If `con` is in a
 * full-width scrolling column, only the column's extent is restored. Returns
 * true when a maximize state was cleared and the workspace was re-arranged so
 * pending tile boxes can be used for the drag.
 */
bool container_restore_maximized_for_move(struct sway_container *con);

/**
 * Restore a maximized tile or column before an interactive resize. Returns true
 * when state was cleared and the workspace was re-arranged.
 */
bool container_restore_maximized_for_resize(struct sway_container *con);

/**
 * Unmaximize a maximized floating container without re-arranging it. Returns
 * true when a state was cleared. Used by pointer move/resize, which need to
 * capture the restored box synchronously.
 */
bool container_restore_maximized_floating(struct sway_container *con);

/**
 * Lifecycle hooks used by container.c, workspace.c and scrolling layout edits.
 */
void container_detach_maximize_cleanup(struct sway_container *child);
void container_replace_maximize_cleanup(struct sway_container *container,
		struct sway_container *replacement);
void container_clear_classic_maximized_workspace(struct sway_workspace *ws);
void container_clear_scrolling_maximized(struct sway_container *column,
		bool restore_extent);
void container_transfer_scrolling_maximized(struct sway_container *from,
		struct sway_container *to);
void container_sync_scrolling_maximized(struct sway_container *column);

/**
 * Remove maximize state from the container's maximize target regardless of
 * fullscreen/scratchpad guards. Returns true when a state was cleared.
 */
bool container_clear_maximized(struct sway_container *con);

#endif
