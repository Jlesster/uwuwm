#pragma once

#include "backend/output.hpp"
#include "backend/session_lock.hpp"
#include "config/config.hpp"
#include "config/watcher.hpp"
#include "core/actions.hpp"
#include "input/seat.hpp"
#include "lua/runtime.hpp"
#include "shell/shell.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <string>
#include <vector>

namespace uwuwm {
class UwUCore {
public:
	~UwUCore();

	bool init();
	void run();
	void cleanup();

	void apply_config();

	static void handle_new_output(wl_listener* listener, void* data);
	static void handle_frame(wl_listener* listener, void* data);
	static void handle_destroy(wl_listener* listener, void* data);
	static void handle_request_state(wl_listener* listener, void* data);

	bool handle_keybind(uint32_t mods, xkb_keysym_t sym);

private:
	struct Inhibitor {
		UwUCore* core = nullptr;
		Listener destroy;
	};

	static void handle_new_inhibitor(wl_listener* listener, void* data);
	static void handle_inhibitor_destroy(wl_listener* listener, void* data);
	static void handle_set_power_mode(wl_listener* listener, void* data);
	static void handle_xwayland_ready(wl_listener* listener, void* data);
	static void handle_new_xwayland_surface(wl_listener* listener, void* data);
	static void handle_capture_request(wl_listener* listener, void* data);
	static int flush_events(void* data);

	wl_display* display_ = nullptr;
	wl_event_loop* event_loop_ = nullptr;

	wlr_scene* scene_ = nullptr;
	wlr_backend* backend_ = nullptr;
	wlr_session* session_ = nullptr;
	wlr_renderer* renderer_ = nullptr;
	wlr_xwayland* xwayland_ = nullptr;
	wlr_allocator* allocator_ = nullptr;
	wlr_compositor* compositor_ = nullptr;
	wl_event_source* event_timer_ = nullptr;
	wlr_output_layout* output_layout_ = nullptr;
	wlr_idle_notifier_v1* idle_notifier_ = nullptr;
	wlr_scene_output_layout* scene_layout_ = nullptr;
	wlr_ext_foreign_toplevel_list_v1* toplevel_list_ = nullptr;

	Listener new_output_;
	Listener new_inhibitor_;
	Listener output_power_;
	Listener xwayland_ready_;
	Listener new_xwayland_surface_;
	Listener capture_request_;

	config::Config config_;
	Actions actions_;

	void update_area();

	void register_actions();
	void focus_step(int dir);

	void set_lua_host();
	void reload_config();

	void queue_event(lua::Event ev);
	void queue_window_event(lua::Event::Type type, shell::Client* c);

	void init_capture();

	void add_toplevel(shell::Client* c);
	void update_toplevel(shell::Client* c);
	void remove_toplevel(shell::Client* c);

	std::vector<lua::Event> events_;
	std::vector<std::unique_ptr<Output>> outputs_{};
	std::unique_ptr<lua::Runtime> runtime_;
	std::unique_ptr<config::Watcher> watcher_;
	std::unique_ptr<shell::Shell> shell_;
	std::unique_ptr<input::Seat> seat_;
	std::unique_ptr<SessionLock> lock_;

	std::string config_error_;

	const char* SOCKET_NAME = "";

	int SOCKET = -1;
	int inhibitors_ = 0;
};
}  // namespace uwuwm
