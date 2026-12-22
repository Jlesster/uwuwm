#pragma once

#include "shell/client.hpp"
#include "shell/layout.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <vector>

namespace uwuwm::shell {

struct Workspace {
	wlr_ext_workspace_handle_v1* handle = nullptr;

	std::vector<Client*> clients;
	std::unique_ptr<Layout> layout = std::make_unique<DwindleLayout>();

	std::vector<Client*> floating;

	std::vector<Client*> all() const {
		std::vector<Client*> v = clients;
		v.insert(v.end(), floating.begin(), floating.end());
		return v;
	}
};

}  // namespace uwuwm::shell
