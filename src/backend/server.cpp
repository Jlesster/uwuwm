#include "backend/server.hpp"

#include "backend/output.hpp"
#include "input/cursor.hpp"
#include "input/seat.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wayland-util.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <unistd.h>
#include <xkbcommon/xkbcommon.h>
#include <csignal>
#include <ctime>
#include <iostream>
#include <memory>

namespace uwuwm {
namespace {};

UwUCore::~UwUCore() { cleanup(); }

bool UwUCore::init() {
	signal(SIGCHLD, SIG_IGN);

	display_ = wl_display_create();
	if(!display_) {
		std::cerr << "[ERROR] Failed to create display" << std::endl;
		return false;
	}

	event_loop_ = wl_display_get_event_loop(display_);
	backend_ = wlr_backend_autocreate(event_loop_, &session_);
	if(!backend_) {
		std::cerr << "[ERROR] Failed to create backend" << std::endl;
		return false;
	}

	renderer_ = wlr_renderer_autocreate(backend_);
	if(!renderer_) {
		std::cerr << "[ERROR] Failed to create renderer" << std::endl;
		return false;
	}

	if(!wlr_renderer_init_wl_display(renderer_, display_)) {
		std::cerr << "[ERROR] Failed to init renderer for display" << std::endl;
		return false;
	}

	allocator_ = wlr_allocator_autocreate(backend_, renderer_);
	if(!allocator_) {
		std::cerr << "[ERROR] Failed to create allocator" << std::endl;
		return false;
	}

	compositor_ = wlr_compositor_create(display_, 6, renderer_);
	if(!compositor_) {
		std::cerr << "[ERROR] Failed to create compositor" << std::endl;
		return false;
	}

	wlr_subcompositor_create(display_);
	wlr_data_device_manager_create(display_);
	wlr_primary_selection_v1_device_manager_create(display_);
	wlr_viewporter_create(display_);
	wlr_fractional_scale_manager_v1_create(display_, 1);
	wlr_single_pixel_buffer_manager_v1_create(display_);
	wlr_xdg_decoration_manager_v1_create(display_);

	scene_ = wlr_scene_create();
	if(!scene_) {
		std::cerr << "[ERROR] failed to create scene" << std::endl;
		return false;
	}

	output_layout_ = wlr_output_layout_create(display_);
	if(!output_layout_) {
		std::cerr << "[ERROR] failed to create output layout" << std::endl;
		return false;
	}

	wlr_xdg_output_manager_v1_create(display_, output_layout_);

	scene_layout_ = wlr_scene_attach_output_layout(scene_, output_layout_);

	new_output_.connect(&backend_->events.new_output, handle_new_output);

	seat_ = input::Seat::create(display_, backend_, output_layout_);
	if(!seat_) {
		std::cerr << "[ERROR] Failed to create seat" << std::endl;
		return false;
	}
	seat_->set_keybind_handler([this](uint32_t mods, xkb_keysym_t sym) {
		return handle_keybind(mods, sym);
	});

	shell_ = shell::Shell::create(display_, &scene_->tree);
	if(!shell_) {
		std::cerr << "[ERROR] Failed to create shell" << std::endl;
		return false;
	}

	seat_->set_hit_test(
		[this](double x, double y) { return shell_->hit_test(x, y); });

	shell_->hooks.map = [this](shell::Client* c) { seat_->focus(c); };
	shell_->hooks.unmap = [this](shell::Client* c) {
		if(seat_->focused() == c) seat_->focus(seat_->previous_focus(c));
	};
	shell_->hooks.destroy = [this](shell::Client* c) { seat_->forget(c); };
	shell_->hooks.focused = [this]() { return seat_->focused(); };
	shell_->hooks.cursor_pos = [this]() { return seat_->cursor_pos(); };
	seat_->set_shell(shell_.get());

	SOCKET_NAME = "wayland-uwu";
	SOCKET = wl_display_add_socket(display_, SOCKET_NAME);
	if(SOCKET == -1) {
		std::cerr << "[ERROR] Failed to create socket" << std::endl;
		return false;
	}

	return true;
}

void UwUCore::run() {
	if(!wlr_backend_start(backend_)) {
		std::cerr << "[ERROR] Failed to start backend" << std::endl;
		return;
	}
	setenv("WAYLAND_DISPLAY", SOCKET_NAME, 1);
	wl_display_run(display_);
}

void UwUCore::cleanup() {
	if(display_) wl_display_destroy_clients(display_);
	outputs_.clear();
	new_output_.disconnect();
	shell_.reset();
	seat_.reset();
	if(scene_) wlr_scene_node_destroy(&scene_->tree.node);
	if(output_layout_) wlr_output_layout_destroy(output_layout_);
	if(backend_) wlr_backend_destroy(backend_);
	if(display_) wl_display_destroy(display_);
}

void UwUCore::handle_new_output(wl_listener* listener, void* data) {
	UwUCore* server = wl_container_of(listener, server, new_output_);
	wlr_output* wlr_out = static_cast<wlr_output*>(data);

	if(!wlr_output_init_render(
		   wlr_out, server->allocator_, server->renderer_)) {
		std::cerr << "[ERROR] failed to init render for output" << std::endl;
		return;
	}

	auto out = std::make_unique<Output>(server, wlr_out);

	wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);

	wlr_output_mode* mode = wlr_output_preferred_mode(wlr_out);
	if(mode) wlr_output_state_set_mode(&state, mode);

	wlr_output_commit_state(wlr_out, &state);
	wlr_output_state_finish(&state);

	out->scene_output = wlr_scene_output_create(server->scene_, wlr_out);
	auto* l_output =
		wlr_output_layout_add_auto(server->output_layout_, wlr_out);
	wlr_scene_output_layout_add_output(
		server->scene_layout_, l_output, out->scene_output);

	out->frame.connect(&wlr_out->events.frame, handle_frame);
	out->request_state.connect(&wlr_out->events.request_state,
							   handle_request_state);
	out->destroy.connect(&wlr_out->events.destroy, handle_destroy);

	server->outputs_.push_back(std::move(out));
	server->update_area();
}

void UwUCore::update_area() {
	if(!shell_ || !output_layout_) return;
	wlr_box box;
	wlr_output_layout_get_box(output_layout_, nullptr, &box);
	if(box.width > 0 && box.height > 0)
		shell_->set_area({box.x, box.y, box.width, box.height});
}

void UwUCore::handle_frame(wl_listener* listener, void* data) {
	Output* out = wl_container_of(listener, out, frame);
	wlr_scene_output_commit(out->scene_output, nullptr);

	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(out->scene_output, &now);
}

void UwUCore::handle_destroy(wl_listener* listener, void*) {
	Output* out = wl_container_of(listener, out, destroy);
	UwUCore* server = out->owner_;
	const bool was_nested = wlr_output_is_wl(out->output);

	wlr_output_layout_remove(server->output_layout_, out->output);

	std::erase_if(server->outputs_,
				  [out](const std::unique_ptr<Output>& output) {
					  return output.get() == out;
				  });

	server->update_area();

	if(was_nested && server->outputs_.empty())
		wl_display_terminate(server->display_);
}

void UwUCore::handle_request_state(wl_listener* listener, void* data) {
	Output* out = wl_container_of(listener, out, request_state);
	auto* event = static_cast<wlr_output_event_request_state*>(data);

	wlr_output_commit_state(event->output, event->state);

	out->owner_->update_area();
}

bool UwUCore::handle_keybind(uint32_t mods, xkb_keysym_t sym) {
	if(mods & WLR_MODIFIER_ALT) {

		if(sym == XKB_KEY_q) {
			if(auto* c = seat_->focused()) c->close();
			return true;
		}

		if(sym == XKB_KEY_Return) {
			if(fork() == 0) {
				setsid();
				execl("/bin/sh", "sh", "-c", "kitty", nullptr);
				_exit(1);
			}
			return true;
		}

		if(sym == XKB_KEY_Escape) {
			wl_display_terminate(display_);
			return true;
		}

		if(sym == XKB_KEY_space) {
			if(mods & WLR_MODIFIER_SHIFT) {
				if(auto* c = seat_->focused())
					shell_->set_floating(c, !c->floating());
			} else {
				shell_->toggle_layout();
			}
			return true;
		}

		if(sym == XKB_KEY_f) {
			if(auto* c = seat_->focused())
				shell_->set_fullscreen(c, !c->fullscreen());
			return true;
		}

		if(sym == XKB_KEY_j || sym == XKB_KEY_k) {
			if(auto* f = seat_->focused(); f && f->fullscreen())
				shell_->set_fullscreen(f, false);
			if(auto* n =
				   shell_->neighbor(seat_->focused(), sym = XKB_KEY_j ? 1 : -1))
				seat_->focus(n);
			return true;
		}

		int ws = -1;
		if(sym >= XKB_KEY_1 && sym <= XKB_KEY_9) {
			ws = static_cast<int>(sym - XKB_KEY_1);
		} else {
			static const xkb_keysym_t shifted[9] = {XKB_KEY_exclam,
													XKB_KEY_at,
													XKB_KEY_numbersign,
													XKB_KEY_dollar,
													XKB_KEY_percent,
													XKB_KEY_asciicircum,
													XKB_KEY_ampersand,
													XKB_KEY_asterisk,
													XKB_KEY_parenleft};
			for(int i = 0; i < 9; ++i)
				if(sym == shifted[i]) ws = i;
		}
		if(ws >= 0) {
			if(mods & WLR_MODIFIER_SHIFT)
				shell_->move_to_workspace(seat_->focused(), ws);
			else shell_->switch_workspace(ws);
			seat_->focus(seat_->previous_focus());
			return true;
		}
	}
	return false;
}

}  // namespace uwuwm
