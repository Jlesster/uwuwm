#pragma once

#include "config/config.hpp"
#include "shell/rect.hpp"
#include "shell/ghost.hpp"
#include "shell/task_handle.hpp"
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

template <class H> Rect clamp_hints(Rect r, const H& s, int b2) {
	auto hint = [b2](int v) { return std::min(v, 1 << 16) + b2; };
	if(s.min_width > 0) r.w = std::max(r.w, hint(s.min_width));
	if(s.min_height > 0) r.h = std::max(r.h, hint(s.min_height));
	if(s.max_width > 0) r.w = std::min(r.w, hint(s.max_width));
	if(s.max_height > 0) r.h = std::min(r.h, hint(s.max_height));
	return r;
}

class Client {
public:
	virtual ~Client() {
		if(tree_) wlr_scene_node_destroy(&tree_->node);
	}
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;

	wlr_ext_foreign_toplevel_handle_v1* toplevel_handle = nullptr;
	wlr_ext_image_capture_source_v1* capture_source = nullptr;
	wlr_scene_tree* capture_tree = nullptr;
	wlr_scene* capture_scene = nullptr;
	std::unique_ptr<TaskHandle> task;

	virtual wlr_surface* surface() const = 0;
	virtual const char* title() const = 0;
	virtual const char* app_id() const = 0;
	virtual void close() = 0;
	virtual Rect constrain(Rect r) const = 0;
	virtual bool wants_fullscreen() const = 0;
	virtual bool wants_float() const = 0;
	virtual wlr_box preferred_size() const = 0;
	virtual void refresh_configure() = 0;
	virtual wlr_surface* parent_surface() const = 0;
	virtual void refresh_decoration() {}
	virtual bool ready() const { return true; }

	virtual wlr_scene_tree* create_capture_tree(wlr_scene_tree* parent) {
		return wlr_scene_subsurface_tree_create(parent, surface());
	}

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

	void set_covered(bool covered);
	bool tick_fade(std::chrono::steady_clock::time_point now, bool blocked);
	std::unique_ptr<Ghost> close_ghost(Tween& t);
	void reset_fade();

	bool pad_child() const { return pad_child_; }
	void set_pad_child(bool on) { pad_child_ = on; }

	const std::string& pad() const { return pad_; }
	void set_pad(std::string name) {
		pad_ = std::move(name);
		pad_child_ = false;
	}
	bool locked() const { return locked_; }
	void set_locked(bool on) { locked_ = on; }
	bool held() const { return held_; }

	const std::string& initial_app_id() const { return initial_app_id_; }
	const std::string& initial_title() const { return initial_title_; }
	void remember_initial() {
		initial_app_id_ = app_id();
		initial_title_ = title();
	}

	std::chrono::steady_clock::time_point mapped_at{};

	Rect fit(Rect r) const {
		r = constrain(r);
		if(aspect_ > 0) {
			const int b2 = 2 * border_width_;
			const int iw = std::max(1, r.w - b2);
			r.h = static_cast<int>(std::lround(iw / aspect_)) + b2;
		}
		return r;
	}

	bool active() const { return active_; }

	void activate(bool on) {
		active_ = on;
		send_activated(on);
		set_border_color(on);
		if(on && !floating_) raise();
		if(task) wlr_foreign_toplevel_handle_v1_set_activated(task->handle, on);
	}

	void release();

	void set_geometry(Rect r, bool animate = true);
	void set_fullscreen_geometry(const Rect& r) {
		settle();
		stage(r, true);
	}

	bool moving() const { return anim_.active || (held_ && next_ != drawn()); }
	void drop_snapshot() {
		if(!snap_) return;
		wlr_scene_node_destroy(&snap_->node);
		snap_ = nullptr;
		set_content_opacity(1.0f);
	}

	bool leaving() const { return leaving_; }
	bool visible() const { return mapped_ && tree_->node.enabled && !leaving_; }
	void set_visible(bool on) {
		release();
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
	void set_monitor(Monitor* m);

	bool fullscreen() const { return fullscreen_; }
	void set_fullscreen(bool on) {
		held_ = false;
		fullscreen_ = on;
		send_fullscreen(on);
		if(border_) wlr_scene_node_set_enabled(&border_->node, !on);
		if(task)
			wlr_foreign_toplevel_handle_v1_set_fullscreen(task->handle, on);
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
			if(on)
				restore_box_ = box_;
			else
				box_ = restore_box_;
		}
		maximized_ = on;
		send_maximized(on);
		if(task) wlr_foreign_toplevel_handle_v1_set_maximized(task->handle, on);
	}

	const Rect& box() const { return box_; }
	const Rect& float_box() const { return float_box_; }
	void save_float_box() { float_box_ = box_; }
	int border_width() const { return bare_ ? 0 : border_width_; }
	void move_to(int x, int y) {
		release();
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

	void drag_x(int dx, const Rect& full);
	void glide(int dx, bool leave, const Rect& full);
	Rect home_rect(const Rect& full) const {
		if(fullscreen_) return full;
		const int b = border_width();
		return {box_.x + b, box_.y + b, inner_w_, inner_h_};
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
		held_ = false;
		anim_.active = false;
		leaving_ = false;
		inner_w_ = inner_h_ = 0;
	}

	void repaint() {
		if(!mapped_ || !tree_->node.enabled) return;
		if(anim_.active || snap_ || floating_) paint();
	}

protected:
	explicit Client(Shell* owner) : owner_(owner) {}

	virtual void configure(int x, int y, int w, int h) = 0;
	virtual void send_activated(bool on) = 0;
	virtual void send_fullscreen(bool on) = 0;
	virtual void send_maximized(bool on) = 0;
	virtual void send_tiled(bool tiled) = 0;
	virtual wlr_box clip_box() const = 0;
	virtual wlr_box committed_size() const = 0;
	virtual void sync_position(int, int) {}
	virtual void request_size(int, int) {}
	void apply(const Rect& r, bool animate);
	void stage(const Rect& r, bool animate);
	void take_snapshot();
	void set_content_opacity(float a);

	static void
	snapshot_buffer(wlr_scene_buffer* buf, int x, int y, void* data);

	bool init_tree(wlr_scene_tree* parent);
	void init_borders();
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
		paint();
	}

	void start_animation(Rect from, const Rect& to);

	void show_body(bool on);
	std::unique_ptr<Ghost> make_ghost();

	bool bare_ = false;
	bool mapped_ = false;
	bool fullscreen_ = false;
	bool maximized_ = false;
	bool floating_ = false;
	bool active_ = false;
	bool sticky_ = false;
	bool focusable_ = true;
	bool locked_ = false;
	bool leaving_ = false;
	bool lifted_ = false;
	bool next_animate_ = false;
	bool held_ = false;
	bool pad_child_ = false;
	bool covered_ = false;

	static inline uint64_t next_id_ = 1;
	const uint64_t id_ = next_id_++;
	size_t ws_ = 0;
	float border_focused_[4] = {};
	float border_unfocused_[4] = {};
	float aspect_ = 0;
	int border_width_ = 2;
	int inner_w_ = 0, inner_h_ = 0;
	int snap_w_ = 0, snap_h_ = 0;

	std::string pad_;
	std::string initial_title_;
	std::string initial_app_id_;

	std::unique_ptr<Ghost> ghost_;

	Rect box_;
	Rect home_;
	Rect float_box_{};
	Rect max_area_{};
	Rect restore_box_{};
	Rect next_{};

	Tween fade_;

	Shell* owner_ = nullptr;
	Monitor* monitor_ = nullptr;
	wlr_scene_tree* tree_ = nullptr;
	wlr_scene_tree* snap_ = nullptr;
	wlr_scene_tree* content_ = nullptr;
	wlr_scene_rect* border_ = nullptr;
	fx_corner_radii radii_{};
};

class XdgClient : public Client {
public:
	static std::unique_ptr<Client>
	create(Shell* owner, wlr_xdg_toplevel* toplevel, wlr_scene_tree* parent);

	void set_dialog() { dialog_ = true; }

	wlr_scene_tree* create_capture_tree(wlr_scene_tree* parent) override {
		return wlr_scene_xdg_surface_create(parent, toplevel_->base);
	}

	wlr_surface* surface() const override { return toplevel_->base->surface; }
	const char* title() const override {
		return toplevel_->title ? toplevel_->title : "";
	}
	const char* app_id() const override {
		return toplevel_->app_id ? toplevel_->app_id : "";
	}
	void close() override { wlr_xdg_toplevel_send_close(toplevel_); }
	Rect constrain(Rect r) const override {
		return clamp_hints(r, toplevel_->current, 2 * border_width_);
	}
	bool wants_fullscreen() const override {
		return toplevel_->requested.fullscreen;
	}
	bool wants_float() const override {
		const auto& s = toplevel_->current;
		const bool fixed = s.min_width > 0 && s.min_height > 0 &&
		                   s.min_width == s.max_width &&
		                   s.min_height == s.max_height;
		return dialog_ || toplevel_->parent || fixed;
	}
	wlr_box preferred_size() const override {
		return toplevel_->base->geometry;
	}
	void refresh_configure() override {
		if(toplevel_->base->initialized)
			wlr_xdg_surface_schedule_configure(toplevel_->base);
	}

	void refresh_decoration() override { apply_decoration_mode(); }

	void set_decoration(wlr_xdg_toplevel_decoration_v1* deco);

protected:
	void configure(int x, int y, int w, int h) override {
		wlr_scene_node_set_position(&tree_->node, x, y);
		request_size(w, h);
	}
	void request_size(int w, int h) override {
		if(toplevel_->scheduled.width != w || toplevel_->scheduled.height != h)
			size_serial_ = wlr_xdg_toplevel_set_size(toplevel_, w, h);
	}
	bool ready() const override {
		const uint32_t acked = toplevel_->base->current.configure_serial;
		return static_cast<int32_t>(acked - size_serial_) >= 0;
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
	void send_tiled(bool) override {
		if(toplevel_->base->initialized)
			wlr_xdg_toplevel_set_tiled(toplevel_,
			                           WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
			                               WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
	}
	wlr_box clip_box() const override {
		const wlr_box& geo = toplevel_->base->geometry;
		return {geo.x, geo.y, inner_w_, inner_h_};
	}
	wlr_box committed_size() const override {
		return toplevel_->base->geometry;
	}
	wlr_surface* parent_surface() const override {
		return toplevel_->parent ? toplevel_->parent->base->surface : nullptr;
	}

private:
	XdgClient(Shell* owner, wlr_xdg_toplevel* toplevel)
	    : Client(owner), toplevel_(toplevel) {}

	void apply_decoration_mode();
	void handle_map();
	void handle_unmap();
	void handle_commit();

	bool dialog_ = false;

	uint32_t size_serial_ = 0;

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
