#include "backend/session_lock.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>
#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr/util/box.h"

namespace uwuwm {

SessionLock::SessionLock(wl_display* display,
						 wlr_scene* scene,
						 wlr_output_layout* layout,
						 input::Seat* seat)
	: layout_(layout), seat_(seat) {
	tree_ = wlr_scene_tree_create(&scene->tree);
	const float black[4] = {0, 0, 0, 1};
	blank_ = wlr_scene_rect_create(tree_, 0, 0, black);
	wlr_scene_node_set_enabled(&tree_->node, false);

	auto* mgr = wlr_session_lock_manager_v1_create(display);
	new_lock_.connect(
		&mgr->events.new_lock, this, &SessionLock::handle_new_lock);
}

void SessionLock::arrange() {
	wlr_box all{};
	wlr_output_layout_get_box(layout_, nullptr, &all);
	wlr_scene_node_set_position(&blank_->node, all.x, all.y);
	wlr_scene_rect_set_size(blank_, all.width, all.height);

	for(auto& s : surfaces_) {
		wlr_box box{};
		wlr_output_layout_get_box(layout_, s->wlr->output, &box);
		if(wlr_box_empty(&box)) continue;
		wlr_scene_node_set_position(&s->tree->node, box.x, box.y);
		wlr_session_lock_surface_v1_configure(s->wlr, box.width, box.height);
	}
}

shell::Shell::Hit SessionLock::hit_test(double x, double y) const {
	shell::Shell::Hit h;
	auto* node = wlr_scene_node_at(&tree_->node, x, y, &h.sx, &h.sy);
	if(!node || node->type != WLR_SCENE_NODE_BUFFER) return h;
	auto* ss =
		wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
	if(ss) h.surface = ss->surface;
	return h;
}

void SessionLock::handle_new_lock(wlr_session_lock_v1* lock) {
	if(lock_) {
		wlr_session_lock_v1_destroy(lock);
		return;
	}

	lock_ = lock;
	locked_ = true;
	new_surface_.connect(
		&lock->events.new_surface, this, &SessionLock::handle_new_surface);
	unlock_.connect(&lock->events.unlock, [this](void*) {
		locked_ = false;
		wlr_scene_node_set_enabled(&tree_->node, false);
		seat_->unlock();
	});
	destroy_.connect(&lock->events.destroy, [this](void*) {
		new_surface_.disconnect();
		unlock_.disconnect();
		destroy_.disconnect();
		lock_ = nullptr;
	});

	wlr_scene_node_set_enabled(&tree_->node, true);
	arrange();
	seat_->lock(nullptr);
	wlr_session_lock_v1_send_locked(lock);
}

void SessionLock::handle_new_surface(wlr_session_lock_surface_v1* surface) {
	auto s = std::make_unique<Surface>();
	s->wlr = surface;
	s->tree = wlr_scene_subsurface_tree_create(tree_, s->wlr->surface);
	if(!s->tree) return;
	auto* x = s.get();
	s->map.connect(&s->wlr->surface->events.map,
				   [this, x](void*) { seat_->lock(x->wlr->surface); });
	s->destroy.connect(&s->wlr->events.destroy,
					   [this, x](void*) { remove_surface(x); });
	surfaces_.push_back(std::move(s));
	arrange();
}

void SessionLock::remove_surface(Surface* s) {
	std::erase_if(surfaces_, [s](const std::unique_ptr<Surface>& p) {
		return p.get() == s;
	});
	if(!locked_) return;

	wlr_surface* next = nullptr;
	for(auto& p : surfaces_)
		if(p->wlr->surface->mapped) next = p->wlr->surface;
	seat_->lock(next);
}

}  // namespace uwuwm
