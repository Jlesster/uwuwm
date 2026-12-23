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
	virtual ~Client() {
		if(tree_) wlr_scene_node_destroy(&tree_->node);
	}
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;

	virtual wlr_surface* surface() const = 0;
	virtual const char* title() const = 0;
	virtual const char* app_id() const = 0;
	virtual void close() = 0;
	virtual Rect constrain(Rect r) const = 0;
	virtual bool wants_fullscreen() const = 0;
	virtual bool wants_float() const = 0;
	virtual wlr_box preferred_size() const = 0;
	virtual void refresh_configure() = 0;

	wlr_scene_tree* tree() const { return tree_; }
	bool mapped() const { return mapped_; }
	uint64_t id() const { return id_; }
	void raise() { wlr_scene_node_raise_to_top(&tree_->node); }

	void activate(bool on) {
		active_ = on;
		send_activated(on);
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
		configure(r.x + b, r.y + b, w, h);
		layout_border(w, h);
	}

	void set_fullscreen_geometry(const Rect& r) {
		inner_w_ = r.w;
		inner_h_ = r.h;
		configure(r.x, r.y, r.w, r.h);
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
		send_fullscreen(on);
		for(auto* r : border_)
			if(r) wlr_scene_node_set_enabled(&r->node, !on);
	}

	bool floating() const { return floating_; }
	void set_floating(bool on) {
		floating_ = on;
		send_tiled(!on);
	}

	const Rect& box() const { return box_; }
	int border_width() const { return border_width_; }
	void move_to(int x, int y) {
		box_.x = x;
		box_.y = y;
		wlr_scene_node_set_position(
			&tree_->node, x + border_width_, y + border_width_);
		sync_position(x + border_width_, y + border_width_);
	}

	void apply_config(const config::Config& cfg) {
		border_width_ = cfg.border_width;
		std::copy_n(cfg.border_focused, 4, border_focused_);
		std::copy_n(cfg.border_unfocused, 4, border_unfocused_);
		set_border_color(active_);
		if(mapped_ && !fullscreen_) set_geometry(box_);
	}

protected:
	explicit Client(Shell* owner) : owner_(owner) {}

	virtual void configure(int x, int y, int w, int h) = 0;
	virtual void send_activated(bool on) = 0;
	virtual void send_fullscreen(bool on) = 0;
	virtual void send_tiled(bool tiled) = 0;
	virtual wlr_box clip_box() const = 0;
	virtual void sync_position(int, int) {}

	bool init_tree(wlr_scene_tree* parent);
	void init_borders();
	void update_clip();
	void layout_border(int w, int h);

	Shell* owner_ = nullptr;
	Monitor* monitor_ = nullptr;
	wlr_scene_tree* tree_ = nullptr;
	wlr_scene_tree* content_ = nullptr;
	wlr_scene_rect* border_[4] = {};

	static inline uint64_t next_id_ = 1;
	const uint64_t id_ = next_id_++;

	bool mapped_ = false;
	bool fullscreen_ = false;
	bool floating_ = false;
	bool active_ = false;
	size_t ws_ = 0;
	float border_focused_[4] = {};
	float border_unfocused_[4] = {};
	int border_width_ = 2;
	int inner_w_ = 0, inner_h_ = 0;
	Rect box_;
};

class XdgClient : public Client {
public:
	static std::unique_ptr<Client>
	create(Shell* owner, wlr_xdg_toplevel* toplevel, wlr_scene_tree* parent);

	wlr_surface* surface() const override { return toplevel_->base->surface; }
	const char* title() const override {
		return toplevel_->title ? toplevel_->title : "";
	}
	const char* app_id() const override {
		return toplevel_->app_id ? toplevel_->app_id : "";
	}
	void close() override { wlr_xdg_toplevel_send_close(toplevel_); }
	Rect constrain(Rect r) const override {
		const auto& s = toplevel_->current;
		const int b2 = 2 * border_width_;
		if(s.min_width > 0)
			r.w = std::max(r.w, static_cast<int>(s.min_width) + b2);
		if(s.min_height > 0)
			r.h = std::max(r.h, static_cast<int>(s.min_height) + b2);
		if(s.max_width > 0)
			r.w = std::min(r.w, static_cast<int>(s.max_width) + b2);
		if(s.max_height > 0)
			r.h = std::min(r.h, static_cast<int>(s.max_height) + b2);
		return r;
	}
	bool wants_fullscreen() const override {
		return toplevel_->requested.fullscreen;
	}
	bool wants_float() const override { return toplevel_->parent != nullptr; }
	wlr_box preferred_size() const override {
		return toplevel_->base->geometry;
	}
	void refresh_configure() override {
		if(toplevel_->base->initialized)
			wlr_xdg_surface_schedule_configure(toplevel_->base);
	}

	void set_decoration(wlr_xdg_toplevel_decoration_v1* deco);

	static void handle_map(wl_listener* listener, void* data);
	static void handle_unmap(wl_listener* listener, void* data);
	static void handle_commit(wl_listener* listener, void* data);
	static void handle_destroy(wl_listener* listener, void* data);
	static void handle_request_maximize(wl_listener* listener, void* data);
	static void handle_request_fullscreen(wl_listener* listener, void* data);
	static void handle_request_move(wl_listener* listener, void* data);
	static void handle_request_resize(wl_listener* listener, void* data);
	static void handle_request_minimize(wl_listener* listener, void* data);

protected:
	void configure(int x, int y, int w, int h) override {
		wlr_scene_node_set_position(&tree_->node, x, y);
		wlr_xdg_toplevel_set_size(toplevel_, w, h);
	}
	void send_activated(bool on) override {
		wlr_xdg_toplevel_set_activated(toplevel_, on);
	}
	void send_fullscreen(bool on) override {
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_fullscreen(toplevel_, on);
	}
	void send_tiled(bool tiled) override {
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_tiled(toplevel_,
									   tiled ? (WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
												WLR_EDGE_LEFT | WLR_EDGE_RIGHT)
											 : 0);
	}
	wlr_box clip_box() const override {
		const wlr_box& geo = toplevel_->base->geometry;
		return {geo.x, geo.y, inner_w_, inner_h_};
	}

private:
	XdgClient(Shell* owner, wlr_xdg_toplevel* toplevel)
		: Client(owner), toplevel_(toplevel) {}

	void apply_decoration_mode();
	static void handle_decoration_mode(wl_listener* listener, void* data);
	static void handle_decoration_destroy(wl_listener* listener, void* data);

	wlr_xdg_toplevel* toplevel_ = nullptr;
	wlr_xdg_toplevel_decoration_v1* decoration_ = nullptr;

	Listener map_;
	Listener unmap_;
	Listener commit_;
	Listener destroy_;
	Listener request_maximize_;
	Listener request_fullscreen_;
	Listener request_move_;
	Listener request_resize_;
	Listener request_minimize_;
	Listener decoration_mode_;
	Listener decoration_destroy_;
};

}  // namespace uwuwm::shell
