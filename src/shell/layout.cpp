#include "shell/layout.hpp"

#include "shell/client.hpp"
#include "shell/workspace.hpp"
#include "wayland/wayland_headers.hpp"

#include <algorithm>
#include <memory>

namespace uwuwm::shell {

namespace {

void column(std::vector<Client*>& cs,
			size_t first,
			size_t count,
			int x,
			int w,
			int y,
			int h,
			int gap) {
	if(count == 0) return;
	const int n = static_cast<int>(count);
	const int each = (h - gap * (n - 1)) / n;
	int cy = y;
	for(size_t i = 0; i < count; ++i) {
		const int ch = (i == count - 1) ? (y + h - cy) : each;
		cs[first + i]->set_geometry({x, cy, w, std::max(1, ch)});
		cy += ch + gap;
	}
}

void row(std::vector<Client*>& cs,
		 size_t first,
		 size_t count,
		 int x,
		 int w,
		 int y,
		 int h,
		 int gap) {
	if(count == 0) return;
	const int n = static_cast<int>(count);
	const int each = (w - gap * (n - 1)) / n;
	int cx = x;
	for(size_t i = 0; i < count; ++i) {
		const int cw = (i == count - 1) ? (x + w - cx) : each;
		cs[first + i]->set_geometry({cx, y, std::max(1, cw), h});
		cx += cw + gap;
	}
}

}  // namespace

void MasterStack::adjust_ratio(Workspace& ws, Client* c, float delta) {
	const auto it = std::find(ws.clients.begin(), ws.clients.end(), c);
	if(it == ws.clients.end()) return;
	if(it - ws.clients.begin() >= std::max(1, n_master)) delta = -delta;
	ratio = std::clamp(ratio + delta, 0.1f, 0.9f);
}

void MasterStack::arrange(Workspace& ws, const Rect& area) {
	const size_t n = ws.clients.size();
	if(n == 0) return;

	const Rect r{area.x + outer_gap,
				 area.y + outer_gap,
				 std::max(1, area.w - 2 * outer_gap),
				 std::max(1, area.h - 2 * outer_gap)};

	const size_t nm =
		std::clamp<size_t>(static_cast<size_t>(std::max(1, n_master)), 1, n);
	const size_t ns = n - nm;

	if(stack_below) {
		if(ns == 0) {
			row(ws.clients, 0, nm, r.x, r.w, r.y, r.h, gap);
			return;
		}
		const int mh = static_cast<int>(r.h * ratio) - gap / 2;
		const int sy = r.y + mh + gap;
		row(ws.clients, 0, nm, r.x, r.w, r.y, mh, gap);
		row(ws.clients, nm, ns, r.x, r.w, sy, r.y + r.h - sy, gap);
		return;
	}

	if(ns == 0) {
		column(ws.clients, 0, nm, r.x, r.w, r.y, r.h, gap);
		return;
	}

	const int mw = static_cast<int>(r.w * ratio) - gap / 2;
	const int sx = r.x + mw + gap;
	column(ws.clients, 0, nm, r.x, mw, r.y, r.h, gap);
	column(ws.clients, nm, ns, sx, r.x + r.w - sx, r.y, r.h, gap);
}

void DwindleLayout::arrange(Workspace& ws, const Rect& area) {
	ws.clients.clear();
	if(!root_) return;

	const int inset = std::max(0, outer_gap - gap / 2);
	root_->box = {area.x + inset,
				  area.y + inset,
				  std::max(1, area.w - 2 * inset),
				  std::max(1, area.h - 2 * inset)};
	place(root_.get(), ws.clients);
}

void DwindleLayout::place(Node* n, std::vector<Client*>& order) {
	if(n->client) {
		const int g = gap / 2;
		n->client->set_geometry({n->box.x + g,
								 n->box.y + g,
								 std::max(1, n->box.w - 2 * g),
								 std::max(1, n->box.h - 2 * g)});
		order.push_back(n->client);
		return;
	}

	const Rect& b = n->box;
	const bool horiz = (n->locked || preserve_split) ? n->horiz : b.w > b.h;
	n->horiz = horiz;
	if(horiz) {
		const int aw = static_cast<int>(b.w * n->ratio);
		n->a->box = {b.x, b.y, aw, b.h};
		n->b->box = {b.x + aw, b.y, b.w - aw, b.h};
	} else {
		const int ah = static_cast<int>(b.h * n->ratio);
		n->a->box = {b.x, b.y, b.w, ah};
		n->b->box = {b.x, b.y + ah, b.w, b.h - ah};
	}
	place(n->a.get(), order);
	place(n->b.get(), order);
}

void DwindleLayout::toggle_split(Client* c) {
	const auto it = leaves_.find(c);
	if(it == leaves_.end() || !it->second->parent) return;
	Node* p = it->second->parent;
	p->horiz = !p->horiz;
	p->locked = true;
}

void DwindleLayout::adjust_ratio(Workspace&, Client* c, float delta) {
	const auto it = leaves_.find(c);
	if(it == leaves_.end() || !it->second->parent) return;
	Node* p = it->second->parent;
	if(p->b.get() == it->second) delta = -delta;
	p->ratio = std::clamp(p->ratio + delta, 0.1f, 0.9f);
}

DwindleLayout::Node* DwindleLayout::last_leaf(Node* n) {
	while(!n->client) n = n->b.get();
	return n;
}

void DwindleLayout::client_added(Workspace&, Client* c, Client* focus) {
	const auto hint = std::exchange(cursor_hint_, std::nullopt);

	if(leaves_.contains(c)) return;

	auto leaf = std::make_unique<Node>();
	leaf->client = c;
	Node* leaf_raw = leaf.get();

	if(!root_) {
		root_ = std::move(leaf);
		leaves_[c] = leaf_raw;
		return;
	}

	Node* target = nullptr;
	if(focus) {
		auto it = leaves_.find(focus);
		if(it != leaves_.end()) target = it->second;
	}
	if(!target) target = last_leaf(root_.get());

	Node* parent = target->parent;
	std::unique_ptr<Node>& slot =
		!parent ? root_ : (parent->a.get() == target ? parent->a : parent->b);

	auto split = std::make_unique<Node>();
	split->parent = parent;
	split->box = target->box;
	split->horiz = target->box.w > target->box.h;

	bool new_first = false;
	if(hint) {
		const Rect& b = target->box;
		new_first = split->horiz ? hint->first < b.x + b.w / 2.0
								 : hint->second < b.y + b.h / 2.0;
	}

	std::unique_ptr<Node> old = std::move(slot);
	old->parent = split.get();
	leaf->parent = split.get();
	if(new_first) {
		split->a = std::move(leaf);
		split->b = std::move(old);
	} else {
		split->a = std::move(old);
		split->b = std::move(leaf);
	}
	slot = std::move(split);

	leaves_[c] = leaf_raw;
}

void DwindleLayout::client_removed(Workspace&, Client* c) {
	auto it = leaves_.find(c);
	if(it == leaves_.end()) return;
	Node* leaf = it->second;
	leaves_.erase(it);

	Node* p = leaf->parent;
	if(!p) {
		root_.reset();
		return;
	}

	Node* g = p->parent;
	std::unique_ptr<Node> sib = std::move(p->a.get() == leaf ? p->b : p->a);
	sib->parent = g;
	if(!g) root_ = std::move(sib);
	else if(g->a.get() == p) g->a = std::move(sib);
	else g->b = std::move(sib);
}

}  // namespace uwuwm::shell
