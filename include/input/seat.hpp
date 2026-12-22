#pragma once

#include "config/config.hpp"
#include "cursor.hpp"
#include "input.hpp"
#include "shell/client.hpp"
#include "shell/shell.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace uwuwm::input {

class Seat {
public:
	using KeybindFn = std::function<bool(uint32_t mods, xkb_keysym_t sym)>;
	using HitFn = std::function<shell::Shell::Hit(double, double)>;
	using MouseBindFn = std::function<bool(
		uint32_t mods, uint32_t button, shell::Client* target)>;

	shell::Shell* shell() const { return shell_; }
	void set_shell(shell::Shell* s) { shell_ = s; }
	void set_hit_test(HitFn fn) { hit_fn_ = std::move(fn); }
	void set_mousebind_handler(MouseBindFn fn) {
		on_mousebind_ = std::move(fn);
	}

	static std::unique_ptr<Seat> create(wl_display* display,
										wlr_backend* backend,
										wlr_output_layout* layout);

	~Seat();
	Seat(const Seat&) = delete;
	Seat& operator=(const Seat&) = delete;

	void apply_config(const config::Config& cfg);

	wlr_seat* wlr() const { return seat_; }

	shell::Shell::Hit hit_test(double x, double y) const {
		return hit_fn_ ? hit_fn_(x, y) : shell::Shell::Hit{};
	}

	void focus(shell::Client* c, bool raise = true);
	void refocus(shell::Client* except = nullptr);
	void focus_layer(wlr_layer_surface_v1* l);
	void blur_layer(wlr_layer_surface_v1* l);
	void blur_layer_on_demand();

	shell::Client* focused() const { return focused_; }
	shell::Client* previous_focus(shell::Client* except = nullptr) const;

	void begin_move(shell::Client* c, uint32_t serial);
	void begin_resize(shell::Client* c, uint32_t edges, uint32_t serial);

	Cursor* cursor() const { return cursor_.get(); }
	std::pair<double, double> cursor_pos() const {
		return cursor_ ? std::make_pair(cursor_->x(), cursor_->y())
					   : std::make_pair(0.0, 0.0);
	}

	void forget(shell::Client* c) {
		if(focused_ == c) focused_ = nullptr;
		std::erase(mru_, c);
		if(cursor_) cursor_->release(c);
	}

	void set_keybind_handler(KeybindFn fn) { on_keybind_ = std::move(fn); }

	bool handle_mousebind(uint32_t mods, uint32_t button, shell::Client* c) {
		return on_mousebind_ && on_mousebind_(mods, button, c);
	}
	bool handle_keybind(uint32_t mods, xkb_keysym_t sym) {
		return on_keybind_ && on_keybind_(mods, sym);
	}

	static void handle_new_input(wl_listener* listener, void* data);
	static void handle_request_set_cursor(wl_listener* listener, void* data);
	static void handle_request_set_selection(wl_listener* listener, void* data);
	static void handle_request_set_primary_selection(wl_listener* listener,
													 void* data);
	static void handle_request_set_shape(wl_listener* listener, void* data);

private:
	Seat() = default;
	wlr_seat* seat_ = nullptr;
	uint32_t caps_ = 0;

	const config::Config* cfg_ = nullptr;

	std::unique_ptr<Keyboard> kb_;
	std::unique_ptr<Cursor> cursor_;

	void keyboard_enter(wlr_surface* surface);

	wlr_layer_surface_v1* layer_focus_ = nullptr;
	shell::Client* focused_ = nullptr;
	shell::Shell* shell_ = nullptr;

	std::vector<shell::Client*> mru_;

	HitFn hit_fn_;
	MouseBindFn on_mousebind_;

	Listener new_input_;
	Listener request_set_cursor_;
	Listener request_set_shape_;
	Listener request_set_selection_;
	Listener request_set_primary_selection_;
	KeybindFn on_keybind_;
};

}  // namespace uwuwm::input
