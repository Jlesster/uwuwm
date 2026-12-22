#pragma once

#include "config/config.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <unordered_set>

namespace uwuwm::input {
class Seat;

class Keyboard {
public:
	static std::unique_ptr<Keyboard> create(Seat* owner);
	~Keyboard();

	Keyboard(const Keyboard&) = delete;
	Keyboard& operator=(const Keyboard&) = delete;

	bool set_keymap(const config::Config& cfg);

	void add(wlr_keyboard* kb);
	wlr_keyboard_group* group() const { return wlr_group_; }

	void set_repeat(int rate, int delay) {
		rate_ = rate;
		delay_ = delay;
		wlr_keyboard_set_repeat_info(&wlr_group_->keyboard, rate, delay);
	}

	static void handle_key(wl_listener* listener, void* data);
	static void handle_modifiers(wl_listener* listener, void* data);

private:
	explicit Keyboard(Seat* owner) : owner_(owner) {}

	Seat* owner_ = nullptr;
	wlr_keyboard_group* wlr_group_ = nullptr;

	Listener key_;
	Listener modifiers_;

	int rate_ = 25, delay_ = 600;

	std::unordered_set<uint32_t> consumed_;
};

}  // namespace uwuwm::input
