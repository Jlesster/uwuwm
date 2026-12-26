#pragma once

#include "config/config.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <chrono>
#include <memory>

namespace uwuwm::shell {

class Shell;

class LayerSurface {
public:
	static std::unique_ptr<LayerSurface> create(Shell* owner,
												wlr_layer_surface_v1* surface);

	wlr_layer_surface_v1* wlr() const { return surface_; }
	wlr_scene_layer_surface_v1* scene() const { return scene_; }

	bool tick(std::chrono::steady_clock::time_point now,
			  const config::Config& cfg);

private:
	LayerSurface(Shell* owner, wlr_layer_surface_v1* surface)
		: owner_(owner), surface_(surface) {}

	bool animating_ = false;
	int rest_y_ = 0;

	Shell* owner_ = nullptr;
	wlr_layer_surface_v1* surface_ = nullptr;
	wlr_scene_layer_surface_v1* scene_ = nullptr;
	std::chrono::steady_clock::time_point started_{};

	Listener map_;
	Listener unmap_;
	Listener commit_;
	Listener destroy_;
	Listener popup_;
};

}  // namespace uwuwm::shell
