#include "shell/client.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>

#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"
#include "wlr/util/edges.h"

namespace uwuwm::shell {

std::unique_ptr<Client> Client::create(Shell* owner,
									   wlr_xdg_toplevel* toplevel,
									   wlr_scene_tree* parent) {
	std::unique_ptr<Client> c(new Client(owner, toplevel));

	c->tree_ = wlr_scene_tree_create(parent);
	if(!c->tree_) return nullptr;
	c->tree_->node.data = c.get();

	c->content_ = wlr_scene_xdg_surface_create(c->tree_, toplevel->base);
	if(!c->content_) return nullptr;

	toplevel->base->data = c->tree_;

	const config::Config& cfg = owner->config();
	c->border_width_ = cfg.border_width;
	std::copy_n(cfg.border_focused, 4, c->border_focused_);
	std::copy_n(cfg.border_unfocused, 4, c->border_unfocused_);
	for(auto*& r : c->border_)
		r = wlr_scene_rect_create(c->tree_, 0, 0, c->border_unfocused_);

	wlr_surface* surf = toplevel->base->surface;
	c->map_.connect(&surf->events.map, handle_map);
	c->unmap_.connect(&surf->events.unmap, handle_unmap);
	c->commit_.connect(&surf->events.commit, handle_commit);
	c->destroy_.connect(&toplevel->events.destroy, handle_destroy);
	c->request_maximize_.connect(&toplevel->events.request_maximize,
								 handle_request_maximize);
	c->request_fullscreen_.connect(&toplevel->events.request_fullscreen,
								   handle_request_fullscreen);
	c->request_move_.connect(&toplevel->events.request_move,
							 handle_request_move);
	c->request_resize_.connect(&toplevel->events.request_resize,
							   handle_request_resize);
	c->request_minimize_.connect(&toplevel->events.request_minimize,
								 handle_request_minimize);

	return c;
}

void Client::handle_map(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, map_);
	self->mapped_ = true;
	self->owner_->client_mapped(self);
}

void Client::handle_unmap(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, unmap_);
	self->mapped_ = false;
	self->owner_->client_unmapped(self);
}

void Client::handle_commit(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, commit_);
	if(self->toplevel_->base->initial_commit) {
		wlr_xdg_toplevel_set_tiled(self->toplevel_,
								   WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
									   WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
		wlr_xdg_toplevel_set_size(self->toplevel_, 0, 0);
	}
	self->update_clip();
}

void Client::handle_request_maximize(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, request_maximize_);
	if(self->toplevel_->base->initialized)
		wlr_xdg_surface_schedule_configure(self->toplevel_->base);
}

void Client::handle_request_fullscreen(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, request_fullscreen_);
	self->owner_->set_fullscreen(self, self->toplevel_->requested.fullscreen);
}

void Client::handle_destroy(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, destroy_);
	self->owner_->client_destroyed(self);
}

void Client::handle_request_move(wl_listener* listener, void* data) {
	Client* self = wl_container_of(listener, self, request_move_);
	auto* ev = static_cast<wlr_xdg_toplevel_move_event*>(data);
	if(self->owner_->hooks.request_move)
		self->owner_->hooks.request_move(self, ev->serial);
}

void Client::handle_request_resize(wl_listener* listener, void* data) {
	Client* self = wl_container_of(listener, self, request_resize_);
	auto* ev = static_cast<wlr_xdg_toplevel_resize_event*>(data);
	if(self->owner_->hooks.request_resize)
		self->owner_->hooks.request_resize(self, ev->edges, ev->serial);
}

void Client::handle_request_minimize(wl_listener* listener, void*) {
	Client* self = wl_container_of(listener, self, request_minimize_);
	if(self->toplevel_->base->initialized)
		wlr_xdg_surface_schedule_configure(self->toplevel_->base);
}

}  // namespace uwuwm::shell
