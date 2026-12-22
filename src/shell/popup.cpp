#include "shell/popup.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>

#include "shell/monitor.hpp"
#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/types/wlr_xdg_decoration_v1.h"

namespace uwuwm::shell {

std::unique_ptr<Popup> Popup::create(Shell* owner, wlr_xdg_popup* popup) {
	if(!popup->parent) return nullptr;

	wlr_scene_tree* tree = nullptr;
	if(auto* layer = wlr_layer_surface_v1_try_from_wlr_surface(popup->parent))
		tree = static_cast<wlr_scene_tree*>(layer->data);
	else if(auto* xdg = wlr_xdg_surface_try_from_wlr_surface(popup->parent))
		tree = static_cast<wlr_scene_tree*>(xdg->data);
	if(!tree) return nullptr;

	std::unique_ptr<Popup> p(new Popup(owner, popup));

	popup->base->data = wlr_scene_xdg_surface_create(tree, popup->base);
	if(!popup->base->data) return nullptr;

	p->commit_.connect(&popup->base->surface->events.commit, handle_commit);
	p->destroy_.connect(&popup->events.destroy, handle_destroy);
	p->reposition_.connect(&popup->events.reposition, handle_reposition);
	return p;
}

void Popup::handle_commit(wl_listener* listener, void*) {
	Popup* self = wl_container_of(listener, self, commit_);
	if(self->popup_->base->initial_commit) {
		self->unconstrain();
		wlr_xdg_surface_schedule_configure(self->popup_->base);
	}
}

void Popup::handle_destroy(wl_listener* listener, void*) {
	Popup* self = wl_container_of(listener, self, destroy_);
	self->owner_->popup_destroyed(self);
}

void Popup::handle_reposition(wl_listener* listener, void*) {
	Popup* self = wl_container_of(listener, self, reposition_);
	self->unconstrain();
	if(self->popup_->base->initialized)
		wlr_xdg_surface_schedule_configure(self->popup_->base);
}

void Popup::unconstrain() {
	if(!popup_->parent) return;

	wlr_surface* top = popup_->parent;
	while(auto* x = wlr_xdg_surface_try_from_wlr_surface(top)) {
		if(x->role != WLR_XDG_SURFACE_ROLE_POPUP || !x->popup ||
		   !x->popup->parent)
			break;
		top = x->popup->parent;
	}

	if(auto* layer = wlr_layer_surface_v1_try_from_wlr_surface(top)) {
		if(!layer->data || !layer->output || !owner_->hooks.output_box) return;
		int x = 0, y = 0;
		wlr_scene_node_coords(
			&static_cast<wlr_scene_tree*>(layer->data)->node, &x, &y);
		const wlr_box full = owner_->hooks.output_box(layer->output);
		wlr_box box = {full.x - x, full.y - y, full.width, full.height};
		wlr_xdg_popup_unconstrain_from_box(popup_, &box);
		return;
	}

	wlr_xdg_surface* root =
		wlr_xdg_surface_try_from_wlr_surface(popup_->parent);
	while(root && root->role == WLR_XDG_SURFACE_ROLE_POPUP && root->popup &&
		  root->popup->parent)
		root = wlr_xdg_surface_try_from_wlr_surface(root->popup->parent);
	if(!root || root->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL || !root->data)
		return;

	int lx = 0, ly = 0;
	wlr_scene_node_coords(
		&static_cast<wlr_scene_tree*>(root->data)->node, &lx, &ly);
	lx -= root->geometry.x;
	ly -= root->geometry.y;

	const Monitor* m = owner_->monitor_at(lx, ly);
	if(!m) return;
	const Rect& a = m->usable;
	wlr_box box = {a.x - lx, a.y - ly, a.w, a.h};
	wlr_xdg_popup_unconstrain_from_box(popup_, &box);
}

}  // namespace uwuwm::shell
