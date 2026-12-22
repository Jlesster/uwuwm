#pragma once

#include "shell/client.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>

namespace uwuwm::input {
class Seat;

class Cursor {
public:
	static std::unique_ptr<Cursor> create(Seat* owner,
										  wlr_output_layout* layout);
	~Cursor();

	Cursor(const Cursor&) = delete;
	Cursor& operator=(const Cursor&) = delete;

	void attach(wlr_input_device* dev);
	void process_motion(uint32_t time);

	void set_surface(wlr_surface* s, int32_t hx, int32_t hy) {
		wlr_cursor_set_surface(cursor_, s, hx, hy);
	}

	void warp(double x, double y) { wlr_cursor_warp(cursor_, nullptr, x, y); }

	bool soft_cursor_focus = false;

	void set_xcursor(const char* name) {
		wlr_cursor_set_xcursor(cursor_, xcursor_mgr_, name);
	}

	void set_hover(shell::Client* c) { hover_ = c; }
	void begin_move(shell::Client* c) { begin_grab(c, Grab::Move); }
	void begin_resize(shell::Client* c, uint32_t edges = 0) {
		begin_grab(c, Grab::Resize, edges);
	};

	void release(shell::Client* c) {
		if(hover_ == c) hover_ = nullptr;
		if(grab_client_ == c) {
			grab_ = Grab::None;
			grab_client_ = nullptr;
		}
	}

	double x() const { return cursor_->x; }
	double y() const { return cursor_->y; }

	static void handle_motion(wl_listener* listener, void* data);
	static void handle_motion_absolute(wl_listener* listener, void* data);
	static void handle_button(wl_listener* listener, void* data);
	static void handle_axis(wl_listener* listener, void* data);
	static void handle_frame(wl_listener* listener, void* data);

private:
	explicit Cursor(Seat* owner) : owner_(owner) {}

	Seat* owner_ = nullptr;
	wlr_cursor* cursor_ = nullptr;
	wlr_surface* down_ = nullptr;
	wlr_xcursor_manager* xcursor_mgr_ = nullptr;

	Listener motion_;
	Listener motion_absolute_;
	Listener button_;
	Listener axis_;
	Listener frame_;

	enum class Grab { None, Move, Resize };
	void begin_grab(shell::Client* c, Grab mode, uint32_t edges = 0);
	void update_grab();
	void end_grab();

	Grab grab_ = Grab::None;

	shell::Client* hover_ = nullptr;
	shell::Client* grab_client_ = nullptr;

	shell::Rect grab_box_;

	double grab_cx_ = 0, grab_cy_ = 0;
	double down_x_ = 0, down_y_ = 0;
	uint32_t grab_edges_ = 0;
};

}  // namespace uwuwm::input
