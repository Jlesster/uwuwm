#pragma once

#include "config/config.hpp"
#include "shell/client.hpp"
#include "shell/layer_surface.hpp"
#include "shell/monitor.hpp"
#include "shell/popup.hpp"
#include "shell/workspace.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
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
		ClientFn map, unmap, destroy, activate, opened, retitled;
		std::function<Client*()> focused;
		std::function<std::pair<double, double>()> cursor_pos;
		std::function<void(Client*, uint32_t)> request_move;
		std::function<void(Client*, uint32_t, uint32_t)> request_resize;
		std::function<wlr_output*()> default_output;
		std::function<wlr_box(wlr_output*)> output_box;
		std::function<void(wlr_layer_surface_v1*)> layer_focus, layer_blur;
		std::function<void(Monitor&, size_t)> active_workspace;
		std::function<void(Monitor&, size_t previous)> workspace_changed;
	};

	static std::unique_ptr<Shell> create(wl_display* display,
										 wlr_scene_tree* layer,
										 const config::Config& cfg);

	~Shell() = default;

	Shell(const Shell&) = delete;
	Shell& operator=(const Shell&) = delete;

	Hooks hooks;

	Hit hit_test(double x, double y) const;

	void reveal(Client* c);

	const config::Config& config() const { return *cfg_; }
	void apply_config(const config::Config& cfg);

	void client_mapped(Client* c);
	void client_unmapped(Client* c);
	void client_destroyed(Client* c);

	Monitor* monitor_at(double x, double y) const;
	Monitor* active_monitor() const;

	void arrange();
	void reassign(Client* c);
	void switch_workspace(size_t idx);
	void move_to_workspace(Client* c, size_t idx);
	void show_workspace(Monitor& m, size_t idx);

	Client* toggle_scratchpad(const std::string& name);
	void send_to_scratchpad(Client* c, const std::string& name);
	void release_from_scratchpad(Client* c);

	Client* neighbor(Client* from, int dir) const;
	Client* client_under(double x, double y) const;
	Client* find_client(uint64_t id) const;
	std::vector<Client*> clients() const;

	void toggle_layout();
	void toggle_split(Client* c);
	void set_fullscreen(Client* c, bool on);
	void set_maximized(Client* c, bool on);
	void set_floating(Client* c, bool on, bool resize = true);
	void adjust_ratio(Client* c, float delta);

	void lift(Client* c);
	void drop(Client* c);

	void add_popup(wlr_xdg_popup* p);
	void popup_destroyed(Popup* p);

	void add_xwayland(wlr_xwayland_surface* xs);

	void add_monitor(wlr_output* output);
	void remove_monitor(wlr_output* output);
	Monitor* monitor_for(wlr_output* output) const;

	wlr_scene_tree* unmanaged_layer() const { return unmanaged_layer_; }

	wlr_scene_tree* layer_tree(zwlr_layer_shell_v1_layer layer) const {
		return shell_layers_[layer];
	}
	void arrange_layers(wlr_output* output);
	void layer_destroyed(LayerSurface* l);

	bool tick_animations();

	static void handle_new_toplevel(wl_listener* listener, void* data);
	static void handle_new_popup(wl_listener* listener, void* data);
	static void handle_new_layer_surface(wl_listener* listener, void* data);
	static void handle_new_decoration(wl_listener* listener, void* data);

private:
	Shell() = default;

	const config::Config* cfg_ = nullptr;

	void arrange(Monitor& m);
	void insert(Client* c, Monitor& m, size_t idx, Client* target);
	void detach(Client* c);

	bool pad_shown(const std::string& name, const Monitor& m) const;
	void show_pad_client(Client* c, Monitor& m);
	void hide_client(Client* c, bool animate = false);

	static void handle_request_activate(wl_listener* listener, void* data);
	static void handle_workspace_commit(wl_listener* listener, void* data);

	wlr_scene_tree* layer_for(const Client* c) const;
	Client* insertion_target(Workspace& ws, Client* exclude);

	wlr_xdg_shell* xdg_shell_ = nullptr;
	wlr_ext_workspace_manager_v1* workspace_manager_ = nullptr;
	wlr_server_decoration_manager* kde_deco_ = nullptr;
	wlr_layer_shell_v1* layer_shell_ = nullptr;
	wlr_scene_tree* layer_ = nullptr;
	wlr_scene_tree* windows_layer_ = nullptr;
	wlr_scene_tree* fullscreen_layer_ = nullptr;
	wlr_scene_tree* floating_layer_ = nullptr;
	wlr_scene_tree* sticky_layer_ = nullptr;
	wlr_scene_tree* unmanaged_layer_ = nullptr;
	wlr_scene_tree* shell_layers_[4] = {nullptr, nullptr, nullptr, nullptr};

	std::vector<std::unique_ptr<Popup>> popups_;
	std::vector<std::unique_ptr<Client>> clients_;
	std::vector<std::unique_ptr<LayerSurface>> layer_surfaces_;
	std::vector<std::unique_ptr<Monitor>> monitors_;

	std::unordered_set<std::string> wanted_;

	Listener new_toplevel_;
	Listener new_popup_;
	Listener new_layer_surface_;
	Listener new_decoration_;
	Listener request_activate_;
	Listener workspace_commit_;
};

}  // namespace uwuwm::shell
