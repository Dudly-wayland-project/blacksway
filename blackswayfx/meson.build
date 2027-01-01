blackswayfx_sources = files(
	'render/color.c',
	'render/color_fallback.c',
	'render/egl.c',
	'render/pixel_format.c',
	'render/fx_renderer/effect_shader.c',
	'render/fx_renderer/fx_framebuffer.c',
	'render/fx_renderer/fx_offscreen_buffers.c',
	'render/fx_renderer/fx_pass.c',
	'render/fx_renderer/fx_renderer.c',
	'render/fx_renderer/fx_texture.c',
	'render/fx_renderer/pixel_format.c',
	'render/fx_renderer/shaders.c',
	'render/fx_renderer/tracy.c',
	'render/fx_renderer/util.c',
	'types/fx/blur_data.c',
	'types/fx/effect_shader.c',
	'types/fx/clipped_region.c',
	'types/fx/gradient.c',
	'types/output/output.c',
	'types/scene/blacksway_scene.c',
	'types/scene/capture_source.c',
	'types/scene/drag_icon.c',
	'types/scene/layer_shell_v1.c',
	'types/scene/linked_node.c',
	'types/scene/output_layout.c',
	'types/scene/subsurface_tree.c',
	'types/scene/surface.c',
	'types/scene/xdg_shell.c',
	'util/array.c',
	'util/env.c',
	'util/matrix.c',
	'util/time.c',
)

blackswayfx_shader_embed = find_program(
	'render/fx_renderer/shaders/embed.sh',
	native: true,
)
foreach shader : [
	'common.vert',
	'gradient.frag',
	'corner_alpha.frag',
	'quad.frag',
	'quad_round.frag',
	'tex.frag',
	'box_shadow.frag',
	'blur1.frag',
	'blur2.frag',
	'blur_effects.frag',
]
	var = shader.underscorify() + '_src'
	blackswayfx_sources += custom_target(
		var + '.h',
		command: [blackswayfx_shader_embed, var],
		input: 'render/fx_renderer/shaders' / shader,
		output: var + '.h',
		feed: true,
		capture: true,
	)
endforeach

blackswayfx_deps = [
	egl,
	gbm,
	glesv2,
	math,
	pixman,
	rt,
	wayland_server,
	wlroots,
	xkbcommon,
	drm,
]

blackswayfx_c_args = [
	'-D_POSIX_C_SOURCE=200809L',
	'-DWLR_USE_UNSTABLE',
	'-DWLR_PRIVATE=',
	'-DWLR_LITTLE_ENDIAN=@0@'.format(target_machine.endian() == 'little' ? 1 : 0),
	'-DWLR_BIG_ENDIAN=@0@'.format(target_machine.endian() == 'big' ? 1 : 0),
	'-Wno-missing-braces',
	'-Wno-missing-field-initializers',
	'-Wno-unused-parameter',
]

blackswayfx_inc = include_directories('include')
blackswayfx_internal_inc = include_directories('include', '.')

blackswayfx_lib = static_library(
	'blackswayfx',
	blackswayfx_sources,
	c_args: blackswayfx_c_args,
	dependencies: blackswayfx_deps,
	include_directories: [blackswayfx_inc, blackswayfx_internal_inc, protocols_inc],
)

blackswayfx_dep = declare_dependency(
	link_whole: blackswayfx_lib,
	dependencies: blackswayfx_deps,
	include_directories: [blackswayfx_inc, protocols_inc],
)
