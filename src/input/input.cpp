#include "input/input.hpp"
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wayland-util.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>
#include <memory>

#include "backend/server.hpp"
#include "input/seat.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::input {

std::unique_ptr<Keyboard> Keyboard::create(Seat* owner) {
	std::unique_ptr<Keyboard> kb(new Keyboard(owner));
	kb->wlr_group_ = wlr_keyboard_group_create();
	if(!kb->wlr_group_) return nullptr;

	xkb_context* ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if(!ctx) return nullptr;

	xkb_keymap* keymap =
		xkb_keymap_new_from_names(ctx, nullptr, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if(!keymap) {
		xkb_context_unref(ctx);
		return nullptr;
	}

	wlr_keyboard* wlr_kb = &kb->wlr_group_->keyboard;
	wlr_keyboard_set_keymap(wlr_kb, keymap);
	wlr_keyboard_set_repeat_info(wlr_kb, 25, 600);

	xkb_keymap_unref(keymap);
	xkb_context_unref(ctx);

	kb->key_.connect(&wlr_kb->events.key, handle_key);
	kb->modifiers_.connect(&wlr_kb->events.modifiers, handle_modifiers);
	kb->repeat_timer_ = wl_event_loop_add_timer(
		wl_display_get_event_loop(owner->wlr()->display),
		handle_repeat,
		kb.get());
	if(!kb->repeat_timer_) return nullptr;
	return kb;
}

Keyboard::~Keyboard() {
	if(repeat_timer_) wl_event_source_remove(repeat_timer_);
	key_.disconnect();
	modifiers_.disconnect();
	if(wlr_group_) wlr_keyboard_group_destroy(wlr_group_);
}

bool Keyboard::set_keymap(const config::Config& cfg) {
	xkb_context* ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if(!ctx) return false;

	const xkb_rule_names names{
		.rules = nullptr,
		.model = nullptr,
		.layout = cfg.kb_layout.c_str(),
		.variant = cfg.kb_variant.c_str(),
		.options = cfg.kb_options.c_str(),
	};

	xkb_keymap* keymap =
		xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
	xkb_context_unref(ctx);
	if(!keymap) return false;

	wlr_keyboard_set_keymap(&wlr_group_->keyboard, keymap);
	xkb_keymap_unref(keymap);
	return true;
}

void Keyboard::add(wlr_keyboard* kb) {
	wlr_keyboard_set_keymap(kb, wlr_group_->keyboard.keymap);
	wlr_keyboard_set_repeat_info(kb, rate_, delay_);
	wlr_keyboard_group_add_keyboard(wlr_group_, kb);
}

void Keyboard::handle_key(wl_listener* listener, void* data) {
	Keyboard* self = wl_container_of(listener, self, key_);
	// register idle notifiers
	self->owner_->activity();

	auto* event = static_cast<wlr_keyboard_key_event*>(data);

	Seat* server = self->owner_;
	wlr_keyboard* wlr_kb = &self->wlr_group_->keyboard;

	uint32_t keycode = event->keycode + 8;

	xkb_keysym_t sym = XKB_KEY_NoSymbol;
	const xkb_keysym_t* base = nullptr;
	const xkb_layout_index_t layout =
		xkb_state_key_get_layout(wlr_kb->xkb_state, keycode);
	if(xkb_keymap_key_get_syms_by_level(
		   wlr_kb->keymap, keycode, layout, 0, &base) > 0)
		sym = base[0];

	bool handled = false;
	uint32_t mods = wlr_keyboard_get_modifiers(wlr_kb);

	if(event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		self->stop_repeat();
		const uint32_t held = mods;
		server->bind_repeats = false;
		handled = server->handle_keybind(mods, sym);

		if(!handled) {
			const xkb_keysym_t typed = xkb_keysym_to_lower(
				xkb_state_key_get_one_sym(wlr_kb->xkb_state, keycode));
			if(typed != sym) {
				sym = typed;
				mods &= ~static_cast<uint32_t>(WLR_MODIFIER_SHIFT);
				handled = server->handle_keybind(mods, sym);
			}
		}
		if(handled) self->consumed_.insert(event->keycode);
		else self->consumed_.erase(event->keycode);

		if(handled && server->bind_repeats && self->rate_ > 0) {
			self->repeat_code_ = event->keycode;
			self->repeat_held_ = held;
			self->repeat_mods_ = mods;
			self->repeat_sym_ = sym;
			wl_event_source_timer_update(self->repeat_timer_, self->delay_);
		}
	} else {
		if(event->keycode == self->repeat_code_) self->stop_repeat();
		if(self->consumed_.erase(event->keycode)) handled = true;
	}

	if(!handled) {
		wlr_seat_set_keyboard(server->wlr(), wlr_kb);
		wlr_seat_keyboard_notify_key(
			server->wlr(), event->time_msec, event->keycode, event->state);
	}
}

int Keyboard::handle_repeat(void* data) {
	auto* self = static_cast<Keyboard*>(data);
	Seat* seat = self->owner_;
	if(!self->repeat_code_) return 0;

	seat->bind_repeats = false;
	if(wlr_keyboard_get_modifiers(&self->wlr_group_->keyboard) ==
		   self->repeat_held_ &&
	   seat->handle_keybind(self->repeat_mods_, self->repeat_sym_) &&
	   seat->bind_repeats)
		wl_event_source_timer_update(self->repeat_timer_, 1000 / self->rate_);
	else self->stop_repeat();
	return 0;
}

void Keyboard::handle_modifiers(wl_listener* listener, void* data) {
	Keyboard* self = wl_container_of(listener, self, modifiers_);
	Seat* server = self->owner_;
	wlr_keyboard* wlr_kb = &self->wlr_group_->keyboard;
	wlr_seat_set_keyboard(server->wlr(), wlr_kb);
	wlr_seat_keyboard_notify_modifiers(server->wlr(), &wlr_kb->modifiers);
}

}  // namespace uwuwm::input
