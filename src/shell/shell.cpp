#include "shell/shell.hpp"
#include <wayland-server-core.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include "shell/client.hpp"
#include "shell/layout.hpp"
#include "shell/popup.hpp"
#include "shell/workspace.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"

namespace uwuwm::shell {

std::unique_ptr<Shell> Shell::create(wl_display* display,
									 wlr_scene_tree* layer) {
	std::unique_ptr<Shell> s(new Shell());
	// IMMEDIATE FUCKIGN RENDERING DONT FUCKING FORGET INIT ORDER MATTERS FAGGOT
	s->layer_ = layer;
	s->windows_layer_ = wlr_scene_tree_create(layer);
	s->floating_layer_ = wlr_scene_tree_create(layer);
	s->fullscreen_layer_ = wlr_scene_tree_create(layer);
	s->xdg_shell_ = wlr_xdg_shell_create(display, 6);
	if(!s->xdg_shell_) return nullptr;

	s->new_toplevel_.connect(&s->xdg_shell_->events.new_toplevel,
							 handle_new_toplevel);
	s->new_popup_.connect(&s->xdg_shell_->events.new_popup, handle_new_popup);
	return s;
}

void Shell::handle_new_toplevel(wl_listener* listener, void* data) {
	Shell* self = wl_container_of(listener, self, new_toplevel_);
	auto* toplevel = static_cast<wlr_xdg_toplevel*>(data);

	auto c = Client::create(self, toplevel, self->windows_layer_);
	if(!c) {
		std::cerr << "[ERROR] Failed to create client" << std::endl;
		return;
	}
	self->clients_.push_back(std::move(c));
}

void Shell::client_mapped(Client* c) {
	std::cerr << "[INFO] map: '" << c->title() << "' (" << c->app_id() << ")\n";
	c->set_workspace(current_);
	c->set_visible(true);

	Workspace& ws = workspaces_[current_];

	Client* focus = hooks.focused ? hooks.focused() : nullptr;
	if(focus &&
	   (focus == c || !focus->visible() || focus->workspace() != current_))
		focus = nullptr;

	if(hooks.cursor_pos) {
		const auto [cx, cy] = hooks.cursor_pos();
		Client* best = nullptr;
		double best_d = 24.0 * 24.0 + 1.0;
		for(Client* o : ws.clients) {
			const Rect& b = o->box();
			const double dx = std::max({b.x - cx, 0.0, cx - (b.x + b.w)});
			const double dy = std::max({b.y - cy, 0.0, cy - (b.y + b.h)});
			const double d = dx * dx + dy * dy;
			if(d < best_d) {
				best_d = d;
				best = o;
			}
		}
		if(best) {
			focus = best;
			ws.layout->hint_cursor(cx, cy);
		}
	}

	const std::vector<Client*> snapshot = ws.clients;
	for(Client* o : snapshot)
		if(o->fullscreen()) set_fullscreen(o, false);

	ws.clients.insert(ws.clients.begin(), c);
	ws.layout->client_added(ws, c, focus);
	if(c->toplevel()->requested.fullscreen) set_fullscreen(c, true);
	if(c->toplevel()->parent) set_floating(c, true);
	arrange();
	if(hooks.map) hooks.map(c);
}

void Shell::client_unmapped(Client* c) {
	std::cerr << "[INFO] unmap: '" << c->title() << std::endl;
	Workspace& ws = workspaces_[c->workspace()];
	ws.layout->client_removed(ws, c);
	std::erase(ws.clients, c);
	std::erase(ws.floating, c);
	if(c->workspace() == current_) arrange();
	if(hooks.unmap) hooks.unmap(c);
}

void Shell::client_destroyed(Client* c) {
	std::cerr << "[INFO] destroy client" << std::endl;
	for(auto& ws : workspaces_) {
		ws.layout->client_removed(ws, c);
		std::erase(ws.clients, c);
		std::erase(ws.floating, c);
	}
	if(hooks.destroy) hooks.destroy(c);
	std::erase_if(clients_, [c](const std::unique_ptr<Client>& p) {
		return p.get() == c;
	});
}

void Shell::set_area(const Rect& area) {
	area_ = area;
	arrange();
}

void Shell::arrange() {
	Workspace& ws = workspaces_[current_];
	ws.layout->arrange(ws, area_);
	for(Client* c : ws.floating)
		if(c->fullscreen()) c->set_geometry(c->box());
	for(Client* c : ws.all())
		if(c->fullscreen()) c->set_fullscreen_geometry(area_);
}

void Shell::set_fullscreen(Client* c, bool on) {
	if(!c) return;
	if(c->fullscreen() == on) {
		if(c->toplevel()->base->initialized)
			wlr_xdg_surface_schedule_configure(c->toplevel()->base);
		return;
	}

	c->set_fullscreen(on);
	wlr_scene_node_reparent(&c->tree()->node, layer_for(c));
	if(on) c->raise();
	if(c->mapped()) arrange();
}

wlr_scene_tree* Shell::layer_for(const Client* c) const {
	if(c->fullscreen()) return fullscreen_layer_;
	if(c->floating()) return floating_layer_;
	return windows_layer_;
}

void Shell::set_floating(Client* c, bool on) {
	if(!c || c->floating() == on) return;
	if(c->fullscreen()) set_fullscreen(c, false);

	Workspace& ws = workspaces_[c->workspace()];
	if(on) {
		ws.layout->client_removed(ws, c);
		std::erase(ws.clients, c);
		ws.floating.push_back(c);
		c->set_floating(true);

		Rect r = c->box();
		if(r.w <= 0 || r.h <= 0) {
			const wlr_box& geo = c->toplevel()->base->geometry;
			const int bw = 2 * c->border_width();
			const int w =
				std::clamp(geo.width > 0 ? geo.width : 640, 1, area_.w) + bw;
			const int h =
				std::clamp(geo.height > 0 ? geo.height : 480, 1, area_.h) + bw;
			r = {
				area_.x + (area_.w - w) / 2, area_.y + (area_.h - h) / 2, w, h};
		}
		c->set_geometry(r);
	} else {
		std::erase(ws.floating, c);
		c->set_floating(false);
		Client* focus = hooks.focused ? hooks.focused() : nullptr;
		ws.clients.insert(ws.clients.begin(), c);
		ws.layout->client_added(ws, c, focus);
	}

	wlr_scene_node_reparent(&c->tree()->node, layer_for(c));
	c->raise();
	if(c->workspace() == current_) arrange();
}

void Shell::toggle_layout() {
	Workspace& ws = workspaces_[current_];
	if(ws.layout->name() == "dwindle")
		ws.layout = std::make_unique<MasterStack>();
	else ws.layout = std::make_unique<DwindleLayout>();

	const std::vector<Client*> order = ws.clients;
	for(Client* c : order) {
		ws.layout->client_added(ws, c, nullptr);
		ws.layout->arrange(ws, area_);
	}
	arrange();
}

void Shell::switch_workspace(size_t idx) {
	if(idx >= workspaces_.size() || idx == current_) return;
	for(Client* c : workspaces_[current_].all()) c->set_visible(false);
	current_ = idx;
	for(Client* c : workspaces_[current_].all()) c->set_visible(true);
	arrange();
}

void Shell::move_to_workspace(Client* c, size_t idx) {
	if(!c || idx >= workspaces_.size() || idx == c->workspace()) return;

	Workspace& src = workspaces_[c->workspace()];
	Workspace& dst = workspaces_[idx];

	if(c->floating()) {
		std::erase(src.floating, c);
		dst.floating.push_back(c);
	} else {
		src.layout->client_removed(src, c);
		std::erase(src.clients, c);
		dst.clients.insert(dst.clients.begin(), c);
		dst.layout->client_added(dst, c, nullptr);
	}

	c->set_workspace(idx);
	c->set_visible(idx == current_);
	arrange();
}

Client* Shell::neighbor(Client* from, int dir) const {
	const auto& v = workspaces_[current_].all();
	if(v.empty()) return nullptr;
	auto it = std::find(v.begin(), v.end(), from);
	if(it == v.end()) return v.front();
	const int n = static_cast<int>(v.size());
	const int i = (static_cast<int>(it - v.begin()) + dir + n) % n;
	return v[i];
}

void Shell::handle_new_popup(wl_listener* listener, void* data) {
	Shell* self = wl_container_of(listener, self, new_popup_);
	auto* popup = static_cast<wlr_xdg_popup*>(data);

	auto p = Popup::create(self, popup);
	if(!p) {
		std::cerr << "[ERROR] Failed to create popup" << std::endl;
		wlr_xdg_popup_destroy(popup);
		return;
	}
	self->popups_.push_back(std::move(p));
}

void Shell::popup_destroyed(Popup* p) {
	std::erase_if(
		popups_, [p](const std::unique_ptr<Popup>& q) { return q.get() == p; });
}

Shell::Hit Shell::hit_test(double x, double y) const {
	Hit h;
	wlr_scene_node* node = wlr_scene_node_at(&layer_->node, x, y, &h.sx, &h.sy);
	if(!node || node->type != WLR_SCENE_NODE_BUFFER) return h;

	wlr_scene_buffer* sb = wlr_scene_buffer_from_node(node);
	wlr_scene_surface* ss = wlr_scene_surface_try_from_buffer(sb);
	if(!ss) return h;
	h.surface = ss->surface;

	for(wlr_scene_tree* t = node->parent; t; t = t->node.parent) {
		if(t->node.data) {
			h.client = static_cast<Client*>(t->node.data);
			break;
		}
	}
	return h;
}

}  // namespace uwuwm::shell
