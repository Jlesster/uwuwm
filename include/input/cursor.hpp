#pragma once

#include "config/config.hpp"
#include "shell/client.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <string>

namespace uwuwm::input {
class Seat;

class Cursor {
public:
	static std::unique_ptr<Cursor> create(Seat* owner, wlr_output_layout* layout);
	~Cursor();

	Cursor(const Cursor&) = delete;
	Cursor& operator=(const Cursor&) = delete;

	void attach(wlr_input_device* dev);
	void process_motion(uint32_t time);
	void refresh_pointer();
	void flush_resize(bool force = false);

	void set_theme(const std::string& theme, int size);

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

private:
	explicit Cursor(Seat* owner) : owner_(owner) {}

	void handle_motion(wlr_pointer_motion_event* ev);
	void handle_motion_absolute(wlr_pointer_motion_absolute_event* ev);
	void handle_button(wlr_pointer_button_event* ev);
	void handle_axis(wlr_pointer_axis_event* ev);
	void handle_frame();
	void handle_swipe_begin(wlr_pointer_swipe_begin_event* ev);
	void handle_swipe_update(wlr_pointer_swipe_update_event* ev);
	void handle_swipe_end(wlr_pointer_swipe_end_event* ev);
	void handle_pinch_begin(wlr_pointer_pinch_begin_event* ev);
	void handle_pinch_update(wlr_pointer_pinch_update_event* ev);
	void handle_pinch_end(wlr_pointer_pinch_end_event* ev);
	void handle_hold_begin(wlr_pointer_hold_begin_event* ev);
	void handle_hold_end(wlr_pointer_hold_end_event* ev);

	std::string theme_;
	int size_ = 24;

	Seat* owner_ = nullptr;
	wlr_cursor* cursor_ = nullptr;
	wlr_surface* down_ = nullptr;
	wlr_xcursor_manager* xcursor_mgr_ = nullptr;

	Listener motion_;
	Listener motion_absolute_;
	Listener button_;
	Listener axis_;
	Listener frame_;
	Listener swipe_begin_;
	Listener swipe_update_;
	Listener swipe_end_;
	Listener pinch_begin_;
	Listener pinch_update_;
	Listener pinch_end_;
	Listener hold_begin_;
	Listener hold_end_;

	struct {
		bool captured = false;
		uint32_t fingers = 0, mods = 0;
		double dx = 0, dy = 0, scale = 1;
		bool ws = false, dragging = false;
	} gesture_;
	void run_gesture(config::Gesture g);

	enum class Grab { None, Move, Resize };
	void begin_grab(shell::Client* c, Grab mode, uint32_t edges = 0);
	void update_grab();
	void end_grab();

	Grab grab_ = Grab::None;

	shell::Client* hover_ = nullptr;
	shell::Client* grab_client_ = nullptr;

	shell::Rect grab_box_;

	bool resize_pending_ = false;
	double grab_cx_ = 0, grab_cy_ = 0;
	double down_x_ = 0, down_y_ = 0;
	uint32_t grab_edges_ = 0;
};

}  // namespace uwuwm::input
