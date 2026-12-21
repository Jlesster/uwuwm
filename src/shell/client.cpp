#include "shell/client.hpp"
#include <wayland-server-core.h>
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

	c->tree_ = wlr_scene_xdg_surface_create(parent, toplevel->base);
	if(!c->tree_) return nullptr;
	c->tree_->node.data = c.get();
	toplevel->base->data = c->tree_;

	for(auto*& r : c->border_)
		r = wlr_scene_rect_create(c->tree_, 0, 0, kBorderUnfocused);

	wlr_surface* surf = toplevel->base->surface;
	c->map_.connect(&surf->events.map, handle_map);
	c->unmap_.connect(&surf->events.unmap, handle_unmap);
	c->commit_.connect(&surf->events.commit, handle_commit);
	c->destroy_.connect(&toplevel->events.destroy, handle_destroy);
	c->request_maximize_.connect(&toplevel->events.request_maximize,
								 handle_request_maximize);
	c->request_fullscreen_.connect(&toplevel->events.request_fullscreen,
								   handle_request_fullscreen);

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

}  // namespace uwuwm::shell
