#pragma once

#include <wayland-server-core.h>
#include "config/config.hpp"
#include "shell/client.hpp"
#include "shell/ghost.hpp"
#include "shell/ipc.hpp"
#include "shell/layer_surface.hpp"
#include "shell/monitor.hpp"
#include "shell/popup.hpp"
#include "shell/workspace.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace uwuwm::input {
class Seat;
}

namespace uwuwm::shell {

class Shell {
public:
	using ClientFn = std::function<void(Client*)>;

	struct Pad {
		Workspace ws;
		Monitor* mon = nullptr;
	};
	struct Hit {
		Client* client = nullptr;
		wlr_surface* surface = nullptr;
		double sx = 0, sy = 0;
	};
	struct Hooks {
		ClientFn unmap, activate, opened, retitled;
		std::function<wlr_output*()> default_output;
		std::function<wlr_box(wlr_output*)> output_box;
		std::function<void(wlr_layer_surface_v1*)> layer_focus, layer_blur;
		std::function<void(Monitor&, size_t)> active_workspace;
		std::function<void(Monitor&, size_t previous)> workspace_changed;
	};

	static std::unique_ptr<Shell> create(wl_display* display,
	                                     wlr_scene_tree* layer,
	                                     const config::Config& cfg);

	~Shell() {
		if(resize_timer_) wl_event_source_remove(resize_timer_);
	}

	Shell(const Shell&) = delete;
	Shell& operator=(const Shell&) = delete;

	Hooks hooks;
	void set_seat(input::Seat* seat) { seat_ = seat; }
	input::Seat* seat() const { return seat_; }

	Hit hit_test(double x, double y) const;

	void reveal(Client* c);

	void hold_resize(Client* c);
	void commit_resizes(bool force);

	bool swipe_begin();
	void swipe_update(double total, double step);
	bool swipe_end(bool cancelled);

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
	void move_to_workspace(Client* c, size_t idx, bool follow);
	void show_workspace(Monitor& m, size_t idx);

	Client* toggle_scratchpad(const std::string& name);
	void send_to_scratchpad(Client* c, const std::string& name);
	void release_from_scratchpad(Client* c);
	void apply_late_rules(Client* c);

	Client* fullscreen_on(wlr_output* output) const;

	Client* neighbor(Client* from, int dir);
	Client* client_under(double x, double y) const;
	Client* find_client(uint64_t id) const;
	std::vector<Client*> clients() const;

	void toggle_layout();
	void toggle_split(Client* c);
	void set_fullscreen(Client* c, bool on);
	void set_maximized(Client* c, bool on);
	void set_floating(Client* c, bool on, bool resize = true);
	void adjust_ratio(Client* c, float delta);
	void move_in_direction(Client* c, std::string_view dir);

	void lift(Client* c);
	void drop(Client* c);

	void add_popup(wlr_xdg_popup* p);
	void popup_destroyed(Popup* p);

	void add_xwayland(wlr_xwayland_surface* xs);

	void add_monitor(wlr_output* output);
	void remove_monitor(wlr_output* output);
	Monitor* monitor_for(wlr_output* output) const;

	void raise_children(Client* p);

	wlr_scene_tree* unmanaged_layer() const { return unmanaged_layer_; }

	wlr_scene_tree* layer_tree(zwlr_layer_shell_v1_layer layer) const {
		return shell_layers_[layer];
	}
	void arrange_layers(wlr_output* output);
	void layer_destroyed(LayerSurface* l);

	bool tick_animations();

private:
	Shell() = default;

	struct Swipe {
		Monitor* mon = nullptr;
		std::optional<size_t> to;
		int off = 0;
		double step = 0;
	} swipe_;

	struct Closing {
		std::unique_ptr<Ghost> ghost;
		Tween tween;
	};

	const config::Config* cfg_ = nullptr;
	input::Seat* seat_ = nullptr;

	void arrange(Monitor& m);
	void carry_sticky(Monitor& m, size_t to);
	void insert(Client* c, Monitor& m, size_t idx, Client* target);
	void detach(Client* c);

	Pad& pad_for(const std::string& name);
	Workspace* workspace_of(const Client* c);
	Rect pad_area(const Monitor& m, const std::string& name) const;
	bool pad_empty(const std::string& name) const;
	bool pad_admits(const Client* c, const std::string& name) const;
	void pad_attach(Client* c, Client* target);
	void arrange_pad(const std::string& name, Pad& p);
	void show_pad(const std::string& name, Monitor& m);
	void hide_pad(const std::string& name, bool animate);
	void hide_if_empty(const std::string& name);

	std::string ipc_state() const;
	std::string ipc_clients() const;

	void handle_new_toplevel(wlr_xdg_toplevel* toplevel);
	void handle_new_layer_surface(wlr_layer_surface_v1* surface);
	void handle_new_decoration(wlr_xdg_toplevel_decoration_v1* deco);
	void
	handle_request_activate(wlr_xdg_activation_v1_request_activate_event* ev);
	void handle_workspace_commit(wlr_ext_workspace_v1_commit_event* ev);
	void handle_new_dialog(wlr_xdg_dialog_v1* dialog);
	static int handle_resize_timeout(void* data);

	Client* parent_of(const Client* c) const;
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
	wlr_scene_tree* pad_tiled_layer_ = nullptr;
	wlr_scene_tree* pad_floating_layer_ = nullptr;
	wlr_scene_tree* sticky_layer_ = nullptr;
	wlr_scene_tree* unmanaged_layer_ = nullptr;
	wlr_scene_tree* shell_layers_[4] = {nullptr, nullptr, nullptr, nullptr};
	wl_event_source* resize_timer_ = nullptr;

	bool resize_armed_ = false;

	std::vector<std::unique_ptr<Popup>> popups_;
	std::vector<std::unique_ptr<Client>> clients_;
	std::vector<std::unique_ptr<LayerSurface>> layer_surfaces_;
	std::vector<std::unique_ptr<Monitor>> monitors_;
	std::vector<Closing> closing_;
	std::unique_ptr<Ipc> ipc_;

	std::unordered_map<std::string, Pad> pads_;

	Listener new_toplevel_;
	Listener new_popup_;
	Listener new_layer_surface_;
	Listener new_decoration_;
	Listener request_activate_;
	Listener workspace_commit_;
	Listener new_dialog_;
};

}  // namespace uwuwm::shell
