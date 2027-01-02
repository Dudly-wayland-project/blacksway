#ifndef TYPES_BLACKSWAY_SCENE_H
#define TYPES_BLACKSWAY_SCENE_H

#include <blackswayfx/types/blacksway_scene.h>

struct blacksway_scene *scene_node_get_root(struct blacksway_scene_node *node);

void scene_node_get_size(struct blacksway_scene_node *node, int *width, int *height);

void scene_surface_set_clip(struct blacksway_scene_surface *surface, struct wlr_box *clip);
void scene_surface_set_scale(struct blacksway_scene_surface *surface, double scale);

#endif
