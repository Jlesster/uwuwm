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
	border_ = wlr_scene_rect_create(tree_, 0, 0, border_unfocused_);
	if(border_) wlr_scene_node_lower_to_bottom(&border_->node);
}

void Client::update_clip() {
	if(!content_ || inner_w_ <= 0 || inner_h_ <= 0) return;
	const wlr_box clip = clip_box();
	wlr_scene_subsurface_tree_set_clip(&content_->node, &clip);
	paint();
}

namespace {

struct Round {
	wlr_surface* root;
	int w, h;
	fx_corner_radii r;
};

void round_buffer(wlr_scene_buffer* buf, int x, int y, void* data) {
	const auto& o = *static_cast<Round*>(data);
	auto* s = wlr_scene_surface_try_from_buffer(buf);
	if(!s || wlr_surface_get_root_surface(s->surface) != o.root)
		return;	 // popups
	const bool l = x <= 0, t = y <= 0;
	const bool r = x + buf->dst_width >= o.w, b = y + buf->dst_height >= o.h;
	wlr_scene_buffer_set_corner_radii(
		buf,
		corner_radii_new(t && l ? o.r.top_left : 0,
						 t && r ? o.r.top_right : 0,
						 b && r ? o.r.bottom_right : 0,
						 b && l ? o.r.bottom_left : 0));
}

}  // namespace

void Client::paint() {
	const int w = inner_w_, h = inner_h_, b = border_width();
	if(w <= 0 || h <= 0) return;
	const fx_corner_radii r = fullscreen_ ? corner_radii_none() : radii_;

	if(border_) {
		auto outer = [b](int v) { return v ? v + b : 0; };
		wlr_scene_rect_set_size(border_, w + 2 * b, h + 2 * b);
		wlr_scene_node_set_position(&border_->node, -b, -b);
		wlr_scene_rect_set_corner_radii(border_,
										corner_radii_new(outer(r.top_left),
														 outer(r.top_right),
														 outer(r.bottom_right),
														 outer(r.bottom_left)));
		wlr_scene_rect_set_clipped_region(border_,
										  {
											  {b, b, w, h},
												 r
		  });
	}
	if(content_) {
		Round o{surface(), w, h, r};
		wlr_scene_node_for_each_buffer(&content_->node, round_buffer, &o);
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
