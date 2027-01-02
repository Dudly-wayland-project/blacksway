test_xwayland_geometry = executable(
	'test-xwayland-geometry',
	['test_xwayland_geometry.c', '../sway/desktop/xwayland_geometry.c'],
	include_directories: sway_inc,
	dependencies: [math, wayland_server, wlroots],
)
test('xwayland-geometry', test_xwayland_geometry)

test_animation_time = executable(
	'test-animation-time',
	['test_animation_time.c', '../sway/animation_time.c'],
	include_directories: sway_inc,
)
test('animation-time', test_animation_time)

test_xwayland_xsettings = executable(
	'test-xwayland-xsettings',
	['test_xwayland_xsettings.c', '../sway/desktop/xwayland_xsettings.c'],
	include_directories: sway_inc,
	dependencies: [math],
)
test('xwayland-xsettings', test_xwayland_xsettings)

test_effect_cache = executable(
	'test-effect-cache',
	['test_effect_cache.c'],
	include_directories: [sway_inc, include_directories('../blackswayfx/include')],
	dependencies: [blackswayfx_dep],
)
test('effect-cache', test_effect_cache)
