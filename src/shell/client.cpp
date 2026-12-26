#include "shell/client.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <chrono>
#include <cmath>
#include <memory>

#include "config/config.hpp"
#include "input/seat.hpp"
#include "scenefx/types/fx/clipped_region.h"
#include "shell/easing.hpp"
#include "shell/shell.hpp"
#include "types/wlr_scene.h"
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

void Client::set_geometry(Rect r, bool animate) {
	settle();
	if(fullscreen_) return;
	if(maximized_ && max_area_.w > 0) r = max_area_;
	else if(floating_) r = fit(r);
	box_ = r;

	const int b = border_width();
	next_ = {
		r.x + b, r.y + b, std::max(1, r.w - 2 * b), std::max(1, r.h - 2 * b)};
	next_animate_ = animate;

	if(!mapped_ || !monitor_ || !tree_->node.enabled || inner_w_ <= 0) {
		held_ = false;
		return apply(next_, animate);
	}
	request_size(next_.w, next_.h);
	held_ = true;
	owner_->hold_resize(this);
}

void Client::release() {
	if(!held_) return;
	held_ = false;
	if(mapped_ && !fullscreen_) apply(next_, next_animate_);
}

void Client::apply(const Rect& r, bool animate) {
	const Rect from = drawn();
	inner_w_ = r.w;
	inner_h_ = r.h;
	configure(r.x, r.y, r.w, r.h);
	if(!animate) anim_.active = false;
	paint();
	if(animate) start_animation(from, r);
}

namespace {

struct Scale {
	wlr_surface* root;
	wlr_box clip;
	int ox, oy;
	float sx, sy;
};

void scale_buffer(wlr_scene_buffer* buf, int x, int y, void* data) {
	const auto& o = *static_cast<Scale*>(data);
	auto* s = wlr_scene_surface_try_from_buffer(buf);
	if(!s || wlr_surface_get_root_surface(s->surface) != o.root) return;

	const int w = s->surface->current.width;
	const int h = s->surface->current.height;

	if(w > 0 || h > 0)
		wlr_scene_buffer_set_dest_size(
			buf,
			std::max(1, static_cast<int>(std::lround(w * o.sx))),
			std::max(1, static_cast<int>(std::lround(h * o.sy))));
}

}  // namespace

void Client::paint() {
	int w = inner_w_, h = inner_h_;
	const int b = border_width();
	if(floating_ && !maximized_ && !fullscreen_ && !anim_.active && content_) {
		const wlr_box size = committed_size();
		if(size.width > 0) w = std::min(w, size.width);
		if(size.height > 0) h = std::min(h, size.height);
	}
	if(w <= 0 || h <= 0) return;
	const int max_r = std::min(w, h) / 2;
	auto lim = [max_r](int v) { return std::min(v, max_r); };
	const fx_corner_radii r = fullscreen_
								  ? corner_radii_none()
								  : corner_radii_new(lim(radii_.top_left),
													 lim(radii_.top_right),
													 lim(radii_.bottom_right),
													 lim(radii_.bottom_left));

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
		if(content_)
			wlr_scene_node_place_above(&border_->node, &content_->node);
	}
	if(content_) {
		wlr_box clip = clip_box();
		if(anim_.active) {
			const wlr_box size = committed_size();
			if(size.width > 0 && size.height > 0) {
				clip.width = size.width;
				clip.height = size.height;
			}
		} else {
			clip.width = w;
			clip.height = h;
		}

		const int u = std::min(b, 1);
		auto grow = [u](int v) { return v ? v + u : 0; };
		wlr_scene_tree_set_clip(content_,
								{
									{-content_->node.x - u,
									 -content_->node.y - u,
									 w + 2 * u,
									 h + 2 * u},
									corner_radii_new(grow(r.top_left),
													 grow(r.top_right),
													 grow(r.bottom_right),
													 grow(r.bottom_left))
		 });

		Scale o{surface(),
				clip,
				content_->node.x,
				content_->node.y,
				float(w) / clip.width,
				float(h) / clip.height};

		wlr_scene_node_for_each_buffer(&content_->node, scale_buffer, &o);
	}
}

void Client::start_animation(Rect from, const Rect& to) {
	const config::Config& cfg = owner_->config();
	if(!cfg.anim_enabled || cfg.anim_duration <= 0 || !visible()) {
		anim_.active = false;
		return;
	}

	if(anim_.active && anim_.to == to) {
		show(from);
		return;
	}

	if(from.w <= 0 || from.h <= 0)
		from = {to.x + to.w / 10, to.y + to.h / 10, to.w * 4 / 5, to.h * 4 / 5};

	anim_ = {from, to, std::chrono::steady_clock::now(), from != to};
	if(anim_.active) show(from);
}

bool Client::tick_animation(std::chrono::steady_clock::time_point now) {
	if(!anim_.active) return false;
	const config::Config& cfg = owner_->config();

	const std::chrono::duration<float, std::milli> elapsed = now - anim_.start;
	float t = elapsed.count() / std::max(1, cfg.anim_duration);
	if(t >= 1.0f || !tree_->node.enabled) {
		t = 1.0f;
		anim_.active = false;
	}

	const float k = anim::ease(cfg.anim_curve, t);
	auto mix = [k](int a, int b) {
		return static_cast<int>(std::lround(std::lerp(float(a), float(b), k)));
	};

	const Rect &a = anim_.from, &b = anim_.to;
	int x = mix(a.x, b.x), y = mix(a.y, b.y);
	show({x,
		  y,
		  std::max(1, mix(a.x + a.w, b.x + b.w) - x),
		  std::max(1, mix(a.y + a.h, b.y + b.h) - y)});
	if(!anim_.active) settle();
	return anim_.active;
}

void Client::set_monitor(Monitor* m) {
	if(task && m != monitor_) {
		if(monitor_)
			wlr_foreign_toplevel_handle_v1_output_leave(task->handle,
														monitor_->output);
		if(m)
			wlr_foreign_toplevel_handle_v1_output_enter(task->handle,
														m->output);
	}
	monitor_ = m;
}

void Client::drag_x(int dx, const Rect& full) {
	release();
	finish_animation();
	const Rect h = home_rect(full);
	wlr_scene_node_set_position(&tree_->node, h.x + dx, h.y);
}

void Client::glide(int dx, bool leave, const Rect& full) {
	release();
	home_ = home_rect(full);
	const config::Config& cfg = owner_->config();
	if(!cfg.anim_enabled || cfg.anim_duration <= 0) {
		leaving_ = anim_.active = false;
		show(home_);
		if(leave) wlr_scene_node_set_enabled(&tree_->node, false);
		return;
	}
	leaving_ = leave;  // settle() hides it when the animation ends
	anim_ = {
		drawn(),
		{home_.x + dx, home_.y, home_.w, home_.h},
		std::chrono::steady_clock::now(),
		true
	};
}

void Client::slide_in(int dx, int dy) {
	release();
	const Rect home = rest();
	set_visible(true);
	const config::Config& cfg = owner_->config();
	if(!cfg.anim_enabled || cfg.anim_duration <= 0) return;

	const Rect from{home.x + dx, home.y + dy, home.w, home.h};
	anim_ = {from, home, std::chrono::steady_clock::now(), true};
	show(from);
}

void Client::slide_out(int dx, int dy) {
	release();
	if(!visible()) return;
	const config::Config& cfg = owner_->config();
	if(!cfg.anim_enabled || cfg.anim_duration <= 0) return set_visible(false);

	home_ = rest();
	leaving_ = true;
	anim_ = {
		drawn(),
		{home_.x + dx, home_.y + dy, home_.w, home_.h},
		std::chrono::steady_clock::now(),
		true
	};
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
	auto* x = c.get();
	auto refresh = [x](void*) { x->refresh_configure(); };
	auto retitled = [x](void*) {
		if(x->owner_->hooks.retitled) x->owner_->hooks.retitled(x);
	};
	c->map_.connect(&surf->events.map, x, &XdgClient::handle_map);
	c->unmap_.connect(&surf->events.unmap, x, &XdgClient::handle_unmap);
	c->commit_.connect(&surf->events.commit, x, &XdgClient::handle_commit);
	c->destroy_.connect(&toplevel->events.destroy,
						[x](void*) { x->owner_->client_destroyed(x); });
	c->request_maximize_.connect(&toplevel->events.request_maximize, refresh);
	c->request_minimize_.connect(&toplevel->events.request_minimize, refresh);
	c->request_fullscreen_.connect(
		&toplevel->events.request_fullscreen, [x](void*) {
			x->owner_->set_fullscreen(x, x->toplevel_->requested.fullscreen);
		});
	c->request_move_.connect(&toplevel->events.request_move, [x](void* d) {
		auto* ev = static_cast<wlr_xdg_toplevel_move_event*>(d);
		x->owner_->seat()->begin_move(x, ev->serial);
	});
	c->request_resize_.connect(&toplevel->events.request_resize, [x](void* d) {
		auto* ev = static_cast<wlr_xdg_toplevel_resize_event*>(d);
		x->owner_->seat()->begin_resize(x, ev->edges, ev->serial);
	});
	c->set_title_.connect(&toplevel->events.set_title, retitled);
	c->set_app_id_.connect(&toplevel->events.set_app_id, retitled);

	return c;
}

void XdgClient::set_decoration(wlr_xdg_toplevel_decoration_v1* deco) {
	decoration_ = deco;
	decoration_mode_.connect(&deco->events.request_mode,
							 [this](void*) { apply_decoration_mode(); });
	decoration_destroy_.connect(&deco->events.destroy, [this](void*) {
		decoration_mode_.disconnect();
		decoration_destroy_.disconnect();
		decoration_ = nullptr;
	});
	apply_decoration_mode();
}

void XdgClient::apply_decoration_mode() {
	if(!decoration_ || !toplevel_->base->initialized) return;
	wlr_xdg_toplevel_decoration_v1_set_mode(
		decoration_,
		owner_->config().client_decorations
			? WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
			: WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

void XdgClient::handle_map() {
	mapped_ = true;
	owner_->client_mapped(this);
}

void XdgClient::handle_unmap() {
	mapped_ = false;
	owner_->client_unmapped(this);
}

void XdgClient::handle_commit() {
	if(toplevel_->base->initial_commit) {
		constexpr int kBoundsSince = 4;
		constexpr int kCapabilitiesSince = 5;
		const int version = wl_resource_get_version(toplevel_->resource);

		if(version >= kCapabilitiesSince)
			wlr_xdg_toplevel_set_wm_capabilities(
				toplevel_,
				WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE |
					WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN);

		Monitor* m = owner_->active_monitor();
		if(m && version >= kBoundsSince) {
			const int b2 = 2 * owner_->config().border_width;
			wlr_xdg_toplevel_set_bounds(toplevel_,
										std::max(1, m->usable.w - b2),
										std::max(1, m->usable.h - b2));
		}

		if(fullscreen_) wlr_xdg_toplevel_set_fullscreen(toplevel_, true);

		wlr_xdg_toplevel_set_tiled(toplevel_,
								   WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
									   WLR_EDGE_LEFT | WLR_EDGE_RIGHT);

		wlr_xdg_toplevel_set_size(toplevel_, 0, 0);
		apply_decoration_mode();
	}
	paint();
}

}  // namespace uwuwm::shell
