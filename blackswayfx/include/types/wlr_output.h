#ifndef TYPES_WLR_OUTPUT_H
#define TYPES_WLR_OUTPUT_H

#include <wlr/render/drm_format_set.h>
#include <wlr/types/wlr_output.h>

void output_pending_resolution(struct wlr_output *output,
	const struct wlr_output_state *state, int *width, int *height);
void output_state_get_buffer_src_box(const struct wlr_output_state *state,
	struct wlr_fbox *out);

const struct wlr_output_image_description *output_pending_image_description(
	struct wlr_output *output, const struct wlr_output_state *state);

#endif
