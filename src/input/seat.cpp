#include "input/seat.hpp"

#include <libinput.h>
#include <wayland-client-core.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wayland-util.h>
#include <memory>
#include "config/config.hpp"
#include "shell/client.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::input {

std::unique_ptr<Seat> Seat::create(wl_display* display,
								   wlr_backend* backend,
								   wlr_output_layout* layout) {
	std::unique_ptr<Seat> s(new Seat());

	s->seat_ = wlr_seat_create(display, "seat_uwu");
	if(!s->seat_) return nullptr;

	s->kb_ = Keyboard::create(s.get());
	if(!s->kb_) return nullptr;

	s->cursor_ = Cursor::create(s.get(), layout);
	if(!s->cursor_) return nullptr;

	s->new_input_.connect(&backend->events.new_input, handle_new_input);

	s->request_set_cursor_.connect(&s->seat_->events.request_set_cursor,
								   handle_request_set_cursor);
	s->request_set_selection_.connect(&s->seat_->events.request_set_selection,
									  handle_request_set_selection);
	s->request_set_primary_selection_.connect(
		&s->seat_->events.request_set_primary_selection,
		handle_request_set_primary_selection);

	wlr_cursor_shape_manager_v1* shape_mgr =
		wlr_cursor_shape_manager_v1_create(display, 1);
	if(!shape_mgr) return nullptr;
	s->request_set_shape_.connect(&shape_mgr->events.request_set_shape,
								  handle_request_set_shape);

	return s;
}

Seat::~Seat() {
	request_set_cursor_.disconnect();
	request_set_shape_.disconnect();
	request_set_selection_.disconnect();
	request_set_primary_selection_.disconnect();
	new_input_.disconnect();
	cursor_.reset();
	kb_.reset();
}

void Seat::apply_config(const config::Config& cfg) {
	cfg_ = &cfg;
	if(kb_) {
		kb_->set_repeat(cfg.repeat_rate, cfg.repeat_delay);
		kb_->set_keymap(cfg);
	}
	if(cursor_) cursor_->soft_cursor_focus = cfg.soft_cursor_focus;
}

static void configure_pointer(wlr_input_device* dev,
							  const config::Config& cfg) {
	if(!wlr_input_device_is_libinput(dev)) return;
	libinput_device* d = wlr_libinput_get_device_handle(dev);

	if(libinput_device_config_accel_is_available(d))
		libinput_device_config_accel_set_speed(d, cfg.accel_speed);

	const bool touchpad = libinput_device_config_tap_get_finger_count(d) > 0;
	if(!touchpad) {
		if(cfg.flat_accel)
			libinput_device_config_accel_set_profile(
				d, LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT);
		return;
	}

	libinput_device_config_tap_set_enabled(d,
										   cfg.tap_to_click
											   ? LIBINPUT_CONFIG_TAP_ENABLED
											   : LIBINPUT_CONFIG_TAP_DISABLED);
	if(libinput_device_config_scroll_has_natural_scroll(d))
		libinput_device_config_scroll_set_natural_scroll_enabled(
			d, cfg.natural_scroll);
	if(libinput_device_config_dwt_is_available(d))
		libinput_device_config_dwt_set_enabled(
			d,
			cfg.disable_while_typing ? LIBINPUT_CONFIG_DWT_ENABLED
									 : LIBINPUT_CONFIG_DWT_DISABLED);
}

void Seat::handle_new_input(wl_listener* listener, void* data) {
	Seat* self = wl_container_of(listener, self, new_input_);
	auto* dev = static_cast<wlr_input_device*>(data);

	switch(dev->type) {
		case WLR_INPUT_DEVICE_KEYBOARD:
			self->kb_->add(wlr_keyboard_from_input_device(dev));
			wlr_seat_set_keyboard(self->seat_, &self->kb_->group()->keyboard);
			self->caps_ |= WL_SEAT_CAPABILITY_KEYBOARD;
			break;
		case WLR_INPUT_DEVICE_POINTER:
			if(self->cfg_) configure_pointer(dev, *self->cfg_);
			self->cursor_->attach(dev);
			self->caps_ |= WL_SEAT_CAPABILITY_POINTER;
			break;
		default: break;
	}
	wlr_seat_set_capabilities(self->seat_, self->caps_);
}

void Seat::keyboard_enter(wlr_surface* surface) {
	if(wlr_keyboard* kb = wlr_seat_get_keyboard(seat_))
		wlr_seat_keyboard_notify_enter(
			seat_, surface, kb->keycodes, kb->num_keycodes, &kb->modifiers);
}

static bool is_exclusive(const wlr_layer_surface_v1* l) {
	return l && l->current.keyboard_interactive ==
					ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
}

void Seat::focus_layer(wlr_layer_surface_v1* l) {
	if(is_exclusive(layer_focus_) && !is_exclusive(l)) return;
	layer_focus_ = l;
	keyboard_enter(l->surface);
}

void Seat::blur_layer(wlr_layer_surface_v1* l) {
	if(!l || l != layer_focus_) return;
	layer_focus_ = nullptr;
	if(focused_) keyboard_enter(focused_->surface());
	else wlr_seat_keyboard_notify_clear_focus(seat_);
}

void Seat::blur_layer_on_demand() {
	if(!is_exclusive(layer_focus_)) blur_layer(layer_focus_);
}

void Seat::focus(shell::Client* c, bool raise) {
	if(c == focused_) return;
	if(focused_) focused_->activate(false);
	focused_ = c;
	if(!is_exclusive(layer_focus_)) layer_focus_ = nullptr;
	if(!c) {
		if(!layer_focus_) wlr_seat_keyboard_notify_clear_focus(seat_);
		return;
	}

	std::erase(mru_, c);
	mru_.push_back(c);

	if(raise) c->raise();
	c->activate(true);
	if(!layer_focus_) keyboard_enter(c->surface());
}

void Seat::refocus(shell::Client* except) {
	if(shell_ && cursor_) {
		shell::Client* under = shell_->client_under(cursor_->x(), cursor_->y());
		if(under && under != except) {
			cursor_->set_hover(under);
			focus(under, false);
			return;
		}
	}
	focus(previous_focus(except));
}

void Seat::begin_move(shell::Client* c, uint32_t serial) {
	if(!cursor_ ||
	   !wlr_seat_validate_pointer_grab_serial(seat_, c->surface(), serial))
		return;
	cursor_->begin_move(c);
}

void Seat::begin_resize(shell::Client* c, uint32_t edges, uint32_t serial) {
	if(!cursor_ ||
	   !wlr_seat_validate_pointer_grab_serial(seat_, c->surface(), serial))
		return;
	cursor_->begin_resize(c, edges);
}

shell::Client* Seat::previous_focus(shell::Client* except) const {
	for(auto it = mru_.rbegin(); it != mru_.rend(); ++it)
		if(*it != except && (*it)->visible()) return *it;
	return nullptr;
}

void Seat::handle_request_set_cursor(wl_listener* listener, void* data) {
	Seat* self = wl_container_of(listener, self, request_set_cursor_);
	auto* ev = static_cast<wlr_seat_pointer_request_set_cursor_event*>(data);
	if(self->seat_->pointer_state.focused_client == ev->seat_client)
		self->cursor_->set_surface(ev->surface, ev->hotspot_x, ev->hotspot_y);
}

void Seat::handle_request_set_shape(wl_listener* listener, void* data) {
	Seat* self = wl_container_of(listener, self, request_set_shape_);
	auto* ev =
		static_cast<wlr_cursor_shape_manager_v1_request_set_shape_event*>(data);
	if(ev->device_type != WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_POINTER)
		return;
	if(self->seat_->pointer_state.focused_client != ev->seat_client) return;
	self->cursor_->set_xcursor(wlr_cursor_shape_v1_name(ev->shape));
}

void Seat::handle_request_set_selection(wl_listener* listener, void* data) {
	Seat* self = wl_container_of(listener, self, request_set_selection_);
	auto* ev = static_cast<wlr_seat_request_set_selection_event*>(data);
	wlr_seat_set_selection(self->seat_, ev->source, ev->serial);
}

void Seat::handle_request_set_primary_selection(wl_listener* listener,
												void* data) {
	Seat* self =
		wl_container_of(listener, self, request_set_primary_selection_);
	auto* ev = static_cast<wlr_seat_request_set_primary_selection_event*>(data);
	wlr_seat_set_primary_selection(self->seat_, ev->source, ev->serial);
}

}  // namespace uwuwm::input
