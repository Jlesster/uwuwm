#pragma once

#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"

#include <memory>

namespace uwuwm::shell {

class Shell;

class Popup {
public:
	static std::unique_ptr<Popup> create(Shell* owner, wlr_xdg_popup* popup);

private:
	Popup(Shell* owner, wlr_xdg_popup* popup) : owner_(owner), popup_(popup) {}

	void unconstrain();

	Shell* owner_ = nullptr;
	wlr_xdg_popup* popup_ = nullptr;

	Listener commit_;
	Listener destroy_;
	Listener reposition_;
};

}  // namespace uwuwm::shell
