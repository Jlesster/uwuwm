#pragma once

#include "shell/client.hpp"
#include "shell/popup.hpp"
#include "shell/workspace.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace uwuwm::shell {

class Shell {
public:
	using ClientFn = std::function<void(Client*)>;

	struct Hit {
		Client* client = nullptr;
		wlr_surface* surface = nullptr;
		double sx = 0, sy = 0;
	};
	struct Hooks {
		ClientFn map, unmap, destroy;
		std::function<Client*()> focused;
		std::function<std::pair<double, double>()> cursor_pos;
	};

	static std::unique_ptr<Shell> create(wl_display* display,
										 wlr_scene_tree* layer);

	~Shell() = default;

	Shell(const Shell&) = delete;
	Shell& operator=(const Shell&) = delete;

	Hooks hooks;

	Hit hit_test(double x, double y) const;

	void client_mapped(Client* c);
	void client_unmapped(Client* c);
	void client_destroyed(Client* c);

	void set_area(const Rect& area);
	void arrange();
	void switch_workspace(size_t idx);
	void move_to_workspace(Client* c, size_t idx);
	Client* neighbor(Client* from, int dir) const;

	void toggle_layout();
	void set_fullscreen(Client* c, bool on);
	void set_floating(Client* c, bool on);

	const Rect& area() const { return area_; }

	void popup_destroyed(Popup* p);

	static void handle_new_toplevel(wl_listener* listener, void* data);
	static void handle_new_popup(wl_listener* listener, void* data);

private:
	Shell() = default;

	wlr_scene_tree* layer_for(const Client* c) const;

	wlr_xdg_shell* xdg_shell_ = nullptr;
	wlr_scene_tree* layer_ = nullptr;
	wlr_scene_tree* windows_layer_ = nullptr;
	wlr_scene_tree* fullscreen_layer_ = nullptr;
	wlr_scene_tree* floating_layer_ = nullptr;

	std::vector<std::unique_ptr<Client>> clients_;
	std::vector<std::unique_ptr<Popup>> popups_;
	std::vector<Workspace> workspaces_ = std::vector<Workspace>(9);

	// current workspace
	size_t current_ = 0;
	// workspace size
	Rect area_{0, 0, 1920, 1080};

	Listener new_toplevel_;
	Listener new_popup_;
};

}  // namespace uwuwm::shell
