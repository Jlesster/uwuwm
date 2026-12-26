#include "shell/shell.hpp"
#include <sys/stat.h>
#include <wayland-protocols/ext-workspace-v1-enum.h>
#include <wayland-server-core.h>
#include <wayland-util.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "config/config.hpp"
#include "core/spawn.hpp"
#include "input/seat.hpp"
#include "shell/client.hpp"
#include "shell/layer_surface.hpp"
#include "shell/layout.hpp"
#include "shell/monitor.hpp"
#include "shell/popup.hpp"
#include "shell/rect.hpp"
#include "shell/workspace.hpp"
#include "shell/x_client.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr-layer-shell-unstable-v1-protocol.h"
#include "wlr/types/wlr_xdg_decoration_v1.h"
#include "wlr/util/box.h"

namespace uwuwm::shell {

std::unique_ptr<Shell> Shell::create(wl_display* display,
									 wlr_scene_tree* layer,
									 const config::Config& cfg) {
	std::unique_ptr<Shell> s(new Shell());
	s->cfg_ = &cfg;

	// IMMEDIATE FUCKIGN RENDERING DONT FUCKING FORGET INIT ORDER MATTERS FAGGOT
	s->layer_ = layer;
	auto& sl = s->shell_layers_;
	sl[ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND] = wlr_scene_tree_create(layer);
	sl[ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM] = wlr_scene_tree_create(layer);
	s->windows_layer_ = wlr_scene_tree_create(layer);
	s->floating_layer_ = wlr_scene_tree_create(layer);
	sl[ZWLR_LAYER_SHELL_V1_LAYER_TOP] = wlr_scene_tree_create(layer);
	s->fullscreen_layer_ = wlr_scene_tree_create(layer);
	s->sticky_layer_ = wlr_scene_tree_create(layer);
	s->unmanaged_layer_ = wlr_scene_tree_create(layer);
	sl[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY] = wlr_scene_tree_create(layer);
	s->xdg_shell_ = wlr_xdg_shell_create(display, 6);
	if(!s->xdg_shell_) return nullptr;
	s->layer_shell_ = wlr_layer_shell_v1_create(display, 4);
	if(!s->layer_shell_) return nullptr;

	auto* deco_mgr = wlr_xdg_decoration_manager_v1_create(display);
	if(!deco_mgr) return nullptr;

	s->kde_deco_ = wlr_server_decoration_manager_create(display);
	if(!s->kde_deco_) return nullptr;
	wlr_server_decoration_manager_set_default_mode(
		s->kde_deco_,
		cfg.client_decorations ? WLR_SERVER_DECORATION_MANAGER_MODE_CLIENT
							   : WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);

	auto* activation = wlr_xdg_activation_v1_create(display);
	if(!activation) return nullptr;

	s->workspace_manager_ = wlr_ext_workspace_manager_v1_create(display, 1);
	if(!s->workspace_manager_) return nullptr;

	s->resize_timer_ = wl_event_loop_add_timer(
		wl_display_get_event_loop(display), handle_resize_timeout, s.get());
	if(!s->resize_timer_) return nullptr;

	s->ipc_ =
		std::make_unique<Ipc>(wl_display_get_event_loop(display),
							  [self = s.get()] { return self->ipc_state(); });

	auto* self = s.get();
	s->new_toplevel_.connect(
		&s->xdg_shell_->events.new_toplevel, self, &Shell::handle_new_toplevel);
	s->new_popup_.connect(&s->xdg_shell_->events.new_popup, [self](void* d) {
		auto* popup = static_cast<wlr_xdg_popup*>(d);
		if(popup->parent) self->add_popup(popup);
	});
	s->new_layer_surface_.connect(&s->layer_shell_->events.new_surface,
								  self,
								  &Shell::handle_new_layer_surface);
	s->new_decoration_.connect(&deco_mgr->events.new_toplevel_decoration,
							   self,
							   &Shell::handle_new_decoration);
	s->request_activate_.connect(&activation->events.request_activate,
								 self,
								 &Shell::handle_request_activate);
	s->workspace_commit_.connect(&s->workspace_manager_->events.commit,
								 self,
								 &Shell::handle_workspace_commit);

	auto* dialogs = wlr_xdg_wm_dialog_v1_create(display, 1);
	if(!dialogs) return nullptr;
	s->new_dialog_.connect(
		&dialogs->events.new_dialog, self, &Shell::handle_new_dialog);

	return s;
}

void Shell::handle_new_toplevel(wlr_xdg_toplevel* toplevel) {
	auto c = XdgClient::create(this, toplevel, windows_layer_);
	if(!c) {
		std::cerr << "[ERROR] Failed to create client" << std::endl;
		return;
	}
	clients_.push_back(std::move(c));
}

void Shell::add_popup(wlr_xdg_popup* popup) {
	auto p = Popup::create(this, popup);
	if(!p) {
		std::cerr << "[ERROR] Failed to create popup" << std::endl;
		wlr_xdg_popup_destroy(popup);
		return;
	}
	popups_.push_back(std::move(p));
}

void Shell::handle_new_layer_surface(wlr_layer_surface_v1* surface) {
	if(!surface->output && hooks.default_output)
		surface->output = hooks.default_output();

	std::unique_ptr<LayerSurface> l;
	if(surface->output) l = LayerSurface::create(this, surface);
	if(!l) {
		wlr_layer_surface_v1_destroy(surface);
		return;
	}
	layer_surfaces_.push_back(std::move(l));
}

void Shell::handle_new_decoration(wlr_xdg_toplevel_decoration_v1* deco) {
	auto* tree = static_cast<wlr_scene_tree*>(deco->toplevel->base->data);
	if(!tree || !tree->node.data) return;
	auto* client = static_cast<Client*>(tree->node.data);
	static_cast<XdgClient*>(client)->set_decoration(deco);
}

void Shell::handle_new_dialog(wlr_xdg_dialog_v1* dialog) {
	auto* tree = static_cast<wlr_scene_tree*>(dialog->xdg_toplevel->base->data);
	if(!tree || !tree->node.data) return;

	auto* client = static_cast<Client*>(tree->node.data);
	static_cast<XdgClient*>(client)->set_dialog();
}

void Shell::handle_request_activate(
	wlr_xdg_activation_v1_request_activate_event* ev) {
	if(!ev->token->seat) return;

	auto* toplevel = wlr_xdg_toplevel_try_from_wlr_surface(ev->surface);
	if(!toplevel) return;
	auto* tree = static_cast<wlr_scene_tree*>(toplevel->base->data);
	if(!tree || !tree->node.data) return;

	auto* c = static_cast<Client*>(tree->node.data);
	if(c->mapped() && hooks.activate) hooks.activate(c);
}

void Shell::handle_workspace_commit(wlr_ext_workspace_v1_commit_event* ev) {
	wlr_ext_workspace_v1_request* req;
	wl_list_for_each(req, ev->requests, link) {
		if(req->type != WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE) continue;
		auto* target = req->activate.workspace;
		if(!target) continue;

		for(auto& m : monitors_)
			for(size_t i = 0; i < m->workspaces.size(); ++i)
				if(m->workspaces[i].handle == target && hooks.active_workspace)
					hooks.active_workspace(*m, i);
	}
}

int Shell::handle_resize_timeout(void* data) {
	static_cast<Shell*>(data)->commit_resizes(true);
	return 0;
}

void Shell::hold_resize(Client* c) {
	if(!resize_armed_) {
		resize_armed_ = true;
		wl_event_source_timer_update(resize_timer_, 150);
	}
	wlr_output_schedule_frame(c->monitor()->output);
}

void Shell::commit_resizes(bool force) {
	if(!resize_armed_) return;
	if(!force)
		for(const auto& c : clients_)
			if(c->held() && !c->ready()) return;
	resize_armed_ = false;
	wl_event_source_timer_update(resize_timer_, 0);
	for(auto& c : clients_) c->release();
}

Monitor* Shell::monitor_at(double x, double y) const {
	for(const auto& m : monitors_)
		if(m->full.contains(x, y)) return m.get();
	return monitors_.empty() ? nullptr : monitors_.front().get();
}

Monitor* Shell::active_monitor() const {
	const auto [x, y] = seat_->cursor_pos();
	return monitor_at(x, y);
}

void Shell::insert(Client* c, Monitor& m, size_t idx, Client* target) {
	c->set_lifted(false);
	wlr_scene_node_reparent(&c->tree()->node, layer_for(c));

	Workspace& ws = m.workspaces[idx];

	c->set_monitor(&m);
	c->set_workspace(idx);
	if(c->floating()) ws.floating.push_back(c);
	else {
		ws.clients.insert(ws.clients.begin(), c);
		ws.layout->client_added(ws, c, target);
	}
	c->set_visible(idx == m.current);
}

void Shell::detach(Client* c) {
	c->set_lifted(false);
	c->set_maximized(false);
	if(!c->monitor()) return;
	Workspace& ws = c->monitor()->workspaces[c->workspace()];
	ws.layout->client_removed(ws, c);
	std::erase(ws.clients, c);
	std::erase(ws.floating, c);
}

void Shell::reassign(Client* c) {
	const Rect& b = c->box();
	Monitor* m = monitor_at(b.x + b.w / 2.0, b.y + b.h / 2.0);
	if(!m || !c->monitor() || m == c->monitor()) return;
	detach(c);
	insert(c, *m, m->current, nullptr);
	arrange(*m);
}

static void place(Client* c, const Rect& a, const config::ClientRule& r) {
	Rect b = c->box();
	const int b2 = 2 * c->border_width();
	if(r.size) {
		b.w = r.size->x + b2;
		b.h = r.size->y + b2;
	}

	if(r.keep_aspect.value_or(false))
		c->set_aspect(static_cast<float>(std::max(1, b.w - b2)) /
					  std::max(1, b.h - b2));

	b = c->fit(b);
	b.x = a.x + (a.w - b.w) / 2;
	b.y = a.y + (a.h - b.h) / 2;
	if(r.position) {
		const auto [x, y] = *r.position;
		b.x = a.x + x + (x < 0 ? a.w - b.w : 0);
		b.y = a.y + y + (y < 0 ? a.h - b.h : 0);
	}
	c->set_geometry(b);
}

bool Shell::pad_shown(const std::string& name, const Monitor& m) const {
	for(const auto& c : clients_)
		if(c->mapped() && c->pad() == name && c->monitor() == &m &&
		   c->workspace() == m.current)
			return true;
	return false;
}

void Shell::show_pad_client(Client* c, Monitor& m) {
	detach(c);
	c->set_floating(true);
	insert(c, m, m.current, nullptr);

	const config::Scratchpad p = cfg_->scratchpad(c->pad());
	const int b2 = 2 * c->border_width();
	auto px = [b2](double v, int area) {
		return std::max(1, static_cast<int>(v <= 1 ? v * area - b2 : v));
	};
	config::ClientRule r;
	r.size = {px(p.width, m.usable.w), px(p.height, m.usable.h)};
	place(c, m.usable, r);
	c->raise();
	arrange(m);

	const Rect& b = c->box();
	c->slide_in(0, m.full.y - (b.y + b.h));
}

void Shell::hide_client(Client* c, bool animate) {
	if(!c->monitor()) return;
	if(c->fullscreen()) set_fullscreen(c, false);
	Monitor& m = *c->monitor();
	detach(c);
	c->set_monitor(nullptr);

	if(animate) {
		const Rect& b = c->box();
		c->slide_out(0, m.full.y - (b.y + b.h));
		wlr_output_schedule_frame(m.output);
	} else c->set_visible(false);

	arrange(m);
}

std::string Shell::ipc_state() const {
	std::string out = "{\"monitors\":[";
	for(const auto& m : monitors_) {
		if(out.back() != '[') out += ',';
		out += "{\"name\":\"" + std::string(m->output->name) +
			   "\",\"active\":" + std::to_string(m->current) +
			   ",\"workspaces\":[";
		for(const Workspace& ws : m->workspaces) {
			if(out.back() != '[') out += ',';
			out += std::to_string(ws.clients.size() + ws.floating.size());
		}
		out += "]}";
	}
	return out + "]}";
}

bool Shell::tick_animations() {
	commit_resizes(false);
	const auto now = std::chrono::steady_clock::now();
	bool busy = false;
	for(auto& c : clients_) {
		busy |= c->tick_animation(now);
		c->repaint();
	}
	for(auto& l : layer_surfaces_) busy |= l->tick(now, *cfg_);
	return busy;
}

Client* Shell::toggle_scratchpad(const std::string& name) {
	Monitor* m = active_monitor();
	if(!m) return nullptr;

	std::vector<Client*> members;
	for(const auto& c : clients_)
		if(c->mapped() && c->pad() == name) members.push_back(c.get());

	if(members.empty()) {
		const config::Scratchpad p = cfg_->scratchpad(name);
		if(!p.spawn.empty()) {
			wanted_.insert(name);
			uwuwm::spawn(p.spawn);
		}
		return nullptr;
	}
	wanted_.erase(name);

	if(pad_shown(name, *m)) {
		for(Client* c : members) hide_client(c, true);
		return nullptr;
	}
	for(Client* c : members) show_pad_client(c, *m);
	return members.back();
}

void Shell::send_to_scratchpad(Client* c, const std::string& name) {
	if(!c || c->locked() || name.empty()) return;
	c->set_pad(name);
	hide_client(c);
}

void Shell::release_from_scratchpad(Client* c) {
	if(!c || c->locked() || c->pad().empty()) return;
	c->set_pad("");
	if(Monitor* cur = c->monitor()) {
		wlr_scene_node_reparent(&c->tree()->node, layer_for(c));
		arrange(*cur);
		return;
	}
	if(Monitor* m = active_monitor()) {
		insert(c, *m, m->current, nullptr);
		c->raise();
		arrange(*m);
	}
}

Client* Shell::fullscreen_on(wlr_output* output) const {
	Monitor* m = monitor_for(output);
	if(!m) return nullptr;
	for(Client* c : m->ws().all())
		if(c->fullscreen() && c->visible()) return c;
	return nullptr;
}

void Shell::client_mapped(Client* c) {
	c->reset_animation();

	std::cerr << "[INFO] map: '" << c->title() << "' (" << c->app_id() << ")\n";
	Monitor* m = active_monitor();
	if(!m) {
		c->set_visible(false);
		return;
	}

	Workspace& ws = m->ws();
	const config::ClientRule r = cfg_->rule_for(c->app_id(), c->title());
	const bool is_pad = !r.scratchpad.value_or("").empty();

	if(!is_pad)
		for(Client* o : ws.all()) set_maximized(o, false);

	Client* target = insertion_target(ws, c);

	if(!is_pad)
		for(Client* o : ws.all())
			if(o->fullscreen()) set_fullscreen(o, false);

	c->set_focusable(r.focusable.value_or(true));
	c->set_sticky(r.sticky.value_or(false));
	c->set_aspect(0);
	c->set_pad(r.scratchpad.value_or(""));
	c->set_locked(!c->pad().empty() && r.lock.value_or(true));

	if(!c->pad().empty()) {
		const bool show = wanted_.contains(c->pad()) || pad_shown(c->pad(), *m);
		c->set_monitor(nullptr);
		c->set_visible(false);
		if(show) {
			show_pad_client(c, *m);
			seat_->focus(c);
		}
		if(hooks.opened) hooks.opened(c);
		return;
	}

	insert(c, *m, m->current, target);
	const bool wants = c->wants_float() || r.size || r.position ||
					   r.keep_aspect.value_or(false) || c->sticky();
	if(r.floating.value_or(wants)) {
		set_floating(c, true, false);
		place(c, m->usable, r);
	}
	if(c->wants_fullscreen()) set_fullscreen(c, true);
	arrange(*m);
	seat_->focus(c);
	if(hooks.opened) hooks.opened(c);
}

void Shell::client_unmapped(Client* c) {
	c->finish_animation();

	std::cerr << "[INFO] unmap: '" << c->title() << std::endl;
	if(c->fullscreen()) set_fullscreen(c, false);
	detach(c);
	c->set_monitor(nullptr);
	arrange();
	if(hooks.unmap) hooks.unmap(c);
}

void Shell::client_destroyed(Client* c) {
	std::cerr << "[INFO] destroy client" << std::endl;
	detach(c);
	seat_->forget(c);
	std::erase_if(clients_, [c](const std::unique_ptr<Client>& p) {
		return p.get() == c;
	});
}

Client* Shell::client_under(double x, double y) const {
	Monitor* m = monitor_at(x, y);
	if(!m) return nullptr;
	const Workspace& ws = m->ws();

	for(auto it = ws.floating.rbegin(); it != ws.floating.rend(); ++it) {
		if(!(*it)->pad().empty() && (*it)->visible() &&
		   (*it)->box().contains(x, y))
			return *it;
	}

	for(Client* c : ws.all())
		if(c->fullscreen() && c->visible()) return c;

	for(auto it = ws.floating.rbegin(); it != ws.floating.rend(); ++it)
		if((*it)->visible() && (*it)->box().contains(x, y)) return *it;

	for(Client* c : ws.clients)
		if(c->maximized() && c->visible() && c->box().contains(x, y)) return c;

	for(Client* c : ws.clients)
		if(c->visible() && c->box().contains(x, y)) return c;

	return nullptr;
}

std::vector<Client*> Shell::clients() const {
	std::vector<Client*> v;
	for(const auto& c : clients_)
		if(c->mapped() && (c->monitor() || !c->pad().empty()))
			v.push_back(c.get());
	return v;
}

Client* Shell::find_client(uint64_t id) const {
	for(Client* c : clients())
		if(c->id() == id) return c;
	return nullptr;
}

static void
round_corners(const Workspace& ws, std::array<int, 4> radius, bool joined) {
	int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
	for(const Client* c : ws.clients) {
		const Rect& b = c->box();
		x0 = std::min(x0, b.x), y0 = std::min(y0, b.y);
		x1 = std::max(x1, b.x + b.w), y1 = std::max(y1, b.y + b.h);
	}
	for(Client* c : ws.clients) {
		const Rect& b = c->box();
		const bool l = !joined || b.x - x0 <= 2;
		const bool t = !joined || b.y - y0 <= 2;
		const bool r = !joined || x1 - (b.x + b.w) <= 2;
		const bool d = !joined || y1 - (b.y + b.h) <= 2;
		c->set_corners(corner_radii_new(t && l ? radius[0] : 0,
										t && r ? radius[1] : 0,
										d && r ? radius[2] : 0,
										d && l ? radius[3] : 0));
	}
}

void Shell::arrange() {
	for(const auto& mon : monitors_) {
		arrange(*mon);
		for(Workspace& ws : mon->workspaces)
			wlr_ext_workspace_handle_v1_set_hidden(
				ws.handle,
				ws.clients.empty() && ws.floating.empty() && &ws != &mon->ws());
	}
}

void Shell::arrange(Monitor& m) {
	if(ipc_) ipc_->schedule();
	if(m.usable.w <= 0 || m.usable.h <= 0) return;
	Workspace& ws = m.ws();

	const size_t n = ws.clients.size();
	const bool lone = cfg_->smart_gaps && n == 1;
	const bool joined = cfg_->connected && n > 1;

	const int og = lone ? 0 : cfg_->outer_gap;
	const Rect max_area{m.usable.x + og,
						m.usable.y + og,
						std::max(1, m.usable.w - 2 * og),
						std::max(1, m.usable.h - 2 * og)};
	for(Client* c : ws.all()) c->set_max_area(max_area);

	for(Client* c : ws.clients) c->set_bare(lone);
	ws.layout->set_gaps(lone	 ? 0
						: joined ? -cfg_->border_width
								 : cfg_->gap,
						lone ? 0 : cfg_->outer_gap);
	ws.layout->arrange(ws, m.usable);
	round_corners(ws, lone ? std::array<int, 4>{} : cfg_->rounding, joined);

	for(Client* c : ws.floating) {
		const auto& [tl, tr, br, bl] = cfg_->rounding;
		c->set_corners(corner_radii_new(tl, tr, br, bl));
		if(!c->fullscreen()) c->set_geometry(c->box());
	}

	for(Client* c : ws.all())
		if(c->fullscreen()) c->set_fullscreen_geometry(m.full);

	Client* cover = nullptr;
	for(Client* c : ws.all()) {
		if(!c->pad().empty()) continue;
		if(c->fullscreen()) {
			cover = c;
			break;
		}
		if(c->maximized()) cover = c;
	}

	for(Client* c : ws.all()) {
		const bool keep = !cover || c == cover || !c->pad().empty() ||
						  (c->sticky() && c->floating());
		wlr_scene_node_set_enabled(&c->tree()->node, keep);
	}
}

void Shell::set_floating(Client* c, bool on, bool resize) {
	if(!c || !c->monitor() || c->floating() == on) return;
	if(c->locked() && !on) return;
	if(c->fullscreen()) set_fullscreen(c, false);
	c->set_maximized(false);

	Monitor& m = *c->monitor();
	Workspace& ws = m.workspaces[c->workspace()];

	if(!on) c->save_float_box();
	detach(c);
	c->set_floating(on);

	if(on) {
		ws.floating.push_back(c);
		Rect r = c->box();
		if(r.w <= 0 || r.h <= 0) {
			const Rect& a = m.usable;
			const wlr_box& geo = c->preferred_size();
			const int bw = 2 * c->border_width();
			const int w =
				std::clamp(geo.width > 0 ? geo.width : 640, 1, a.w) + bw;
			const int h =
				std::clamp(geo.height > 0 ? geo.height : 480, 1, a.h) + bw;
			r = {a.x + (a.w - w) / 2, a.y + (a.h - h) / 2, w, h};
		} else if(resize) {
			const Rect& f = c->float_box();
			const Rect& a = m.usable;
			const int cx = f.x + f.w / 2, cy = f.y + f.h / 2;
			const bool usable = f.w > 0 && f.h > 0 && cx >= a.x &&
								cx < a.x + a.w && cy >= a.y && cy < a.y + a.h;
			if(usable) r = f;
			else r = {r.x + r.w / 10, r.y + r.h / 10, r.w * 4 / 5, r.h * 4 / 5};
		}
		c->set_geometry(r);
	} else {
		Client* target = insertion_target(ws, c);
		ws.clients.insert(ws.clients.begin(), c);
		ws.layout->client_added(ws, c, target);
	}
	wlr_scene_node_reparent(&c->tree()->node, layer_for(c));
	c->raise();
	arrange(m);
}

void Shell::set_fullscreen(Client* c, bool on) {
	if(!c) return;
	if(on && !c->monitor() && !c->pad().empty()) return;
	if(c->fullscreen() == on) {
		c->refresh_configure();
		return;
	}

	c->set_fullscreen(on);
	wlr_scene_node_reparent(&c->tree()->node, layer_for(c));
	if(on) c->raise();
	if(c->mapped()) arrange();
}

void Shell::set_maximized(Client* c, bool on) {
	if(!c || !c->monitor() || c->lifted()) return;
	if(on && c->fullscreen()) set_fullscreen(c, false);
	if(c->maximized() == on) return;

	Monitor& m = *c->monitor();
	if(on && c->pad().empty())
		for(Client* o : m.workspaces[c->workspace()].all())
			o->set_maximized(false);

	c->set_maximized(on);
	arrange(m);
	if(on) c->raise();
}

wlr_scene_tree* Shell::layer_for(const Client* c) const {
	if(c->sticky() || !c->pad().empty()) return sticky_layer_;
	if(c->fullscreen()) return fullscreen_layer_;
	if(c->floating()) return floating_layer_;
	return windows_layer_;
}

void Shell::layer_destroyed(LayerSurface* l) {
	std::erase_if(layer_surfaces_, [l](const std::unique_ptr<LayerSurface>& p) {
		return p.get() == l;
	});
}

void Shell::arrange_layers(wlr_output* output) {
	Monitor* m = monitor_for(output);
	if(!m || !hooks.output_box) return;
	const wlr_box full = hooks.output_box(output);
	if(wlr_box_empty(&full)) return;
	wlr_box usable = full;

	for(bool exclusive : {true, false}) {
		for(int layer = 3; layer >= 0; --layer) {
			for(auto& l : layer_surfaces_) {
				wlr_layer_surface_v1* s = l->wlr();
				if(s->output != output || !s->initialized) continue;
				if(int(s->current.layer) != layer) continue;
				if((s->current.exclusive_zone > 0) != exclusive) continue;
				wlr_scene_layer_surface_v1_configure(
					l->scene(), &full, &usable);
			}
		}
	}
	m->full = {full.x, full.y, full.width, full.height};
	m->usable = {usable.x, usable.y, usable.width, usable.height};
	arrange(*m);
}

void Shell::toggle_layout() {
	Monitor* m = active_monitor();
	if(!m) return;
	Workspace& ws = m->ws();
	if(ws.layout->name() == "dwindle")
		ws.layout = std::make_unique<MasterStack>();
	else ws.layout = std::make_unique<DwindleLayout>();

	ws.layout->set_gaps(cfg_->gap, cfg_->outer_gap);

	const std::vector<Client*> order = ws.clients;
	for(Client* c : order) {
		ws.layout->client_added(ws, c, nullptr);
		ws.layout->arrange(ws, m->usable);
	}
	arrange(*m);
}

void Shell::toggle_split(Client* c) {
	if(!c || !c->monitor() || c->floating()) return;
	Monitor& m = *c->monitor();
	m.workspaces[c->workspace()].layout->toggle_split(c);
	arrange(m);
}

void Shell::adjust_ratio(Client* c, float delta) {
	if(!c || !c->monitor() || c->floating()) return;
	Monitor& m = *c->monitor();
	Workspace& ws = m.workspaces[c->workspace()];
	ws.layout->adjust_ratio(ws, c, delta);
	arrange(m);
}

void Shell::lift(Client* c) {
	if(!c || !c->monitor() || c->floating()) return;
	Monitor& m = *c->monitor();
	c->finish_animation();
	detach(c);
	c->set_lifted(true);
	wlr_scene_node_reparent(&c->tree()->node, floating_layer_);
	c->raise();
	arrange(m);
}

void Shell::drop(Client* c) {
	if(!c || !c->lifted()) return;
	c->set_lifted(false);
	Monitor* m = active_monitor();
	if(!m) return;

	Workspace& ws = m->ws();
	Client* target = insertion_target(ws, c);
	insert(c, *m, m->current, target);

	if(target && ws.layout->name() == "master-stack") {
		auto& v = ws.clients;
		std::erase(v, c);
		auto it = std::find(v.begin(), v.end(), target);
		const auto [cx, cy] = seat_->cursor_pos();
		const Rect& b = target->box();
		const bool below = static_cast<MasterStack&>(*ws.layout).stack_below;
		const bool after = below ? cx > b.x + b.w / 2.0 : cy > b.y + b.h / 2.0;
		if(after && it != v.end()) ++it;
		v.insert(it, c);
	}
	arrange(*m);
}

namespace {
bool stays(const Client* c) {  // sticky windows don't scroll
	return !c->pad().empty() ||
		   (c->sticky() && c->floating() && !c->fullscreen());
}
}  // namespace

void Shell::carry_sticky(Monitor& m, size_t to) {
	auto& from = m.ws().floating;
	for(Client* c : std::vector<Client*>(from)) {
		if(!stays(c)) continue;
		std::erase(from, c);
		m.workspaces[to].floating.push_back(c);
		c->set_workspace(to);
	}
}

bool Shell::swipe_begin() {
	swipe_ = {.mon = active_monitor()};
	return swipe_.mon != nullptr;
}

void Shell::swipe_update(double total, double step) {
	Monitor* m = swipe_.mon;
	if(!m) return;
	const int w = m->full.w;
	int off = std::clamp(
		static_cast<int>(std::lround(total * 4)), -w, w);  // 4 = speed

	std::optional<size_t> to;
	if(off < 0 && m->current + 1 < m->workspaces.size()) to = m->current + 1;
	else if(off > 0 && m->current > 0) to = m->current - 1;
	else off /= 4;	// rubber band at the ends

	if(swipe_.to != to) {  // direction reversed, or first movement
		if(swipe_.to)
			for(Client* c : m->workspaces[*swipe_.to].all()) {
				c->drag_x(0, m->full);
				c->set_visible(false);
			}
		if(to)
			for(Client* c : m->workspaces[*to].all()) c->set_visible(true);
		swipe_.to = to;
	}

	for(Client* c : m->ws().all())
		if(!stays(c)) c->drag_x(off, m->full);
	if(to)
		for(Client* c : m->workspaces[*to].all())
			c->drag_x(off + (off < 0 ? w : -w), m->full);

	swipe_.off = off;
	swipe_.step = step;
	wlr_output_schedule_frame(m->output);
}

bool Shell::swipe_end(bool cancelled) {
	const Swipe s = swipe_;
	swipe_ = {};
	Monitor* m = s.mon;
	if(!m) return false;

	const int w = m->full.w;
	const bool far = std::abs(s.off) > w / 2;
	const bool flick = std::abs(s.step) > 20 && s.step * s.off > 0;
	const bool go = !cancelled && s.to && (far || flick);
	const int away = s.off < 0 ? -w : w;

	if(!go) {
		for(Client* c : m->ws().all())
			if(!stays(c)) c->glide(0, false, m->full);
		if(s.to)
			for(Client* c : m->workspaces[*s.to].all())
				c->glide(-away, true, m->full);
	} else {
		const size_t previous = m->current;
		carry_sticky(*m, *s.to);
		const std::vector<Client*> old = m->ws().all();
		wlr_ext_workspace_handle_v1_set_active(m->ws().handle, false);
		m->current = *s.to;
		wlr_ext_workspace_handle_v1_set_active(m->ws().handle, true);
		arrange(*m);
		for(Client* c : old) c->glide(away, true, m->full);
		for(Client* c : m->ws().all())
			if(!stays(c)) c->glide(0, false, m->full);
		if(hooks.workspace_changed) hooks.workspace_changed(*m, previous);
	}
	wlr_output_schedule_frame(m->output);
	return go;
}

void Shell::show_workspace(Monitor& m, size_t idx) {
	if(swipe_.mon) swipe_end(true);
	if(idx >= m.workspaces.size() || idx == m.current) return;

	carry_sticky(m, idx);

	const size_t previous = m.current;
	const int dx = idx > m.current ? m.full.w : -m.full.w;

	wlr_ext_workspace_handle_v1_set_active(m.ws().handle, false);
	for(Client* c : m.ws().all()) c->slide_out(-dx, 0);
	m.current = idx;
	for(Client* c : m.ws().all()) c->set_visible(true);
	wlr_ext_workspace_handle_v1_set_active(m.ws().handle, true);
	arrange(m);
	for(Client* c : m.ws().all())
		if(c->visible() && !stays(c)) c->slide_in(dx, 0);

	wlr_output_schedule_frame(m.output);
	if(hooks.workspace_changed) hooks.workspace_changed(m, previous);
}

void Shell::switch_workspace(size_t idx) {
	if(Monitor* m = active_monitor()) show_workspace(*m, idx);
}

void Shell::reveal(Client* c) {
	if(c && !c->monitor() && !c->pad().empty())
		if(Monitor* m = active_monitor()) show_pad_client(c, *m);
	if(!c || !c->monitor()) return;
	Monitor& m = *c->monitor();
	show_workspace(m, c->workspace());
	if(!c->pad().empty()) return;
	for(Client* o : m.ws().all()) {
		if(o == c) continue;
		if(o->fullscreen()) set_fullscreen(o, false);
		set_maximized(o, false);
	}
}

void Shell::move_to_workspace(Client* c, size_t idx, bool follow) {
	if(!c || !c->monitor()) return;
	Monitor& m = *c->monitor();
	if(idx >= m.workspaces.size() || idx == c->workspace()) return;
	c->set_pad("");
	detach(c);
	insert(c, m, idx, nullptr);
	arrange(m);
	if(follow) reveal(c);
}

Client* Shell::neighbor(Client* from, int dir) const {
	Monitor* m = from && from->monitor() ? from->monitor() : active_monitor();
	if(!m) return nullptr;
	std::vector<Client*> v = m->ws().all();
	std::erase_if(v, [](const Client* c) { return !c->focusable(); });
	if(v.empty()) return nullptr;
	auto it = std::find(v.begin(), v.end(), from);
	if(it == v.end()) return v.front();
	const int n = static_cast<int>(v.size());
	const int i = (static_cast<int>(it - v.begin()) + dir + n) % n;
	return v[i];
}

void Shell::popup_destroyed(Popup* p) {
	std::erase_if(
		popups_, [p](const std::unique_ptr<Popup>& q) { return q.get() == p; });
}

void Shell::add_xwayland(wlr_xwayland_surface* xs) {
	if(auto c = XClient::create(this, xs, windows_layer_))
		clients_.push_back(std::move(c));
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

	if(h.client && h.client->leaving()) return Hit{};

	return h;
}

Client* Shell::insertion_target(Workspace& ws, Client* exclude) {
	Client* focus = seat_->focused();
	if(focus && (focus == exclude || focus->floating() || !focus->visible() ||
				 !focus->monitor() ||
				 &focus->monitor()->workspaces[focus->workspace()] != &ws))
		focus = nullptr;

	const auto [cx, cy] = seat_->cursor_pos();
	Client* best = nullptr;
	double best_d = 24.0 * 24.0 + 1.0;
	for(Client* o : ws.clients) {
		if(o == exclude) continue;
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
	return focus;
}

void Shell::apply_config(const config::Config& cfg) {
	for(auto& m : monitors_)
		for(auto& ws : m->workspaces)
			ws.layout->set_gaps(cfg.gap, cfg.outer_gap);

	wlr_server_decoration_manager_set_default_mode(
		kde_deco_,
		cfg.client_decorations ? WLR_SERVER_DECORATION_MANAGER_MODE_CLIENT
							   : WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);

	for(auto& c : clients_) {
		c->apply_config(cfg);
		c->refresh_decoration();
	}

	arrange();
}

void Shell::add_monitor(wlr_output* output) {
	auto m = std::make_unique<Monitor>();
	m->output = output;
	m->workspaces =
		std::vector<Workspace>(std::max<size_t>(1, cfg_->workspaces));
	for(auto& ws : m->workspaces) {
		if(cfg_->default_layout == "master-stack")
			ws.layout = std::make_unique<MasterStack>();
		ws.layout->set_gaps(cfg_->gap, cfg_->outer_gap);
	}
	monitors_.push_back(std::move(m));
	Monitor& added = *monitors_.back();

	added.group =
		wlr_ext_workspace_group_handle_v1_create(workspace_manager_, 0);
	wlr_ext_workspace_group_handle_v1_output_enter(added.group, output);

	for(size_t i = 0; i < added.workspaces.size(); ++i) {
		const std::string name = std::to_string(i + 1);
		const std::string id = std::string(output->name) + "-" + name;
		auto* h = wlr_ext_workspace_handle_v1_create(
			workspace_manager_,
			id.c_str(),
			EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE);
		wlr_ext_workspace_handle_v1_set_group(h, added.group);
		wlr_ext_workspace_handle_v1_set_name(h, name.c_str());
		const uint32_t coord = static_cast<uint32_t>(i);
		wlr_ext_workspace_handle_v1_set_coordinates(h, &coord, 1);
		wlr_ext_workspace_handle_v1_set_active(h, i == added.current);
		added.workspaces[i].handle = h;
	}

	for(auto& c : clients_)
		if(c->mapped() && !c->monitor() && c->pad().empty())
			insert(c.get(), added, c->workspace(), nullptr);
}

Monitor* Shell::monitor_for(wlr_output* output) const {
	for(const auto& m : monitors_)
		if(m->output == output) return m.get();
	return nullptr;
}

void Shell::remove_monitor(wlr_output* output) {
	auto it =
		std::find_if(monitors_.begin(),
					 monitors_.end(),
					 [output](const auto& m) { return m->output == output; });
	if(it == monitors_.end()) return;
	const std::unique_ptr<Monitor> dead = std::move(*it);
	if(swipe_.mon == dead.get()) swipe_ = {};
	monitors_.erase(it);

	for(auto& ws : dead->workspaces)
		wlr_ext_workspace_handle_v1_destroy(ws.handle);
	wlr_ext_workspace_group_handle_v1_destroy(dead->group);

	Monitor* next = monitors_.empty() ? nullptr : monitors_.front().get();

	for(auto& c : clients_)
		if(c->lifted() && c->monitor() == dead.get()) c->set_monitor(next);

	if(next) arrange_layers(next->output);
	std::cerr << "[MON] removed, moving to " << next << std::endl;
	for(size_t i = 0; i < dead->workspaces.size(); ++i) {
		for(Client* c : dead->workspaces[i].all()) {
			c->set_maximized(false);
			if(!next) {
				c->set_monitor(nullptr);
				c->set_visible(false);
				continue;
			}
			if(c->floating())
				c->move_to(c->box().x - dead->full.x + next->full.x,
						   c->box().y - dead->full.y + next->full.y);
			insert(c, *next, i, nullptr);
		}
	}
	if(next) arrange(*next);

	// remove the batman'd children
	std::vector<wlr_layer_surface_v1*> orphans;
	for(auto& l : layer_surfaces_)
		if(l->wlr()->output == output) orphans.push_back(l->wlr());
	for(auto* s : orphans) wlr_layer_surface_v1_destroy(s);
}

}  // namespace uwuwm::shell
