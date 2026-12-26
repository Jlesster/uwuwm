#include <wayland-server-core.h>
#include <wayland-util.h>
#include <fstream>
#include <ios>
#include <iostream>
#include <memory>
#include <ostream>
#include <utility>
#include "backend/server.hpp"
#include "shell/client.hpp"
#include "shell/monitor.hpp"
#include "shell/task_handle.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm {

void UwUCore::init_capture() {
	toplevel_list_ = wlr_ext_foreign_toplevel_list_v1_create(display_, 1);
	auto* src = wlr_ext_foreign_toplevel_image_capture_source_manager_v1_create(
		display_, 1);
	if(src)
		capture_request_.connect(
			&src->events.new_request, this, &UwUCore::handle_capture_request);
	task_manager_ = wlr_foreign_toplevel_manager_v1_create(display_);
	if(!task_manager_)
		std::cerr << "[ERROR] Failed to create foreign task manager"
				  << std::endl;
}

void UwUCore::add_toplevel(shell::Client* c) {
	if(c->toplevel_handle || c->task) return;

	if(toplevel_list_) {
		wlr_ext_foreign_toplevel_handle_v1_state state{};
		state.title = c->title();
		state.app_id = c->app_id();
		c->toplevel_handle =
			wlr_ext_foreign_toplevel_handle_v1_create(toplevel_list_, &state);
		if(c->toplevel_handle) c->toplevel_handle->data = c;
	}

	if(!task_manager_) return;
	auto t = std::make_unique<shell::TaskHandle>();
	t->handle = wlr_foreign_toplevel_handle_v1_create(task_manager_);
	if(!t->handle) return;

	auto* h = t->handle;
	wlr_foreign_toplevel_handle_v1_set_title(h, c->title());
	wlr_foreign_toplevel_handle_v1_set_app_id(h, c->app_id());
	wlr_foreign_toplevel_handle_v1_set_activated(h, c->active());
	wlr_foreign_toplevel_handle_v1_set_fullscreen(h, c->fullscreen());
	wlr_foreign_toplevel_handle_v1_set_maximized(h, c->maximized());
	if(c->monitor())
		wlr_foreign_toplevel_handle_v1_output_enter(h, c->monitor()->output);

	t->activate.connect(&h->events.request_activate, [this, c](void*) {
		if(shell_->hooks.activate) shell_->hooks.activate(c);  // checks lock
	});
	t->close.connect(&h->events.request_close, [c](void*) { c->close(); });
	t->fullscreen.connect(&h->events.request_fullscreen, [this, c](void* d) {
		auto* ev =
			static_cast<wlr_foreign_toplevel_handle_v1_fullscreen_event*>(d);
		shell_->set_fullscreen(c, ev->fullscreen);
	});
	t->maximize.connect(&h->events.request_maximize, [this, c](void* d) {
		auto* ev =
			static_cast<wlr_foreign_toplevel_handle_v1_maximized_event*>(d);
		shell_->set_maximized(c, ev->maximized);
	});
	c->task = std::move(t);
}

void UwUCore::update_toplevel(shell::Client* c) {
	if(c->task) {
		wlr_foreign_toplevel_handle_v1_set_title(c->task->handle, c->title());
		wlr_foreign_toplevel_handle_v1_set_app_id(c->task->handle, c->app_id());
	}

	if(!c->toplevel_handle) return;
	wlr_ext_foreign_toplevel_handle_v1_state state{};
	state.title = c->title();
	state.app_id = c->app_id();
	wlr_ext_foreign_toplevel_handle_v1_update_state(c->toplevel_handle, &state);
}

void UwUCore::remove_toplevel(shell::Client* c) {
	if(c->capture_scene) {
		wlr_scene_node_destroy(&c->capture_scene->tree.node);
		c->capture_scene = nullptr;
		c->capture_tree = nullptr;
		c->capture_source = nullptr;
	}

	c->task.reset();

	if(!c->toplevel_handle) return;
	wlr_ext_foreign_toplevel_handle_v1_destroy(c->toplevel_handle);
	c->toplevel_handle = nullptr;
}

int UwUCore::kick_capture() {
	for(auto* c : shell_->clients()) {
		if(!c->capture_tree || !c->capture_scene) continue;

		wlr_scene_node_set_enabled(&c->capture_tree->node, false);
		wlr_scene_node_set_enabled(&c->capture_tree->node, true);

		wlr_scene_output* so;
		wl_list_for_each(so, &c->capture_scene->outputs, link) {
			wlr_output_send_frame(so->output);
		}
	}
	if(--kicks_left_ > 0) wl_event_source_timer_update(capture_kick_, 250);
	return 0;
}

void UwUCore::handle_capture_request(
	wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request* req) {
	auto* c = static_cast<shell::Client*>(req->toplevel_handle->data);
	if(!c) return;

	if(!c->capture_source) {
		c->capture_scene = wlr_scene_create();
		if(!c->capture_scene) return;
		c->capture_tree = c->create_capture_tree(&c->capture_scene->tree);
		if(c->capture_tree)
			c->capture_source =
				wlr_ext_image_capture_source_v1_create_with_scene_node(
					&c->capture_scene->tree.node,
					event_loop_,
					allocator_,
					renderer_);
	}

	if(c->capture_source)
		wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request_accept(
			req, c->capture_source);

	if(!capture_kick_)
		capture_kick_ = wl_event_loop_add_timer(
			event_loop_,
			[](void* data) {
				return static_cast<UwUCore*>(data)->kick_capture();
			},
			this);
	kicks_left_ = 20;
	wl_event_source_timer_update(capture_kick_, 250);
}

}  // namespace uwuwm
