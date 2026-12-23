#include "shell/x_client.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>

#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

std::unique_ptr<Client> XClient::create(Shell* owner,
										wlr_xwayland_surface* xs,
										wlr_scene_tree* parent) {
	std::unique_ptr<XClient> c(new XClient(owner, xs));
	if(!c->init_tree(parent)) return nullptr;
	c->init_borders();

	c->associate_.connect(&xs->events.associate, handle_associate);
	c->dissociate_.connect(&xs->events.dissociate, handle_dissociate);
	c->destroy_.connect(&xs->events.destroy, handle_destroy);
	c->moved_.connect(&xs->events.set_geometry, handle_moved);
	c->request_configure_.connect(&xs->events.request_configure,
								  handle_request_configure);
	c->request_fullscreen_.connect(&xs->events.request_fullscreen,
								   handle_request_fullscreen);
	c->request_activate_.connect(&xs->events.request_activate,
								 handle_request_activate);
	c->set_title_.connect(&xs->events.set_title, handle_retitle_title);
	c->set_class_.connect(&xs->events.set_class, handle_retitle_class);

	return c;
}

Rect XClient::constrain(Rect r) const {
	const auto* s = xs_->size_hints;
	if(!s) return r;
	const int b2 = 2 * border_width_;
	auto hint = [b2](int v) { return std::min(v, 1 << 16) + b2; };
	if(s->min_width > 0) r.w = std::max(r.w, hint(s->min_width));
	if(s->min_height > 0) r.h = std::max(r.h, hint(s->min_height));
	if(s->max_width > 0) r.w = std::min(r.w, hint(s->max_width));
	if(s->max_height > 0) r.h = std::min(r.h, hint(s->max_height));
	return r;
}

void XClient::handle_associate(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, associate_);
	self->map_.connect(&self->xs_->surface->events.map, handle_map);
	self->unmap_.connect(&self->xs_->surface->events.unmap, handle_unmap);
}

void XClient::handle_dissociate(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, dissociate_);
	self->map_.disconnect();
	self->unmap_.disconnect();
}

void XClient::handle_map(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, map_);

	if(self->xs_->override_redirect) {
		self->unmanaged_ = wlr_scene_subsurface_tree_create(
			self->owner_->unmanaged_layer(), self->xs_->surface);
		if(self->unmanaged_)
			wlr_scene_node_set_position(
				&self->unmanaged_->node, self->xs_->x, self->xs_->y);
		return;
	}

	self->content_ =
		wlr_scene_subsurface_tree_create(self->tree_, self->xs_->surface);
	if(!self->content_) return;
	self->mapped_ = true;
	self->owner_->client_mapped(self);
}

void XClient::handle_unmap(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, unmap_);

	if(self->unmanaged_) {
		wlr_scene_node_destroy(&self->unmanaged_->node);
		self->unmanaged_ = nullptr;
		return;
	}

	if(!self->mapped_) return;
	self->mapped_ = false;
	self->owner_->client_unmapped(self);
	wlr_scene_node_destroy(&self->content_->node);
	self->content_ = nullptr;
}

void XClient::handle_destroy(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, destroy_);
	self->owner_->client_destroyed(self);
}

void XClient::handle_moved(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, moved_);
	if(self->unmanaged_)
		wlr_scene_node_set_position(
			&self->unmanaged_->node, self->xs_->x, self->xs_->y);
}

void XClient::handle_request_configure(wl_listener* listener, void* data) {
	XClient* self = wl_container_of(listener, self, request_configure_);
	auto* ev = static_cast<wlr_xwayland_surface_configure_event*>(data);
	if(!self->mapped_) {
		wlr_xwayland_surface_configure(
			self->xs_, ev->x, ev->y, ev->width, ev->height);
	} else if(self->floating_ && !self->fullscreen_) {
		const int b = self->border_width_;
		self->set_geometry(
			{ev->x - b, ev->y - b, ev->width + 2 * b, ev->height + 2 * b},
			false);
	} else {
		self->refresh_configure();
	}
}

void XClient::handle_request_fullscreen(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, request_fullscreen_);
	self->owner_->set_fullscreen(self, self->xs_->fullscreen);
}

void XClient::handle_request_activate(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, request_activate_);
	if(self->mapped_ && self->owner_->hooks.activate)
		self->owner_->hooks.activate(self);
}

void XClient::handle_retitle_title(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, set_title_);
	if(self->owner_->hooks.retitled) self->owner_->hooks.retitled(self);
}

void XClient::handle_retitle_class(wl_listener* listener, void*) {
	XClient* self = wl_container_of(listener, self, set_class_);
	if(self->owner_->hooks.retitled) self->owner_->hooks.retitled(self);
}

}  // namespace uwuwm::shell
