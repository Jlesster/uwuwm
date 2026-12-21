#include "input/seat.hpp"

#include <wayland-client-core.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wayland-util.h>
#include <memory>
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
			self->cursor_->attach(dev);
			self->caps_ |= WL_SEAT_CAPABILITY_POINTER;
			break;
		default: break;
	}
	wlr_seat_set_capabilities(self->seat_, self->caps_);
}

void Seat::focus(shell::Client* c, bool raise) {
	if(c == focused_) return;
	if(focused_) focused_->activate(false);
	focused_ = c;
	if(!c) {
		wlr_seat_keyboard_notify_clear_focus(seat_);
		return;
	}

	std::erase(mru_, c);
	mru_.push_back(c);

	if(raise) c->raise();
	c->activate(true);
	if(wlr_keyboard* kb = wlr_seat_get_keyboard(seat_))
		wlr_seat_keyboard_notify_enter(seat_,
									   c->surface(),
									   kb->keycodes,
									   kb->num_keycodes,
									   &kb->modifiers);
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
