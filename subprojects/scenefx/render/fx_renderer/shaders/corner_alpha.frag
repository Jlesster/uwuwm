float corner_alpha(vec2 size, vec2 position, bool is_cutout,
		float radius_tl, float radius_tr, float radius_bl, float radius_br) {
	// keep this: square holes are already cut out on the CPU side
	if (radius_tl <= 0.0 && radius_tr <= 0.0
			&& radius_bl <= 0.0 && radius_br <= 0.0) {
		return 1.0;
	}

	// pixel position relative to the centre of the box
	vec2 p = gl_FragCoord.xy - position - size * 0.5;

	// the radius belonging to this quadrant (negative y is the top)
	float r = p.x < 0.0
		? (p.y < 0.0 ? radius_tl : radius_bl)
		: (p.y < 0.0 ? radius_tr : radius_br);

	// signed distance to the rounded box: negative inside.
	// callers pass size - 1, so add the 1 back for the real edges
	vec2 q = abs(p) - (size + 1.0) * 0.5 + r;
	if(min(q.x, q.y) <= -1.0) {
		return 1.0;
	}
	const float n = 3.0;
	vec2 c = max(q, 0.0);
	float dist = pow(pow(c.x, n) + pow(c.y, n), 1.0 / n) + min(max(q.x, q.y), 0.0) - r;

	// edges fall between pixel centres, so straight sides are a clean 1 or 0
	float inside = clamp(0.5 - dist, 0.0, 1.0);
	return is_cutout ? 1.0 - inside : inside;
}
