#pragma once

#include "config/config.hpp"
#include "shell/rect.hpp"
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"
#include "wlr/util/edges.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>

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

	wlr_ext_foreign_toplevel_handle_v1* toplevel_handle = nullptr;
	wlr_ext_image_capture_source_v1* capture_source = nullptr;

	virtual wlr_surface* surface() const = 0;
	virtual const char* title() const = 0;
	virtual const char* app_id() const = 0;
	virtual void close() = 0;
	virtual Rect constrain(Rect r) const = 0;
	virtual bool wants_fullscreen() const = 0;
	virtual bool wants_float() const = 0;
	virtual wlr_box preferred_size() const = 0;
	virtual void refresh_configure() = 0;
	virtual void send_suspended(bool) {};
	virtual void refresh_decoration() {}

	wlr_scene_tree* tree() const { return tree_; }
	bool mapped() const { return mapped_; }
	uint64_t id() const { return id_; }
	void raise() { wlr_scene_node_raise_to_top(&tree_->node); }

	bool sticky() const { return sticky_; }
	void set_sticky(bool on) { sticky_ = on; }
	bool focusable() const { return focusable_; }
	void set_focusable(bool on) { focusable_ = on; }
	float aspect() const { return aspect_; }
	void set_aspect(float a) { aspect_ = a; }

	const std::string& pad() const { return pad_; }
	void set_pad(std::string name) { pad_ = std::move(name); }
	bool locked() const { return locked_; }
	void set_locked(bool on) { locked_ = on; }

	Rect fit(Rect r) const {
		r = constrain(r);
		if(aspect_ > 0) {
			const int b2 = 2 * border_width_;
			const int iw = std::max(1, r.w - b2);
			r.h = static_cast<int>(std::lround(iw / aspect_)) + b2;
		}
		return r;
	}

	void activate(bool on) {
		active_ = on;
		send_activated(on);
		set_border_color(on);
	}

	void set_geometry(Rect r, bool animate = true) {
		settle();
		if(fullscreen_) return;
		if(maximized_ && max_area_.w > 0) r = max_area_;
		else if(floating_) r = fit(r);
		box_ = r;
		const int b = border_width();
		const int w = std::max(1, r.w - 2 * b);
		const int h = std::max(1, r.h - 2 * b);
		const Rect from = drawn();
		inner_w_ = w;
		inner_h_ = h;
		configure(r.x + b, r.y + b, w, h);
		paint();
		if(animate) start_animation(from, {r.x + b, r.y + b, w, h});
		else anim_.active = false;
	}

	void set_fullscreen_geometry(const Rect& r) {
		settle();
		const Rect from = drawn();
		anim_.active = false;
		inner_w_ = r.w;
		inner_h_ = r.h;
		configure(r.x, r.y, r.w, r.h);
		update_clip();
		start_animation(from, r);
	}

	bool leaving() const { return leaving_; }
	bool visible() const { return mapped_ && tree_->node.enabled && !leaving_; }
	void set_visible(bool on) {
		settle();
		wlr_scene_node_set_enabled(&tree_->node, on);
	}

	size_t workspace() const { return ws_; }
	void set_workspace(size_t i) { ws_ = i; }
	void set_border_color(bool focused) {
		const float* col = focused ? border_focused_ : border_unfocused_;
		if(border_) wlr_scene_rect_set_color(border_, col);
	}

	Monitor* monitor() const { return monitor_; }
	void set_monitor(Monitor* m) { monitor_ = m; }

	bool fullscreen() const { return fullscreen_; }
	void set_fullscreen(bool on) {
		fullscreen_ = on;
		send_fullscreen(on);
		if(border_) wlr_scene_node_set_enabled(&border_->node, !on);
	}

	bool floating() const { return floating_; }
	bool lifted() const { return lifted_; }
	void set_lifted(bool on) { lifted_ = on; }
	void set_floating(bool on) {
		floating_ = on;
		if(on) bare_ = false;
		send_tiled(!on);
	}

	bool maximized() const { return maximized_; }
	void set_max_area(const Rect& r) { max_area_ = r; }
	void set_maximized(bool on) {
		if(maximized_ == on) return;
		if(floating_) {
			if(on) restore_box_ = box_;
			else box_ = restore_box_;
		}
		maximized_ = on;
		send_maximized(on);
	}

	const Rect& box() const { return box_; }
	const Rect& float_box() const { return float_box_; }
	void save_float_box() { float_box_ = box_; }
	int border_width() const { return bare_ ? 0 : border_width_; }
	void move_to(int x, int y) {
		finish_animation();
		box_.x = x;
		box_.y = y;
		wlr_scene_node_set_position(
			&tree_->node, x + border_width(), y + border_width());
		sync_position(x + border_width(), y + border_width());
	}

	void apply_config(const config::Config& cfg) {
		border_width_ = cfg.border_width;
		std::copy_n(cfg.border_focused, 4, border_focused_);
		std::copy_n(cfg.border_unfocused, 4, border_unfocused_);
		set_border_color(active_);
		if(mapped_ && !fullscreen_) set_geometry(box_);
	}

	void set_bare(bool on) { bare_ = on; }
	void set_corners(fx_corner_radii r) {
		radii_ = r;
		paint();
	}

	bool tick_animation(std::chrono::steady_clock::time_point now);
	void slide_in(int dx, int dy);
	void slide_out(int dx, int dy);
	void finish_animation() {
		if(leaving_) return settle();
		if(!anim_.active) return;
		anim_.active = false;
		show(anim_.to);
	}
	void reset_animation() {
		anim_.active = false;
		leaving_ = false;
		inner_w_ = inner_h_ = 0;
	}

protected:
	explicit Client(Shell* owner) : owner_(owner) {}

	virtual void configure(int x, int y, int w, int h) = 0;
	virtual void send_activated(bool on) = 0;
	virtual void send_fullscreen(bool on) = 0;
	virtual void send_maximized(bool on) = 0;
	virtual void send_tiled(bool tiled) = 0;
	virtual wlr_box clip_box() const = 0;
	virtual void sync_position(int, int) {}

	bool init_tree(wlr_scene_tree* parent);
	void init_borders();
	void update_clip();
	void paint();

	struct Anim {
		Rect from, to;
		std::chrono::steady_clock::time_point start;
		bool active = false;
	} anim_;

	Rect drawn() const {
		return {tree_->node.x, tree_->node.y, inner_w_, inner_h_};
	}
	Rect rest() const {
		return leaving_ ? home_ : anim_.active ? anim_.to : drawn();
	}

	void settle() {
		if(!leaving_) return;
		leaving_ = false;
		anim_.active = false;
		wlr_scene_node_set_enabled(&tree_->node, false);
		show(home_);
	}

	void show(const Rect& r) {
		wlr_scene_node_set_position(&tree_->node, r.x, r.y);
		inner_w_ = r.w;
		inner_h_ = r.h;
		update_clip();
	}

	void start_animation(Rect from, const Rect& to);

	Shell* owner_ = nullptr;
	Monitor* monitor_ = nullptr;
	wlr_scene_tree* tree_ = nullptr;
	wlr_scene_tree* content_ = nullptr;
	wlr_scene_rect* border_ = nullptr;
	fx_corner_radii radii_{};

	static inline uint64_t next_id_ = 1;
	const uint64_t id_ = next_id_++;

	bool bare_ = false;
	bool mapped_ = false;
	bool fullscreen_ = false;
	bool maximized_ = false;
	bool floating_ = false;
	bool active_ = false;
	bool sticky_ = false;
	bool focusable_ = false;
	bool locked_ = false;
	bool leaving_ = false;
	bool lifted_ = false;

	size_t ws_ = 0;
	float border_focused_[4] = {};
	float border_unfocused_[4] = {};
	float aspect_ = 0;
	int border_width_ = 2;
	int inner_w_ = 0, inner_h_ = 0;

	std::string pad_;

	Rect box_;
	Rect home_;
	Rect float_box_{};
	Rect max_area_{};
	Rect restore_box_{};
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
		auto hint = [b2](int v) { return std::min(v, 1 << 16) + b2; };
		if(s.min_width > 0) r.w = std::max(r.w, hint(s.min_width));
		if(s.min_height > 0) r.h = std::max(r.h, hint(s.min_height));
		if(s.max_width > 0) r.w = std::min(r.w, hint(s.max_width));
		if(s.max_height > 0) r.h = std::min(r.h, hint(s.max_height));
		return r;
	}
	bool wants_fullscreen() const override {
		return toplevel_->requested.fullscreen;
	}
	bool wants_float() const override {
		const auto& s = toplevel_->current;
		const bool fixed = s.min_width > 0 && s.min_height > 0 &&
						   s.min_width == s.max_width &&
						   s.min_height == s.max_height;
		return toplevel_->parent || fixed;
	}
	wlr_box preferred_size() const override {
		return toplevel_->base->geometry;
	}
	void refresh_configure() override {
		if(toplevel_->base->initialized)
			wlr_xdg_surface_schedule_configure(toplevel_->base);
	}

	void send_suspended(bool on) override {
		if(toplevel_->base->initialized &&
		   wl_resource_get_version(toplevel_->resource) >= 6)
			wlr_xdg_toplevel_set_suspended(toplevel_, on);
	}

	void refresh_decoration() override { apply_decoration_mode(); }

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
	static void handle_retitle_title(wl_listener* listener, void* data);
	static void handle_retitle_app(wl_listener* listener, void* data);

protected:
	void configure(int x, int y, int w, int h) override {
		wlr_scene_node_set_position(&tree_->node, x, y);
		if(toplevel_->scheduled.width != w || toplevel_->scheduled.height != h)
			wlr_xdg_toplevel_set_size(toplevel_, w, h);
	}
	void send_activated(bool on) override {
		wlr_xdg_toplevel_set_activated(toplevel_, on);
	}
	void send_fullscreen(bool on) override {
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_fullscreen(toplevel_, on);
	}
	void send_maximized(bool on) override {
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_maximized(toplevel_, on);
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
	Listener set_title_;
	Listener set_app_id_;
};

}  // namespace uwuwm::shell
