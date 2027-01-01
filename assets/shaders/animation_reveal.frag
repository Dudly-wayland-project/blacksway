vec4 animation(vec2 uv) {
	float visible = blacksway_direction > 0.0 ? blacksway_clamped_progress : 1.0 - blacksway_clamped_progress;
	float edge = mix(-0.02, 1.02, visible);
	float mask = 1.0 - smoothstep(edge - 0.02, edge + 0.02, uv.x);
	return blacksway_sample(uv) * mask;
}
