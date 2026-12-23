#include <wayland-util.h>
#include "backend/server.hpp"
#include "shell/client.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm {

void UwUCore::init_capture() {
	toplevel_list_ = wlr_ext_foreign_toplevel_list_v1_create(display_, 1);
	auto* src = wlr_ext_foreign_toplevel_image_capture_source_manager_v1_create(
		display_, 1);
	if(src)
		capture_request_.connect(&src->events.new_request,
								 handle_capture_request);
}

void UwUCore::add_toplevel(shell::Client* c) {
	if(!toplevel_list_ || c->toplevel_handle) return;
	wlr_ext_foreign_toplevel_handle_v1_state state{};
	state.title = c->title();
	state.app_id = c->app_id();
	c->toplevel_handle =
		wlr_ext_foreign_toplevel_handle_v1_create(toplevel_list_, &state);
	if(c->toplevel_handle) c->toplevel_handle->data = c;
}

void UwUCore::update_toplevel(shell::Client* c) {
	if(!c->toplevel_handle) return;
	wlr_ext_foreign_toplevel_handle_v1_state state{};
	state.title = c->title();
	state.app_id = c->app_id();
	wlr_ext_foreign_toplevel_handle_v1_update_state(c->toplevel_handle, &state);
}

void UwUCore::remove_toplevel(shell::Client* c) {
	if(!c->toplevel_handle) return;
	wlr_ext_foreign_toplevel_handle_v1_destroy(c->toplevel_handle);
	c->toplevel_handle = nullptr;
}

void UwUCore::handle_capture_request(wl_listener* listener, void* data) {
	UwUCore* self = wl_container_of(listener, self, capture_request_);
	auto* req = static_cast<
		wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request*>(
		data);
	auto* c = static_cast<shell::Client*>(req->toplevel_handle->data);
	if(!c) return;

	if(!c->capture_source)
		c->capture_source =
			wlr_ext_image_capture_source_v1_create_with_scene_node(
				&c->tree()->node,
				self->event_loop_,
				self->allocator_,
				self->renderer_);
	if(c->capture_source)
		wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request_accept(
			req, c->capture_source);
}

}  // namespace uwuwm

