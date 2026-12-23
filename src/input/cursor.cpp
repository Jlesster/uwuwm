#include "input/cursor.hpp"

#include <linux/input-event-codes.h>
#include <wayland-server-protocol.h>
#include <algorithm>
#include <cmath>
#include <memory>

#include "input/seat.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::input {

std::unique_ptr<Cursor> Cursor::create(Seat* owner, wlr_output_layout* layout) {
	std::unique_ptr<Cursor> c(new Cursor(owner));

	c->cursor_ = wlr_cursor_create();
	if(!c->cursor_) return nullptr;
	wlr_cursor_attach_output_layout(c->cursor_, layout);

	c->xcursor_mgr_ = wlr_xcursor_manager_create(nullptr, 24);
	if(!c->xcursor_mgr_) return nullptr;
	wlr_cursor_set_xcursor(c->cursor_, c->xcursor_mgr_, "default");

	c->motion_.connect(&c->cursor_->events.motion, handle_motion);
	c->motion_absolute_.connect(&c->cursor_->events.motion_absolute,
								handle_motion_absolute);
	c->button_.connect(&c->cursor_->events.button, handle_button);
	c->axis_.connect(&c->cursor_->events.axis, handle_axis);
	c->frame_.connect(&c->cursor_->events.frame, handle_frame);
	return c;
}

Cursor::~Cursor() {
	motion_.disconnect();
	motion_absolute_.disconnect();
	button_.disconnect();
	axis_.disconnect();
	frame_.disconnect();
	if(xcursor_mgr_) wlr_xcursor_manager_destroy(xcursor_mgr_);
	if(cursor_) wlr_cursor_destroy(cursor_);
}

void Cursor::attach(wlr_input_device* dev) {
	wlr_cursor_attach_input_device(cursor_, dev);
}

void Cursor::process_motion(uint32_t time) {
	owner_->move_drag_icon(cursor_->x, cursor_->y);
	if(grab_ != Grab::None && grab_client_) {
		update_grab();
		return;
	}

	wlr_seat* seat = owner_->wlr();

	auto& ps = seat->pointer_state;
	if(ps.button_count > 0 && !owner_->dragging() && down_ &&
	   ps.focused_surface == down_) {
		wlr_seat_pointer_notify_motion(
			seat, time, cursor_->x - down_x_, cursor_->y - down_y_);
		return;
	}

	auto hit = owner_->hit_test(cursor_->x, cursor_->y);
	if(!hit.surface) {
		hover_ = nullptr;
		wlr_cursor_set_xcursor(cursor_, xcursor_mgr_, "default");
		wlr_seat_pointer_clear_focus(seat);
		return;
	}

	if(hit.client && !owner_->dragging()) {
		const bool entered = hit.client != hover_;
		hover_ = hit.client;
		if(hit.client != owner_->focused() && (entered || !soft_cursor_focus))
			owner_->focus(hit.client, false);
	}

	wlr_seat_pointer_notify_enter(seat, hit.surface, hit.sx, hit.sy);
	wlr_seat_pointer_notify_motion(seat, time, hit.sx, hit.sy);
}

void Cursor::handle_motion(wl_listener* listener, void* data) {
	Cursor* self = wl_container_of(listener, self, motion_);
	self->owner_->activity();

	auto* ev = static_cast<wlr_pointer_motion_event*>(data);

	self->owner_->send_relative(ev);

	double dx = ev->delta_x, dy = ev->delta_y;
	auto* c = self->owner_->constraint();
	if(c && self->grab_ == Grab::None) {
		if(c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) return;

		wlr_seat* seat = self->owner_->wlr();
		const double sx = seat->pointer_state.sx;
		const double sy = seat->pointer_state.sy;
		double cx, cy;
		if(wlr_region_confine(&c->region, sx, sy, sx + dx, sy + dy, &cx, &cy)) {
			dx = cx - sx;
			dy = cy - sy;
		}
	}
	wlr_cursor_move(self->cursor_, &ev->pointer->base, dx, dy);

	self->process_motion(ev->time_msec);
}

void Cursor::handle_motion_absolute(wl_listener* listener, void* data) {
	Cursor* self = wl_container_of(listener, self, motion_absolute_);
	self->owner_->activity();

	auto* c = self->owner_->constraint();
	if(self->grab_ == Grab::None && c &&
	   c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED)
		return;

	auto* ev = static_cast<wlr_pointer_motion_absolute_event*>(data);
	wlr_cursor_warp_absolute(self->cursor_, &ev->pointer->base, ev->x, ev->y);

	self->process_motion(ev->time_msec);
}

void Cursor::handle_button(wl_listener* listener, void* data) {
	Cursor* self = wl_container_of(listener, self, button_);
	auto* ev = static_cast<wlr_pointer_button_event*>(data);

	self->owner_->activity();
	wlr_seat* seat = self->owner_->wlr();

	if(self->grab_ != Grab::None) {
		if(ev->state == WL_POINTER_BUTTON_STATE_RELEASED) {
			wlr_seat_pointer_notify_button(
				seat, ev->time_msec, ev->button, ev->state);
			self->end_grab();
		}
		return;
	}

	const bool first_press = ev->state == WL_POINTER_BUTTON_STATE_PRESSED &&
							 seat->pointer_state.button_count == 0;
	if(first_press) self->process_motion(ev->time_msec);

	if(ev->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		auto hit = self->owner_->hit_test(self->cursor_->x, self->cursor_->y);

		wlr_layer_surface_v1* layer =
			hit.surface ? wlr_layer_surface_v1_try_from_wlr_surface(
							  wlr_surface_get_root_surface(hit.surface))
						: nullptr;
		if(layer && layer->current.keyboard_interactive)
			self->owner_->focus_layer(layer);
		if(hit.client) {
			self->owner_->blur_layer_on_demand();
			self->owner_->focus(hit.client);
		}

		wlr_keyboard* kb = wlr_seat_get_keyboard(self->owner_->wlr());
		const uint32_t mods = kb ? wlr_keyboard_get_modifiers(kb) : 0;
		if(hit.client &&
		   self->owner_->handle_mousebind(mods, ev->button, hit.client))
			return;
	}

	if(first_press) {
		auto hit = self->owner_->hit_test(self->cursor_->x, self->cursor_->y);
		self->down_ = hit.surface;
		self->down_x_ = self->cursor_->x - hit.sx;
		self->down_y_ = self->cursor_->y - hit.sy;
	}

	wlr_seat_pointer_notify_button(
		self->owner_->wlr(), ev->time_msec, ev->button, ev->state);
}

void Cursor::begin_grab(shell::Client* c, Grab mode, uint32_t edges) {
	shell::Shell* shell = owner_->shell();
	if(!shell || c->fullscreen() || c->maximized()) return;
	if(!c->floating()) {
		if(mode == Grab::Move) shell->lift(c);
		else shell->set_floating(c, true, false);
	}

	grab_ = mode;
	grab_client_ = c;
	grab_cx_ = cursor_->x;
	grab_cy_ = cursor_->y;
	grab_box_ = c->box();
	grab_edges_ = 0;
	if(mode == Grab::Resize) {
		if(edges) grab_edges_ = edges;
		else {
			const double mx = grab_box_.x + grab_box_.w / 2.0;
			const double my = grab_box_.y + grab_box_.h / 2.0;
			grab_edges_ = (cursor_->x < mx ? WLR_EDGE_LEFT : WLR_EDGE_RIGHT) |
						  (cursor_->y < my ? WLR_EDGE_TOP : WLR_EDGE_BOTTOM);
		}
	}
	wlr_seat_pointer_clear_focus(owner_->wlr());
}

void Cursor::update_grab() {
	const int dx = static_cast<int>(cursor_->x - grab_cx_);
	const int dy = static_cast<int>(cursor_->y - grab_cy_);

	if(grab_ == Grab::Move) {
		grab_client_->move_to(grab_box_.x + dx, grab_box_.y + dy);
		return;
	}

	constexpr int kMinW = 120, kMinH = 80;
	shell::Rect b = grab_box_;
	if(grab_edges_ & WLR_EDGE_LEFT) b.w = grab_box_.w - dx;
	if(grab_edges_ & WLR_EDGE_RIGHT) b.w = grab_box_.w + dx;
	if(grab_edges_ & WLR_EDGE_TOP) b.h = grab_box_.h - dy;
	if(grab_edges_ & WLR_EDGE_BOTTOM) b.h = grab_box_.h + dy;

	b.w = std::max(b.w, kMinW);
	b.h = std::max(b.h, kMinH);

	const float a = grab_client_->aspect();
	if(a > 0 && !(grab_edges_ & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT))) {
		const int b2 = 2 * grab_client_->border_width();
		b.w = static_cast<int>(std::lround((b.h - b2) * a)) + b2;
	}
	b = grab_client_->fit(b);

	if(grab_edges_ & WLR_EDGE_LEFT) b.x = grab_box_.x + grab_box_.w - b.w;
	if(grab_edges_ & WLR_EDGE_TOP) b.y = grab_box_.y + grab_box_.h - b.h;
	grab_client_->set_geometry(b, false);
}

void Cursor::end_grab() {
	if(shell::Shell* shell = owner_->shell(); shell && grab_client_) {
		if(grab_client_->lifted()) shell->drop(grab_client_);
		else shell->reassign(grab_client_);
	}
	grab_ = Grab::None;
	grab_client_ = nullptr;
	process_motion(0);
}

void Cursor::handle_axis(wl_listener* listener, void* data) {
	Cursor* self = wl_container_of(listener, self, axis_);
	self->owner_->activity();
	auto* ev = static_cast<wlr_pointer_axis_event*>(data);
	wlr_seat_pointer_notify_axis(self->owner_->wlr(),
								 ev->time_msec,
								 ev->orientation,
								 ev->delta,
								 ev->delta_discrete,
								 ev->source,
								 ev->relative_direction);
}

void Cursor::handle_frame(wl_listener* listener, void*) {
	Cursor* self = wl_container_of(listener, self, frame_);
	wlr_seat_pointer_notify_frame(self->owner_->wlr());
}

}  // namespace uwuwm::input
