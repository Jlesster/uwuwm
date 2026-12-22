#pragma once

#include "config/config.hpp"
#include "shell/rect.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"
#include "wlr/util/edges.h"

#include <algorithm>
#include <memory>

namespace uwuwm::shell {

class Monitor;
class Shell;

class Client {
public:
	static std::unique_ptr<Client>
	create(Shell* owner, wlr_xdg_toplevel* toplevel, wlr_scene_tree* parent);

	~Client() {
		if(tree_) wlr_scene_node_destroy(&tree_->node);
	}
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;

	Rect constrain(Rect r) const {
		const auto& s = toplevel_->current;
		const int b2 = 2 & border_width_;
		if(s.min_width > 0)
			r.w = std::max(r.w, static_cast<int>(s.min_width) + b2);
		if(s.min_height > 0)
			r.h = std::max(r.h, static_cast<int>(s.min_height) + b2);
		if(s.max_width > 0)
			r.w = std::min(r.w, static_cast<int>(s.max_width) + b2);
		if(s.max_width > 0)
			r.h = std::min(r.h, static_cast<int>(s.max_width) + b2);
		return r;
	}

	wlr_xdg_toplevel* toplevel() const { return toplevel_; }
	wlr_surface* surface() const { return toplevel_->base->surface; }
	wlr_scene_tree* tree() const { return tree_; }
	const char* title() const {
		return toplevel_->title ? toplevel_->title : "";
	}
	const char* app_id() const {
		return toplevel_->app_id ? toplevel_->app_id : "";
	}
	bool mapped() const { return mapped_; }
	void raise() { wlr_scene_node_raise_to_top(&tree_->node); }
	void close() { wlr_xdg_toplevel_send_close(toplevel_); }

	void activate(bool on) {
		active_ = on;
		wlr_xdg_toplevel_set_activated(toplevel_, on);
		set_border_color(on);
	}

	void set_geometry(Rect r) {
		if(fullscreen_) return;
		if(floating_) r = constrain(r);
		box_ = r;
		const int b = border_width_;
		const int w = std::max(1, r.w - 2 * b);
		const int h = std::max(1, r.h - 2 * b);
		inner_w_ = w;
		inner_h_ = h;
		wlr_scene_node_set_position(&tree_->node, r.x + b, r.y + b);
		wlr_xdg_toplevel_set_size(toplevel_, w, h);
		layout_border(w, h);
	}

	void set_fullscreen_geometry(const Rect& r) {
		inner_w_ = r.w;
		inner_h_ = r.h;
		wlr_scene_node_set_position(&tree_->node, r.x, r.y);
		wlr_xdg_toplevel_set_size(toplevel_, r.w, r.h);
		update_clip();
	}

	bool visible() const { return mapped_ && tree_->node.enabled; }
	void set_visible(bool on) { wlr_scene_node_set_enabled(&tree_->node, on); }

	size_t workspace() const { return ws_; }
	void set_workspace(size_t i) { ws_ = i; }
	void set_border_color(bool focused) {
		const float* col = focused ? border_focused_ : border_unfocused_;
		for(auto* r : border_)
			if(r) wlr_scene_rect_set_color(r, col);
	}

	Monitor* monitor() const { return monitor_; }
	void set_monitor(Monitor* m) { monitor_ = m; }

	bool fullscreen() const { return fullscreen_; }
	void set_fullscreen(bool on) {
		fullscreen_ = on;
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_fullscreen(toplevel_, on);
		for(auto* r : border_)
			if(r) wlr_scene_node_set_enabled(&r->node, !on);
	}

	bool floating() const { return floating_; }
	void set_floating(bool on) {
		floating_ = on;
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_tiled(toplevel_,
									   on ? 0
										  : (WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
											 WLR_EDGE_LEFT | WLR_EDGE_RIGHT));
	}
	const Rect& box() const { return box_; }
	int border_width() const { return border_width_; }
	void move_to(int x, int y) {
		box_.x = x;
		box_.y = y;
		wlr_scene_node_set_position(
			&tree_->node, x + border_width_, y + border_width_);
	}

	void apply_config(const config::Config& cfg) {
		border_width_ = cfg.border_width;
		std::copy_n(cfg.border_focused, 4, border_focused_);
		std::copy_n(cfg.border_unfocused, 4, border_unfocused_);
		set_border_color(active_);
		if(mapped_ && !fullscreen_) set_geometry(box_);
	}

	static void handle_map(wl_listener* listener, void* data);
	static void handle_unmap(wl_listener* listener, void* data);
	static void handle_commit(wl_listener* listener, void* data);
	static void handle_destroy(wl_listener* listener, void* data);
	static void handle_request_maximize(wl_listener* listener, void* data);
	static void handle_request_fullscreen(wl_listener* listener, void* data);
	static void handle_request_move(wl_listener* listener, void* data);
	static void handle_request_resize(wl_listener* listener, void* data);
	static void handle_request_minimize(wl_listener* listener, void* data);

private:
	Client(Shell* owner, wlr_xdg_toplevel* toplevel)
		: owner_(owner), toplevel_(toplevel) {}

	Shell* owner_ = nullptr;
	wlr_xdg_toplevel* toplevel_ = nullptr;
	wlr_scene_tree* tree_ = nullptr;

	bool mapped_ = false;
	bool fullscreen_ = false;
	bool floating_ = false;
	size_t ws_ = 0;

	Monitor* monitor_ = nullptr;

	float border_focused_[4] = {};
	float border_unfocused_[4] = {};
	bool active_ = false;

	Rect box_;
	int border_width_ = 2;
	wlr_scene_rect* border_[4] = {};
	wlr_scene_tree* content_ = nullptr;
	int inner_w_ = 0, inner_h_ = 0;

	void update_clip() {
		if(!content_ || inner_w_ <= 0 || inner_h_ <= 0) return;
		const wlr_box& geo = toplevel_->base->geometry;
		wlr_box clip = {geo.x, geo.y, inner_w_, inner_h_};
		wlr_scene_subsurface_tree_set_clip(&content_->node, &clip);
	}

	void layout_border(int w, int h) {
		const int b = border_width_;
		const Rect rects[4] = {
			{-b, -b, w + 2 * b, b},
			{-b, h,	 w + 2 * b, b},
			{-b, 0,	 b,			h},
			{w,	 0,	 b,			h}
		};
		for(int i = 0; i < 4; ++i) {
			if(!border_[i]) continue;
			wlr_scene_rect_set_size(border_[i], rects[i].w, rects[i].h);
			wlr_scene_node_set_position(
				&border_[i]->node, rects[i].x, rects[i].y);
		}
	}

	Listener map_;
	Listener unmap_;
	Listener commit_;
	Listener destroy_;
	Listener request_maximize_;
	Listener request_fullscreen_;
	Listener request_move_;
	Listener request_resize_;
	Listener request_minimize_;
};

}  // namespace uwuwm::shell
