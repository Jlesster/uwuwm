#include "shell/layer_surface.hpp"
#include <wayland-util.h>
#include <memory>

#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

std::unique_ptr<LayerSurface>
LayerSurface::create(Shell* owner, wlr_layer_surface_v1* surface) {
	std::unique_ptr<LayerSurface> l(new LayerSurface(owner, surface));

	l->scene_ = wlr_scene_layer_surface_v1_create(
		owner->layer_tree(surface->pending.layer), surface);
	if(!l->scene_) return nullptr;

	l->map_.connect(&surface->surface->events.map, handle_map);
	l->unmap_.connect(&surface->surface->events.unmap, handle_unmap);
	l->commit_.connect(&surface->surface->events.commit, handle_commit);
	l->destroy_.connect(&surface->events.destroy, handle_destroy);

	surface->data = l->scene_->tree;
	l->popup_.connect(&surface->events.new_popup, handle_new_popup);

	return l;
}

void LayerSurface::handle_map(wl_listener* listener, void*) {
	LayerSurface* self = wl_container_of(listener, self, map_);
	self->owner_->arrange_layers(self->surface_->output);

	if(self->surface_->current.keyboard_interactive &&
	   self->owner_->hooks.layer_focus)
		self->owner_->hooks.layer_focus(self->surface_);
}

void LayerSurface::handle_unmap(wl_listener* listener, void*) {
	LayerSurface* self = wl_container_of(listener, self, unmap_);
	self->owner_->arrange_layers(self->surface_->output);

	if(self->owner_->hooks.layer_blur)
		self->owner_->hooks.layer_blur(self->surface_);
}

void LayerSurface::handle_commit(wl_listener* listener, void*) {
	LayerSurface* self = wl_container_of(listener, self, commit_);
	wlr_layer_surface_v1* s = self->surface_;
	if(!s->initial_commit && s->current.committed == 0) return;

	wlr_scene_node_reparent(&self->scene_->tree->node,
							self->owner_->layer_tree(s->current.layer));
	self->owner_->arrange_layers(s->output);

	if(s->surface->mapped &&
	   (s->current.committed &
		WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)) {
		auto& hook = s->current.keyboard_interactive
						 ? self->owner_->hooks.layer_focus
						 : self->owner_->hooks.layer_blur;
		if(hook) hook(s);
	}
}

void LayerSurface::handle_destroy(wl_listener* listener, void*) {
	LayerSurface* self = wl_container_of(listener, self, destroy_);
	Shell* owner = self->owner_;
	wlr_output* output = self->surface_->output;
	owner->layer_destroyed(self);
	owner->arrange_layers(output);
}

void LayerSurface::handle_new_popup(wl_listener* listener, void* data) {
	LayerSurface* self = wl_container_of(listener, self, popup_);
	self->owner_->add_popup(static_cast<wlr_xdg_popup*>(data));
}

}  // namespace uwuwm::shell

