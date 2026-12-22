#pragma once

#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>

namespace uwuwm::shell {

class Shell;

class LayerSurface {
public:
	static std::unique_ptr<LayerSurface> create(Shell* owner,
												wlr_layer_surface_v1* surface);

	wlr_layer_surface_v1* wlr() const { return surface_; }
	wlr_scene_layer_surface_v1* scene() const { return scene_; }

private:
	LayerSurface(Shell* owner, wlr_layer_surface_v1* surface)
		: owner_(owner), surface_(surface) {}

	static void handle_map(wl_listener* listener, void* data);
	static void handle_unmap(wl_listener* listener, void* data);
	static void handle_commit(wl_listener* listener, void* data);
	static void handle_destroy(wl_listener* listener, void* data);
	static void handle_new_popup(wl_listener* listener, void* data);

	Shell* owner_ = nullptr;
	wlr_layer_surface_v1* surface_ = nullptr;
	wlr_scene_layer_surface_v1* scene_ = nullptr;

	Listener map_;
	Listener unmap_;
	Listener commit_;
	Listener destroy_;
	Listener popup_;
};

}  // namespace uwuwm::shell

