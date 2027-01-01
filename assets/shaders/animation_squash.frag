// Example blacksway animation shader. The entry point is also available for
// window_animation open|close shader <name>.
vec4 animation(vec2 uv) {
	float p = blacksway_clamped_progress;
	float pulse = 16.0 * p * p * (1.0 - p) * (1.0 - p);
	vec2 scale = vec2(1.0 - 0.02 * pulse, 1.0 - 0.045 * pulse);
	return blacksway_sample((uv - 0.5) / scale + 0.5);
}
