#include <assert.h>
#include <string.h>
#include <blackswayfx/types/blacksway_scene.h>

static void set_all_valid(struct blacksway_scene_effect *effect, bool valid) {
	for (size_t i = 0;
			i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
		effect->capture_caches[i].valid = valid;
	}
}

static void assert_all_valid(struct blacksway_scene_effect *effect,
		bool valid) {
	for (size_t i = 0;
			i < BLACKSWAY_SCENE_EFFECT_CAPTURE_CACHE_SLOTS; i++) {
		assert(effect->capture_caches[i].valid == valid);
	}
}

int main(void) {
	struct blacksway_scene *scene = blacksway_scene_create();
	assert(scene != NULL);
	struct blacksway_scene_tree *tree =
		blacksway_scene_tree_create(&scene->tree);
	assert(tree != NULL);
	struct blacksway_scene_effect *effect =
		blacksway_scene_effect_create(tree, 100, 100);
	assert(effect != NULL);
	struct blacksway_scene_rect *rect = blacksway_scene_rect_create(
		&effect->tree, 100, 100, (float[4]){1, 1, 1, 1});
	assert(rect != NULL);

	// A child content/layout update invalidates every scale entry.
	set_all_valid(effect, true);
	blacksway_scene_rect_set_size(rect, 120, 120);
	assert_all_valid(effect, false);

	// Animation geometry changes do not invalidate the cached content.
	set_all_valid(effect, true);
	struct blacksway_scene_animation animation = {
		.active = true,
		.opacity = 1.0f,
		.scale_x = 1.0f,
		.scale_y = 1.0f,
	};
	blacksway_scene_effect_set_animation(effect, &animation);
	assert_all_valid(effect, true);

	// Ending the animation drops cache validity.
	blacksway_scene_effect_set_animation(effect, NULL);
	assert_all_valid(effect, false);

	// Explicit effect invalidation drops every entry.
	set_all_valid(effect, true);
	blacksway_scene_effect_invalidate(effect);
	assert_all_valid(effect, false);

	struct blacksway_scene_blur *blur =
		blacksway_scene_blur_create(tree, 100, 100);
	assert(blur != NULL);
	pixman_region32_t region;
	pixman_region32_init_rect(&region, 10, 20, 50, 30);
	blacksway_scene_blur_set_region(blur, &region);
	assert(blur->region_set);
	int nrects = 0;
	const pixman_box32_t *rects = pixman_region32_rectangles(
		&blur->region, &nrects);
	assert(nrects == 1 && rects[0].x1 == 10 && rects[0].y1 == 20 &&
		rects[0].x2 == 60 && rects[0].y2 == 50);
	pixman_region32_fini(&region);
	blacksway_scene_blur_set_region(blur, NULL);
	assert(!blur->region_set);

	blacksway_scene_node_destroy(&blur->node);
	blacksway_scene_node_destroy(&effect->tree.node);
	blacksway_scene_node_destroy(&tree->node);
	blacksway_scene_node_destroy(&scene->tree.node);
	return 0;
}
