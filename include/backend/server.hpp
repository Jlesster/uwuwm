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

	bool handle_keybind(uint32_t mods, xkb_keysym_t sym);

private:
	void apply_output(Output& out);
	bool wants_tearing(const Output& out) const;

	void handle_new_output(wlr_output* wlr_out);
	void handle_frame(Output& out);
	void handle_destroy(Output& out);
	void handle_new_inhibitor(wlr_idle_inhibitor_v1* wlr);
	void handle_set_power_mode(wlr_output_power_v1_set_mode_event* ev);
	void handle_xwayland_ready();
	void set_xwayland_cursor();
	void handle_capture_request(
	    wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request* req);
	static int handle_render_timer(void* data);
	static int flush_events(void* data);
	static void render(Output& out);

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
	wl_event_source* capture_kick_ = nullptr;
	wlr_output_layout* output_layout_ = nullptr;
	wlr_idle_notifier_v1* idle_notifier_ = nullptr;
	wlr_scene_output_layout* scene_layout_ = nullptr;
	wlr_tearing_control_manager_v1* tearing_ = nullptr;
	wlr_foreign_toplevel_manager_v1* task_manager_ = nullptr;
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
	void write_picker_theme();

	void queue_event(lua::Event ev);
	void queue_window_event(lua::Event::Type type, shell::Client* c);

	void init_capture();
	int kick_capture();

	void add_toplevel(shell::Client* c);
	void update_toplevel(shell::Client* c);
	void remove_toplevel(shell::Client* c);

	std::vector<std::pair<std::string, std::optional<std::string>>> env_saved_;
	std::vector<lua::Event> events_;
	std::vector<std::unique_ptr<Output>> outputs_{};
	std::unique_ptr<lua::Runtime> runtime_;
	std::unique_ptr<config::Watcher> watcher_;
	std::unique_ptr<shell::Shell> shell_;
	std::unique_ptr<input::Seat> seat_;
	std::unique_ptr<SessionLock> lock_;

	bool session_started_ = false;

	int inhibitors_ = 0;
	int kicks_left_ = 0;

	std::string config_error_;
	const char* SOCKET_NAME = "";
};
}  // namespace uwuwm
