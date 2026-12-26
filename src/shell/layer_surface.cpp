#include "shell/layer_surface.hpp"

#include <wayland-util.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string_view>

#include "shell/easing.hpp"
#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

std::unique_ptr<LayerSurface>
LayerSurface::create(Shell* owner, wlr_layer_surface_v1* surface) {
	std::unique_ptr<LayerSurface> l(new LayerSurface(owner, surface));

	l->scene_ = wlr_scene_layer_surface_v1_create(
		owner->layer_tree(surface->pending.layer), surface);
	if(!l->scene_) return nullptr;

	auto* s = l.get();
	l->map_.connect(&surface->surface->events.map, [s](void*) {
		s->owner_->arrange_layers(s->surface_->output);
		if(std::string_view(s->surface_->namespace_) == "uwuwm-picker") {
			s->rest_y_ = s->scene_->tree->node.y;
			s->started_ = std::chrono::steady_clock::now();
			s->animating_ = true;
			wlr_output_schedule_frame(s->surface_->output);
		}
		if(s->surface_->current.keyboard_interactive &&
		   s->owner_->hooks.layer_focus)
			s->owner_->hooks.layer_focus(s->surface_);
	});
	l->unmap_.connect(&surface->surface->events.unmap, [s](void*) {
		s->animating_ = false;
		s->owner_->arrange_layers(s->surface_->output);
		if(s->owner_->hooks.layer_blur)
			s->owner_->hooks.layer_blur(s->surface_);
	});
	l->commit_.connect(&surface->surface->events.commit, [s](void*) {
		if(!s->surface_->initial_commit && s->surface_->current.committed == 0)
			return;

		wlr_scene_node_reparent(
			&s->scene_->tree->node,
			s->owner_->layer_tree(s->surface_->current.layer));
		s->owner_->arrange_layers(s->surface_->output);

		if(s->surface_->surface->mapped &&
		   (s->surface_->current.committed &
			WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)) {
			auto& hook = s->surface_->current.keyboard_interactive
							 ? s->owner_->hooks.layer_focus
							 : s->owner_->hooks.layer_blur;
			if(hook) hook(s->surface_);
		}
	});
	l->destroy_.connect(&surface->events.destroy, [s](void*) {
		auto* owner = s->owner_;
		auto* output = s->surface_->output;
		owner->layer_destroyed(s);
		owner->arrange_layers(output);
	});

	surface->data = l->scene_->tree;
	l->popup_.connect(&surface->events.new_popup, [s](void* data) {
		s->owner_->add_popup(static_cast<wlr_xdg_popup*>(data));
	});

	return l;
}

bool LayerSurface::tick(std::chrono::steady_clock::time_point now,
						const config::Config& cfg) {
	if(!animating_) return false;

	float t = 1.0f;
	if(cfg.anim_enabled && cfg.anim_duration > 0) {
		const std::chrono::duration<float, std::milli> elapsed = now - started_;
		t = std::min(elapsed.count() / cfg.anim_duration, 1.0f);
	}

	t = anim::ease(cfg.anim_curve, t);
	const int offset = static_cast<int>(std::lround((1.0f - t) * 48.0f));
	wlr_scene_node_set_position(
		&scene_->tree->node, scene_->tree->node.x, rest_y_ + offset);
	if(t >= 1) animating_ = false;
	return animating_;
}

}  // namespace uwuwm::shell
