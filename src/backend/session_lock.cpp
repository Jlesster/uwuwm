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
	new_lock_.connect(&mgr->events.new_lock, handle_new_lock);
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

void SessionLock::handle_new_lock(wl_listener* listener, void* data) {
	SessionLock* self = wl_container_of(listener, self, new_lock_);
	auto* lock = static_cast<wlr_session_lock_v1*>(data);
	if(self->lock_) {
		wlr_session_lock_v1_destroy(lock);
		return;
	}

	self->lock_ = lock;
	self->locked_ = true;
	self->new_surface_.connect(&lock->events.new_surface, handle_new_surface);
	self->unlock_.connect(&lock->events.unlock, handle_unlock);
	self->destroy_.connect(&lock->events.destroy, handle_lock_destroy);

	wlr_scene_node_set_enabled(&self->tree_->node, true);
	self->arrange();
	self->seat_->lock(nullptr);
	wlr_session_lock_v1_send_locked(lock);
}

void SessionLock::handle_new_surface(wl_listener* listener, void* data) {
	SessionLock* self = wl_container_of(listener, self, new_surface_);
	auto s = std::make_unique<Surface>();
	s->owner = self;
	s->wlr = static_cast<wlr_session_lock_surface_v1*>(data);
	s->tree = wlr_scene_subsurface_tree_create(self->tree_, s->wlr->surface);
	if(!s->tree) return;
	s->map.connect(&s->wlr->surface->events.map, handle_map);
	s->destroy.connect(&s->wlr->events.destroy, handle_surface_destroy);
	self->surfaces_.push_back(std::move(s));
	self->arrange();
}

void SessionLock::handle_map(wl_listener* listener, void*) {
	Surface* s = wl_container_of(listener, s, map);
	s->owner->seat_->lock(s->wlr->surface);
}

void SessionLock::handle_surface_destroy(wl_listener* listener, void*) {
	Surface* s = wl_container_of(listener, s, destroy);
	SessionLock* self = s->owner;
	std::erase_if(self->surfaces_, [s](const std::unique_ptr<Surface>& p) {
		return p.get() == s;
	});
	if(!self->locked_) return;

	wlr_surface* next = nullptr;
	for(auto& p : self->surfaces_)
		if(p->wlr->surface->mapped) next = p->wlr->surface;
	self->seat_->lock(next);
}

void SessionLock::handle_unlock(wl_listener* listener, void*) {
	SessionLock* self = wl_container_of(listener, self, unlock_);
	self->locked_ = false;
	wlr_scene_node_set_enabled(&self->tree_->node, false);
	self->seat_->unlock();
}

void SessionLock::handle_lock_destroy(wl_listener* listener, void*) {
	SessionLock* self = wl_container_of(listener, self, destroy_);
	self->new_surface_.disconnect();
	self->unlock_.disconnect();
	self->destroy_.disconnect();
	self->lock_ = nullptr;
}

}  // namespace uwuwm
