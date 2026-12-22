#pragma once

#include "shell/rect.hpp"
#include "shell/workspace.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

struct Monitor {
	wlr_output* output = nullptr;
	wlr_ext_workspace_group_handle_v1* group = nullptr;

	Rect full{};
	Rect usable{};

	std::vector<Workspace> workspaces;
	Workspace& ws() { return workspaces[current]; }

	size_t current = 0;
};

}  // namespace uwuwm::shell
