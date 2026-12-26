#pragma once

#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {
struct TaskHandle {
	wlr_foreign_toplevel_handle_v1* handle = nullptr;

	Listener activate;
	Listener close;
	Listener fullscreen;
	Listener maximize;

	~TaskHandle() {
		activate.disconnect();
		close.disconnect();
		fullscreen.disconnect();
		maximize.disconnect();
		if(handle) wlr_foreign_toplevel_handle_v1_destroy(handle);
	}
};

}  // namespace uwuwm::shell

