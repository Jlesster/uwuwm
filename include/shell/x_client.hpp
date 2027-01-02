#pragma once

#include <memory>
#include "shell/client.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

class XClient : public Client {
public:
	static std::unique_ptr<Client>
	create(Shell* owner, wlr_xwayland_surface* xs, wlr_scene_tree* parent);

	wlr_surface* surface() const override { return xs_->surface; }
	const char* title() const override { return xs_->title ? xs_->title : ""; }
	const char* app_id() const override {
		return xs_->class_ ? xs_->class_ : "";
	}
	void close() override { wlr_xwayland_surface_close(xs_); }
	Rect constrain(Rect r) const override;
	bool wants_fullscreen() const override { return xs_->fullscreen; }

	// needs <algorithm> and the wlroots xwayland header
	bool wants_float() const override {
		if(xs_->modal || xs_->parent) return true;

		for(auto type : {WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DIALOG,
		                 WLR_XWAYLAND_NET_WM_WINDOW_TYPE_SPLASH,
		                 WLR_XWAYLAND_NET_WM_WINDOW_TYPE_UTILITY,
		                 WLR_XWAYLAND_NET_WM_WINDOW_TYPE_TOOLBAR})
			if(wlr_xwayland_surface_has_window_type(xs_, type)) return true;

		// fixed size on either axis
		const auto* h = xs_->size_hints;
		return h && ((h->min_width > 0 && h->min_width == h->max_width) ||
		             (h->min_height > 0 && h->min_height == h->max_height));
	}

	wlr_box preferred_size() const override {
		return {xs_->x, xs_->y, xs_->width, xs_->height};
	}
	void refresh_configure() override {
		wlr_xwayland_surface_configure(
		    xs_, xs_->x, xs_->y, xs_->width, xs_->height);
	}
	wlr_surface* parent_surface() const override {
		return xs_->parent ? xs_->parent->surface : nullptr;
	}

protected:
	void configure(int x, int y, int w, int h) override {
		wlr_scene_node_set_position(&tree_->node, x, y);
		wlr_xwayland_surface_configure(xs_, x, y, w, h);
		paint();
	}
	void send_activated(bool on) override {
		wlr_xwayland_surface_activate(xs_, on);
		if(on) wlr_xwayland_surface_restack(xs_, nullptr, XCB_STACK_MODE_ABOVE);
	}
	void send_fullscreen(bool on) override {
		wlr_xwayland_surface_set_fullscreen(xs_, on);
	}
	void send_maximized(bool on) override {
		wlr_xwayland_surface_set_maximized(xs_, on, on);
	}
	void send_tiled(bool) override {}
	wlr_box clip_box() const override { return {0, 0, inner_w_, inner_h_}; }
	wlr_box committed_size() const override {
		const auto& s = surface()->current;
		return {0, 0, s.width, s.height};
	}
	void sync_position(int x, int y) override {
		wlr_xwayland_surface_configure(xs_, x, y, xs_->width, xs_->height);
	}

private:
	XClient(Shell* owner, wlr_xwayland_surface* xs) : Client(owner), xs_(xs) {}

	void handle_map();
	void handle_unmap();
	void handle_request_configure(wlr_xwayland_surface_configure_event* ev);

	wlr_xwayland_surface* xs_ = nullptr;
	wlr_scene_tree* unmanaged_ = nullptr;

	Listener associate_;
	Listener dissociate_;
	Listener map_;
	Listener unmap_;
	Listener destroy_;
	Listener moved_;
	Listener request_configure_;
	Listener request_fullscreen_;
	Listener request_activate_;
	Listener set_title_;
	Listener set_class_;
};

}  // namespace uwuwm::shell
