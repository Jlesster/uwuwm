#include "shell/ghost.hpp"
#include <algorithm>
#include <cmath>
#include "shell/easing.hpp"

namespace uwuwm::shell {

bool Tween::step(std::chrono::steady_clock::time_point now,
                 const config::Config& cfg,
                 bool blocked) {
	if(!active) return false;
	if(waiting) {
		if(blocked) return true;  // start with the resize transaction
		waiting = false;
		start = now;
	}
	const std::chrono::duration<float, std::milli> elapsed = now - start;
	const float t = std::min(elapsed.count() / std::max(1, cfg.anim_duration), 1.0f);
	value = std::lerp(from, to, anim::ease(cfg.anim_curve, t));
	active = t < 1.0f;
	return active;
}

Ghost::Ghost(wlr_scene_node* sibling,
             int w,
             int h,
             int b,
             const float* color,
             fx_corner_radii r)
    : w_(w), h_(h), b_(b), r_(r) {
	std::copy_n(color, 4, color_);
	root_ = wlr_scene_tree_create(sibling->parent);
	wlr_scene_node_set_position(&root_->node, sibling->x, sibling->y);
	wlr_scene_node_place_above(&root_->node, sibling);
	body_ = wlr_scene_tree_create(root_);
	border_ = wlr_scene_rect_create(root_, 0, 0, color_);
}

void Ghost::add(wlr_scene_buffer* src, int x, int y) {
	auto* s = wlr_scene_surface_try_from_buffer(src);
	wlr_buffer* b = src->buffer;
	if(!b && s && s->surface->buffer) b = &s->surface->buffer->base;
	if(!b) return;
	auto* copy = wlr_scene_buffer_create(body_, b);
	if(!copy) return;

	const int w = src->dst_width > 0 ? src->dst_width : b->width;
	const int h = src->dst_height > 0 ? src->dst_height : b->height;
	wlr_scene_buffer_set_source_box(copy, &src->src_box);
	wlr_scene_buffer_set_transform(copy, src->transform);
	copy->point_accepts_input = [](wlr_scene_buffer*, double*, double*) {
		return false;
	};
	parts_.push_back({copy, x, y, w, h});
}

void Ghost::pose(float v) {
	const float a = std::clamp(v, 0.0f, 1.0f);
	const float s = 0.95f + 0.05f * v;
	// scale a coordinate about the window centre
	auto at = [s](int p, int size) {
		return static_cast<int>(std::lround(size / 2.0f + (p - size / 2.0f) * s));
	};
	auto sx = [&](int x) { return at(x, w_); };
	auto sy = [&](int y) { return at(y, h_); };

	for(const Part& p : parts_) {
		const int x = sx(p.x), y = sy(p.y);
		wlr_scene_node_set_position(&p.buf->node, x, y);
		wlr_scene_buffer_set_dest_size(
		    p.buf, std::max(1, sx(p.x + p.w) - x), std::max(1, sy(p.y + p.h) - y));
		wlr_scene_buffer_set_opacity(p.buf, a);
	}

	const int ix = sx(0), iy = sy(0);
	const int iw = std::max(1, sx(w_) - ix), ih = std::max(1, sy(h_) - iy);
	const int ox = sx(-b_), oy = sy(-b_);
	wlr_scene_tree_set_clip(body_, {{ix, iy, iw, ih}, r_});

	auto outer = [this](int c) { return c ? c + b_ : 0; };
	const float col[4] = {
	    color_[0] * a, color_[1] * a, color_[2] * a, color_[3] * a};
	wlr_scene_rect_set_size(border_, sx(w_ + b_) - ox, sy(h_ + b_) - oy);
	wlr_scene_node_set_position(&border_->node, ox, oy);
	wlr_scene_rect_set_color(border_, col);
	wlr_scene_rect_set_corner_radii(border_,
	                                corner_radii_new(outer(r_.top_left),
	                                                 outer(r_.top_right),
	                                                 outer(r_.bottom_right),
	                                                 outer(r_.bottom_left)));
	wlr_scene_rect_set_clipped_region(border_, {{ix - ox, iy - oy, iw, ih}, r_});
}

}  // namespace uwuwm::shell
