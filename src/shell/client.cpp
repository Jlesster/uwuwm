#include "shell/client.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>

#include "config/config.hpp"
#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"
#include "wlr/util/edges.h"

namespace uwuwm::shell {

bool Client::init_tree(wlr_scene_tree* parent) {
	tree_ = wlr_scene_tree_create(parent);
	if(!tree_) return false;
	tree_->node.data = this;

	const config::Config& cfg = owner_->config();
	border_width_ = cfg.border_width;
	std::copy_n(cfg.border_focused, 4, border_focused_);
	std::copy_n(cfg.border_unfocused, 4, border_unfocused_);
	return true;
}

void Client::init_borders() {
	for(auto*& r : border_)
		r = wlr_scene_rect_create(tree_, 0, 0, border_unfocused_);
}

void Client::update_clip() {
	if(!content_ || inner_w_ <= 0 || inner_h_ <= 0) return;
	const wlr_box clip = clip_box();
	wlr_scene_subsurface_tree_set_clip(&content_->node, &clip);
}

void Client::layout_border(int w, int h) {
	const int b = border_width_;
	const Rect rects[4] = {
		{-b, -b, w + 2 * b, b},
		{-b, h,	 w + 2 * b, b},
		{-b, 0,	 b,			h},
		{w,	 0,	 b,			h},
	};
	for(int i = 0; i < 4; ++i) {
		if(!border_[i]) continue;
		wlr_scene_rect_set_size(border_[i], rects[i].w, rects[i].h);
		wlr_scene_node_set_position(&border_[i]->node, rects[i].x, rects[i].y);
	}
}

std::unique_ptr<Client> XdgClient::create(Shell* owner,
										  wlr_xdg_toplevel* toplevel,
										  wlr_scene_tree* parent) {
	std::unique_ptr<XdgClient> c(new XdgClient(owner, toplevel));
	if(!c->init_tree(parent)) return nullptr;

	c->content_ = wlr_scene_xdg_surface_create(c->tree_, toplevel->base);
	if(!c->content_) return nullptr;
	c->init_borders();

	toplevel->base->data = c->tree_;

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

void XdgClient::set_decoration(wlr_xdg_toplevel_decoration_v1* deco) {
	decoration_ = deco;
	decoration_mode_.connect(&deco->events.request_mode,
							 handle_decoration_mode);
	decoration_destroy_.connect(&deco->events.destroy,
								handle_decoration_destroy);
	apply_decoration_mode();
}

void XdgClient::apply_decoration_mode() {
	if(decoration_ && toplevel_->base->initialized)
		wlr_xdg_toplevel_decoration_v1_set_mode(
			decoration_, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

void XdgClient::handle_decoration_mode(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, decoration_mode_);
	self->apply_decoration_mode();
}

void XdgClient::handle_decoration_destroy(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, decoration_destroy_);
	self->decoration_mode_.disconnect();
	self->decoration_destroy_.disconnect();
	self->decoration_ = nullptr;
}

void XdgClient::handle_map(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, map_);
	self->mapped_ = true;
	self->owner_->client_mapped(self);
}

void XdgClient::handle_unmap(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, unmap_);
	self->mapped_ = false;
	self->owner_->client_unmapped(self);
}

void XdgClient::handle_commit(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, commit_);
	if(self->toplevel_->base->initial_commit) {
		if(self->fullscreen_)
			wlr_xdg_toplevel_set_fullscreen(self->toplevel_, true);
		wlr_xdg_toplevel_set_tiled(self->toplevel_,
								   WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
									   WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
		wlr_xdg_toplevel_set_size(self->toplevel_, 0, 0);
		self->apply_decoration_mode();
	}
	self->update_clip();
}

void XdgClient::handle_request_maximize(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, request_maximize_);
	if(self->toplevel_->base->initialized)
		wlr_xdg_surface_schedule_configure(self->toplevel_->base);
}

void XdgClient::handle_request_fullscreen(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, request_fullscreen_);
	self->owner_->set_fullscreen(self, self->toplevel_->requested.fullscreen);
}

void XdgClient::handle_destroy(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, destroy_);
	self->owner_->client_destroyed(self);
}

void XdgClient::handle_request_move(wl_listener* listener, void* data) {
	XdgClient* self = wl_container_of(listener, self, request_move_);
	auto* ev = static_cast<wlr_xdg_toplevel_move_event*>(data);
	if(self->owner_->hooks.request_move)
		self->owner_->hooks.request_move(self, ev->serial);
}

void XdgClient::handle_request_resize(wl_listener* listener, void* data) {
	XdgClient* self = wl_container_of(listener, self, request_resize_);
	auto* ev = static_cast<wlr_xdg_toplevel_resize_event*>(data);
	if(self->owner_->hooks.request_resize)
		self->owner_->hooks.request_resize(self, ev->edges, ev->serial);
}

void XdgClient::handle_request_minimize(wl_listener* listener, void*) {
	XdgClient* self = wl_container_of(listener, self, request_minimize_);
	if(self->toplevel_->base->initialized)
		wlr_xdg_surface_schedule_configure(self->toplevel_->base);
}

}  // namespace uwuwm::shell
