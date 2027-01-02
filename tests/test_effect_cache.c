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

	blacksway_scene_node_destroy(&effect->tree.node);
	blacksway_scene_node_destroy(&tree->node);
	blacksway_scene_node_destroy(&scene->tree.node);
	return 0;
}
