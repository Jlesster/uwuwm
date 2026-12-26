#include "shell/x_client.hpp"
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <memory>

#include "shell/shell.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm::shell {

std::unique_ptr<Client> XClient::create(Shell* owner,
										wlr_xwayland_surface* xs,
										wlr_scene_tree* parent) {
	std::unique_ptr<XClient> c(new XClient(owner, xs));
	if(!c->init_tree(parent)) return nullptr;
	c->init_borders();

	auto* x = c.get();
	auto retitled = [x](void*) {
		if(x->owner_->hooks.retitled) x->owner_->hooks.retitled(x);
	};
	c->associate_.connect(&xs->events.associate, [x](void*) {
		x->map_.connect(&x->xs_->surface->events.map, x, &XClient::handle_map);
		x->unmap_.connect(
			&x->xs_->surface->events.unmap, x, &XClient::handle_unmap);
	});
	c->dissociate_.connect(&xs->events.dissociate, [x](void*) {
		x->map_.disconnect();
		x->unmap_.disconnect();
	});
	c->destroy_.connect(&xs->events.destroy,
						[x](void*) { x->owner_->client_destroyed(x); });
	c->moved_.connect(&xs->events.set_geometry, [x](void*) {
		if(x->unmanaged_)
			wlr_scene_node_set_position(
				&x->unmanaged_->node, x->xs_->x, x->xs_->y);
	});
	c->request_configure_.connect(
		&xs->events.request_configure, x, &XClient::handle_request_configure);
	c->request_fullscreen_.connect(&xs->events.request_fullscreen, [x](void*) {
		x->owner_->set_fullscreen(x, x->xs_->fullscreen);
	});
	c->request_activate_.connect(&xs->events.request_activate, [x](void*) {
		if(x->mapped_ && x->owner_->hooks.activate)
			x->owner_->hooks.activate(x);
	});
	c->set_title_.connect(&xs->events.set_title, retitled);
	c->set_class_.connect(&xs->events.set_class, retitled);

	return c;
}

Rect XClient::constrain(Rect r) const {
	const auto* s = xs_->size_hints;
	return s ? clamp_hints(r, *s, 2 * border_width_) : r;
}

void XClient::handle_map() {
	if(xs_->override_redirect) {
		unmanaged_ = wlr_scene_subsurface_tree_create(owner_->unmanaged_layer(),
													  xs_->surface);
		if(unmanaged_)
			wlr_scene_node_set_position(&unmanaged_->node, xs_->x, xs_->y);
		return;
	}

	content_ = wlr_scene_subsurface_tree_create(tree_, xs_->surface);
	if(!content_) return;
	mapped_ = true;
	owner_->client_mapped(this);
}

void XClient::handle_unmap() {
	if(unmanaged_) {
		wlr_scene_node_destroy(&unmanaged_->node);
		unmanaged_ = nullptr;
		return;
	}

	if(!mapped_) return;
	mapped_ = false;
	owner_->client_unmapped(this);
	wlr_scene_node_destroy(&content_->node);
	content_ = nullptr;
}

void XClient::handle_request_configure(
	wlr_xwayland_surface_configure_event* ev) {
	if(!mapped_) {
		wlr_xwayland_surface_configure(
			xs_, ev->x, ev->y, ev->width, ev->height);
	} else if(floating_ && !fullscreen_) {
		const int b = border_width_;
		set_geometry(
			{ev->x - b, ev->y - b, ev->width + 2 * b, ev->height + 2 * b},
			false);
	} else {
		refresh_configure();
	}
}

}  // namespace uwuwm::shell
