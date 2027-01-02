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

	c->motion_.connect(
	    &c->cursor_->events.motion, c.get(), &Cursor::handle_motion);
	c->motion_absolute_.connect(&c->cursor_->events.motion_absolute,
	                            c.get(),
	                            &Cursor::handle_motion_absolute);
	c->button_.connect(
	    &c->cursor_->events.button, c.get(), &Cursor::handle_button);
	c->axis_.connect(&c->cursor_->events.axis, c.get(), &Cursor::handle_axis);
	c->frame_.connect(
	    &c->cursor_->events.frame, c.get(), &Cursor::handle_frame);
	c->swipe_begin_.connect(
	    &c->cursor_->events.swipe_begin, c.get(), &Cursor::handle_swipe_begin);
	c->swipe_update_.connect(&c->cursor_->events.swipe_update,
	                         c.get(),
	                         &Cursor::handle_swipe_update);
	c->swipe_end_.connect(
	    &c->cursor_->events.swipe_end, c.get(), &Cursor::handle_swipe_end);
	c->pinch_begin_.connect(
	    &c->cursor_->events.pinch_begin, c.get(), &Cursor::handle_pinch_begin);
	c->pinch_update_.connect(&c->cursor_->events.pinch_update,
	                         c.get(),
	                         &Cursor::handle_pinch_update);
	c->pinch_end_.connect(
	    &c->cursor_->events.pinch_end, c.get(), &Cursor::handle_pinch_end);
	c->hold_begin_.connect(
	    &c->cursor_->events.hold_begin, c.get(), &Cursor::handle_hold_begin);
	c->hold_end_.connect(
	    &c->cursor_->events.hold_end, c.get(), &Cursor::handle_hold_end);

	return c;
}

Cursor::~Cursor() {
	motion_.disconnect();
	motion_absolute_.disconnect();
	button_.disconnect();
	axis_.disconnect();
	frame_.disconnect();
	swipe_begin_.disconnect();
	swipe_update_.disconnect();
	swipe_end_.disconnect();
	pinch_begin_.disconnect();
	pinch_update_.disconnect();
	pinch_end_.disconnect();
	hold_begin_.disconnect();
	hold_end_.disconnect();
	if(xcursor_mgr_) wlr_xcursor_manager_destroy(xcursor_mgr_);
	if(cursor_) wlr_cursor_destroy(cursor_);
}

void Cursor::set_theme(const std::string& theme, int size) {
	if(theme == theme_ && size == size_) return;
	wlr_xcursor_manager* next = wlr_xcursor_manager_create(
	    theme.empty() ? nullptr : theme.c_str(), size);
	if(!next) return;

	// drop wlr_cursor's reference to the old manager before freeing it
	wlr_cursor_unset_image(cursor_);
	wlr_cursor_set_xcursor(cursor_, next, "default");
	wlr_xcursor_manager_destroy(xcursor_mgr_);
	xcursor_mgr_ = next;
	theme_ = theme;
	size_ = size;

	// leave and re-enter so the client under the pointer sets its cursor again
	wlr_seat* seat = owner_->wlr();
	if(grab_ == Grab::None && !owner_->dragging() &&
	   seat->pointer_state.button_count == 0) {
		wlr_seat_pointer_clear_focus(seat);
		wlr_seat_pointer_notify_frame(seat);
		refresh_pointer();
	}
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

void Cursor::refresh_pointer() {
	wlr_seat* seat = owner_->wlr();
	if(grab_ != Grab::None || owner_->dragging() ||
	   seat->pointer_state.button_count > 0)
		return;

	auto hit = owner_->hit_test(cursor_->x, cursor_->y);
	hover_ = hit.client;
	if(!hit.surface) {
		wlr_cursor_set_xcursor(cursor_, xcursor_mgr_, "default");
		wlr_seat_pointer_clear_focus(seat);
	} else {
		wlr_seat_pointer_notify_enter(seat, hit.surface, hit.sx, hit.sy);
		wlr_seat_pointer_notify_motion(seat, 0, hit.sx, hit.sy);
	}
	wlr_seat_pointer_notify_frame(seat);
}

void Cursor::handle_motion(wlr_pointer_motion_event* ev) {
	owner_->activity();

	owner_->send_relative(ev);

	double dx = ev->delta_x, dy = ev->delta_y;
	auto* c = owner_->constraint();
	if(c && grab_ == Grab::None) {
		if(c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) return;

		wlr_seat* seat = owner_->wlr();
		const double sx = seat->pointer_state.sx;
		const double sy = seat->pointer_state.sy;
		double cx, cy;
		if(wlr_region_confine(&c->region, sx, sy, sx + dx, sy + dy, &cx, &cy)) {
			dx = cx - sx;
			dy = cy - sy;
		}
	}
	wlr_cursor_move(cursor_, &ev->pointer->base, dx, dy);

	process_motion(ev->time_msec);
}

void Cursor::handle_motion_absolute(wlr_pointer_motion_absolute_event* ev) {
	owner_->activity();

	auto* c = owner_->constraint();
	if(grab_ == Grab::None && c && c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED)
		return;

	wlr_cursor_warp_absolute(cursor_, &ev->pointer->base, ev->x, ev->y);

	process_motion(ev->time_msec);
}

void Cursor::handle_button(wlr_pointer_button_event* ev) {
	owner_->activity();
	wlr_seat* seat = owner_->wlr();

	if(grab_ != Grab::None) {
		if(ev->state == WL_POINTER_BUTTON_STATE_RELEASED) {
			wlr_seat_pointer_notify_button(
			    seat, ev->time_msec, ev->button, ev->state);
			end_grab();
		}
		return;
	}

	const bool first_press = ev->state == WL_POINTER_BUTTON_STATE_PRESSED &&
	                         seat->pointer_state.button_count == 0;
	if(first_press) process_motion(ev->time_msec);

	if(ev->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		auto hit = owner_->hit_test(cursor_->x, cursor_->y);

		wlr_layer_surface_v1* layer =
		    hit.surface ? wlr_layer_surface_v1_try_from_wlr_surface(
		                      wlr_surface_get_root_surface(hit.surface))
			            : nullptr;
		if(layer && layer->current.keyboard_interactive)
			owner_->focus_layer(layer);
		if(hit.client) {
			owner_->blur_layer_on_demand();
			owner_->focus(hit.client);
		}

		wlr_keyboard* kb = wlr_seat_get_keyboard(owner_->wlr());
		const uint32_t mods = kb ? wlr_keyboard_get_modifiers(kb) : 0;
		if(hit.client && owner_->handle_mousebind(mods, ev->button, hit.client))
			return;
	}

	if(first_press) {
		auto hit = owner_->hit_test(cursor_->x, cursor_->y);
		down_ = hit.surface;
		down_x_ = cursor_->x - hit.sx;
		down_y_ = cursor_->y - hit.sy;
	}

	wlr_seat_pointer_notify_button(
	    owner_->wlr(), ev->time_msec, ev->button, ev->state);
}

void Cursor::begin_grab(shell::Client* c, Grab mode, uint32_t edges) {
	shell::Shell* shell = owner_->shell();
	if(!shell || c->fullscreen() || c->maximized()) return;
	if(!c->floating()) {
		if(mode == Grab::Move)
			shell->lift(c);
		else
			shell->set_floating(c, true, false);
	}

	grab_ = mode;
	grab_client_ = c;
	grab_cx_ = cursor_->x;
	grab_cy_ = cursor_->y;
	grab_box_ = c->box();
	grab_edges_ = 0;
	if(mode == Grab::Resize) {
		if(edges)
			grab_edges_ = edges;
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
	if(grab_ == Grab::Move) {
		grab_client_->move_to(
		    grab_box_.x + static_cast<int>(cursor_->x - grab_cx_),
		    grab_box_.y + static_cast<int>(cursor_->y - grab_cy_));
		return;
	}
	resize_pending_ = true;
	if(auto* m = grab_client_->monitor())
		wlr_output_schedule_frame(m->output);
	else
		flush_resize();
}

void Cursor::flush_resize(bool force) {
	if(!resize_pending_) return;
	if(!force && grab_client_ && grab_client_->held()) return;
	resize_pending_ = false;
	if(grab_ != Grab::Resize || !grab_client_) return;

	const int dx = static_cast<int>(cursor_->x - grab_cx_);
	const int dy = static_cast<int>(cursor_->y - grab_cy_);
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
	flush_resize(true);
	if(shell::Shell* shell = owner_->shell(); shell && grab_client_) {
		if(grab_client_->lifted())
			shell->drop(grab_client_);
		else
			shell->reassign(grab_client_);
	}
	grab_ = Grab::None;
	grab_client_ = nullptr;
	process_motion(0);
}

void Cursor::handle_axis(wlr_pointer_axis_event* ev) {
	owner_->activity();
	if(owner_->wlr()->pointer_state.button_count == 0)
		process_motion(ev->time_msec);
	wlr_seat_pointer_notify_axis(owner_->wlr(),
	                             ev->time_msec,
	                             ev->orientation,
	                             ev->delta,
	                             ev->delta_discrete,
	                             ev->source,
	                             ev->relative_direction);
}

void Cursor::handle_frame() {
	wlr_seat_pointer_notify_frame(owner_->wlr());
}

void Cursor::run_gesture(config::Gesture kind) {
	auto hit = owner_->hit_test(cursor_->x, cursor_->y);
	owner_->handle_mousebind(gesture_.mods,
	                         config::gesture_code(kind, gesture_.fingers),
	                         hit.client);
}

void Cursor::handle_swipe_begin(wlr_pointer_swipe_begin_event* ev) {
	auto& g = gesture_;
	owner_->activity();
	g = {.fingers = ev->fingers, .mods = owner_->mods()};
	using G = config::Gesture;

	for(G k : {G::SwipeLeft, G::SwipeRight, G::SwipeUp, G::SwipeDown})
		g.captured |=
		    owner_->has_bind(g.mods, config::gesture_code(k, g.fingers));

	g.ws = owner_->has_bind(
	    g.mods, config::gesture_code(G::SwipeHorizontal, g.fingers));
	g.captured |= g.ws;

	if(!g.captured)
		wlr_pointer_gestures_v1_send_swipe_begin(
		    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->fingers);
}

void Cursor::handle_swipe_update(wlr_pointer_swipe_update_event* ev) {
	auto& g = gesture_;
	owner_->activity();
	g.dx += ev->dx;
	g.dy += ev->dy;

	if(g.ws && !g.dragging && std::max(std::abs(g.dx), std::abs(g.dy)) > 10) {
		if(std::abs(g.dx) > std::abs(g.dy))
			g.dragging = owner_->shell()->swipe_begin();
		else
			g.ws = false;
	}
	if(g.dragging) owner_->shell()->swipe_update(g.dx, ev->dx);

	if(!g.captured)
		wlr_pointer_gestures_v1_send_swipe_update(
		    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->dx, ev->dy);
}

void Cursor::handle_swipe_end(wlr_pointer_swipe_end_event* ev) {
	auto& g = gesture_;
	owner_->activity();

	if(g.dragging) {
		if(owner_->shell()->swipe_end(ev->cancelled)) owner_->refocus();
		return;
	}

	if(!g.captured)
		return wlr_pointer_gestures_v1_send_swipe_end(
		    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->cancelled);
	const double ax = std::abs(g.dx), ay = std::abs(g.dy);
	if(ev->cancelled || std::max(ax, ay) < 50) return;  // tune to taste
	using G = config::Gesture;
	run_gesture(ax > ay ? (g.dx < 0 ? G::SwipeLeft : G::SwipeRight)
	                    : (g.dy < 0 ? G::SwipeUp : G::SwipeDown));
}

void Cursor::handle_pinch_begin(wlr_pointer_pinch_begin_event* ev) {
	auto& g = gesture_;
	owner_->activity();
	g = {.fingers = ev->fingers, .mods = owner_->mods()};
	using G = config::Gesture;
	for(G k : {G::PinchIn, G::PinchOut})
		g.captured |=
		    owner_->has_bind(g.mods, config::gesture_code(k, g.fingers));
	if(!g.captured)
		wlr_pointer_gestures_v1_send_pinch_begin(
		    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->fingers);
}

void Cursor::handle_pinch_update(wlr_pointer_pinch_update_event* ev) {
	auto& g = gesture_;
	owner_->activity();
	g.scale = ev->scale;  // already relative to the start
	if(!g.captured)
		wlr_pointer_gestures_v1_send_pinch_update(owner_->gestures(),
		                                          owner_->wlr(),
		                                          ev->time_msec,
		                                          ev->dx,
		                                          ev->dy,
		                                          ev->scale,
		                                          ev->rotation);
}

void Cursor::handle_pinch_end(wlr_pointer_pinch_end_event* ev) {
	auto& g = gesture_;
	owner_->activity();
	if(!g.captured)
		return wlr_pointer_gestures_v1_send_pinch_end(
		    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->cancelled);
	if(ev->cancelled) return;
	if(g.scale < 0.8)
		run_gesture(config::Gesture::PinchIn);
	else if(g.scale > 1.25)
		run_gesture(config::Gesture::PinchOut);
}

void Cursor::handle_hold_begin(wlr_pointer_hold_begin_event* ev) {
	wlr_pointer_gestures_v1_send_hold_begin(
	    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->fingers);
}

void Cursor::handle_hold_end(wlr_pointer_hold_end_event* ev) {
	wlr_pointer_gestures_v1_send_hold_end(
	    owner_->gestures(), owner_->wlr(), ev->time_msec, ev->cancelled);
}

}  // namespace uwuwm::input
