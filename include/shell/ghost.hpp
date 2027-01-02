#pragma once
#include <chrono>
#include <vector>
#include "config/config.hpp"
#include "scenefx/types/fx/clipped_region.h"
#include "types/wlr_scene.h"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

struct Tween {
	float from = 1, to = 1, value = 1;  // 1 = shown, 0 = gone
	std::chrono::steady_clock::time_point start{};
	bool active = false, waiting = false;

	void aim(float target) {
		from = value;
		to = target;
		active = waiting = true;
	}
	bool step(std::chrono::steady_clock::time_point now,
	          const config::Config& cfg,
	          bool blocked);
};

class Ghost {
public:
	Ghost(wlr_scene_node* sibling,
	      int w,
	      int h,
	      int b,
	      const float* color,
	      fx_corner_radii r);
	~Ghost() { wlr_scene_node_destroy(&root_->node); }
	Ghost(const Ghost&) = delete;
	Ghost& operator=(const Ghost&) = delete;

	void add(wlr_scene_buffer* src, int x, int y);
	bool empty() const { return parts_.empty(); }
	void pose(float v);

private:
	struct Part {
		wlr_scene_buffer* buf;
		int x, y, w, h;
	};
	std::vector<Part> parts_;
	wlr_scene_tree* root_;
	wlr_scene_tree* body_;
	wlr_scene_rect* border_;
	int w_, h_, b_;
	float color_[4];
	fx_corner_radii r_;
};

}  // namespace uwuwm::shell
