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
	bool consumed(uint32_t code) const { return consumed_.contains(code); }

	static int handle_repeat(void* data);

private:
	explicit Keyboard(Seat* owner) : owner_(owner) {}

	Seat* owner_ = nullptr;
	wlr_keyboard_group* wlr_group_ = nullptr;
	wl_event_source* repeat_timer_ = nullptr;

	Listener key_;
	Listener modifiers_;

	void handle_key(wlr_keyboard_key_event* event);
	void handle_modifiers();

	void stop_repeat() {
		repeat_code_ = 0;
		wl_event_source_timer_update(repeat_timer_, 0);
	}

	int rate_ = 25, delay_ = 600;
	uint32_t repeat_code_ = 0;
	uint32_t repeat_held_ = 0;
	uint32_t repeat_mods_ = 0;

	xkb_keysym_t repeat_sym_ = 0;

	std::unordered_set<uint32_t> consumed_;
};

}  // namespace uwuwm::input
