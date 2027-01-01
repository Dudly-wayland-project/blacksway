#include <string.h>
#include <wlr/render/wlr_renderer.h>
#include <xf86drm.h>
#include "sway/nvidia.h"

bool sway_renderer_is_nvidia(struct wlr_renderer *renderer) {
	if (renderer == NULL) {
		return false;
	}
	int drm_fd = wlr_renderer_get_drm_fd(renderer);
	if (drm_fd < 0) {
		return false;
	}

	drmVersion *version = drmGetVersion(drm_fd);
	if (version == NULL) {
		return false;
	}
	bool nvidia = strcmp(version->name, "nvidia-drm") == 0;
	drmFreeVersion(version);
	return nvidia;
}
