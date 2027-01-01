// Example blacksway window effect shader.
// Set with:
//   fx_shader window example ~/.config/sway/assets/shaders/window_example.frag
//   fx_uniform example intensity float 0.25
//   window_effect example
//
// The shader entry point receives window-local UV coordinates. Use
// blacksway_sample(uv) to read the captured window visual tree. Built-in
// uniforms: blacksway_size (vec2), blacksway_scale (float), blacksway_time
// (float).

uniform float intensity;

vec4 window(vec2 uv) {
	vec4 color = blacksway_sample(uv);
	float luma = dot(color.rgb, vec3(0.299, 0.587, 0.114));
	vec3 monochrome = vec3(luma);
	return vec4(mix(color.rgb, monochrome, intensity), color.a);
}
