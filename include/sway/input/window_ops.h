#ifndef _SWAY_INPUT_WINDOW_OPS_H
#define _SWAY_INPUT_WINDOW_OPS_H

#include <stdbool.h>
#include <stdint.h>

struct sway_container;
struct sway_cursor;
struct sway_node;
struct sway_seat;
struct wlr_box;

/**
 * Resolve a point inside a box into the outer-third resize edges used for
 * borderless floating resize and modifier+right-click resize. The central
 * ninth maps to no edges.
 */
uint32_t sway_mouse_resize_edges_for_point(const struct wlr_box *box,
		double lx, double ly);

/**
 * Sanitize tiled resize edges for the container's layout mode, dropping edges
 * that have no resizable boundary in that direction.
 */
uint32_t sway_mouse_sanitize_tiled_edges(struct sway_container *con,
		uint32_t edges);

/**
 * Resolve outer-third resize edges for a tiled container at a point.
 */
uint32_t sway_mouse_tiled_resize_edges_at(struct sway_container *con,
		double lx, double ly);

/**
 * Resolve outer-third resize edges for a floating container at a point.
 */
uint32_t sway_mouse_float_resize_edges_at(struct sway_container *con,
		double lx, double ly);

/**
 * Whether pressing in the center of this floating container starts a centered
 * resize instead of an edge resize.
 */
bool sway_mouse_resizes_from_center(struct sway_container *con);

/**
 * Hit test the visible edges (including the gap between tiles) of tiled
 * windows on the active workspace.
 */
bool sway_mouse_tiled_edge_at(struct sway_seat *seat, double lx, double ly,
		struct sway_container **out_con, uint32_t *out_edges);

/**
 * Return the xcursor name for a resize edge mask.
 */
const char *sway_mouse_resize_cursor_name(uint32_t edges, bool tiled);

void sway_mouse_update_cursor_image(struct sway_cursor *cursor,
		struct sway_node *node);

#endif
