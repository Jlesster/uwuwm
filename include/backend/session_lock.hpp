#pragma once

#include <wayland-server-core.h>
#include "input/seat.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <vector>

namespace uwuwm {

class SessionLock {
public:
	SessionLock(wl_display* dispaly,
				wlr_scene* scene,
				wlr_output_layout* layout,
				input::Seat* seat);

	bool locked() const { return locked_; }
	void arrange();
	shell::Shell::Hit hit_test(double x, double y) const;

private:
	struct Surface {
		wlr_session_lock_surface_v1* wlr = nullptr;
		wlr_scene_tree* tree = nullptr;
		Listener map;
		Listener destroy;
	};

	void handle_new_lock(wlr_session_lock_v1* lock);
	void handle_new_surface(wlr_session_lock_surface_v1* surface);
	void remove_surface(Surface* s);

	wlr_output_layout* layout_ = nullptr;
	input::Seat* seat_ = nullptr;
	wlr_scene_tree* tree_ = nullptr;
	wlr_scene_rect* blank_ = nullptr;
	wlr_session_lock_v1* lock_ = nullptr;
	bool locked_ = false;
	std::vector<std::unique_ptr<Surface>> surfaces_;

	Listener new_lock_;
	Listener new_surface_;
	Listener unlock_;
	Listener destroy_;
};

}  // namespace uwuwm
