#pragma once

#include "shell/rect.hpp"
#include "shell/workspace.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

struct Monitor {
	wlr_output* output = nullptr;
	Rect full{};
	Rect usable{};
	std::vector<Workspace> workspaces;
	size_t current = 0;
	Workspace& ws() { return workspaces[current]; }
};

}  // namespace uwuwm::shell

