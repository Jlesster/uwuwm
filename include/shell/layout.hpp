#pragma once

#include "shell/rect.hpp"

#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace uwuwm::shell {

struct Workspace;
class Client;

class Layout {
public:
	virtual ~Layout() = default;
	virtual void arrange(Workspace& ws, const Rect& area) = 0;
	virtual std::string_view name() const = 0;
	virtual void client_added(Workspace&, Client*, Client*) {};
	virtual void client_removed(Workspace&, Client*) {};
	virtual void hint_cursor(double, double) {}
	virtual void set_gaps(int, int) {}
	virtual void toggle_split(Client*) {}
	virtual void adjust_ratio(Workspace&, Client*, float) {}
};

class MasterStack final : public Layout {
public:
	void arrange(Workspace& ws, const Rect& area) override;
	std::string_view name() const override { return "master-stack"; }

	void toggle_split(Client*) override { stack_below = !stack_below; }
	void adjust_ratio(Workspace& ws, Client* c, float delta) override;

	void set_gaps(int g, int og) override {
		gap = g;
		outer_gap = og;
	}

	bool stack_below = false;
	int n_master = 1;
	float ratio = 0.5f;
	int gap = 8;
	int outer_gap = 8;
};

class DwindleLayout final : public Layout {
public:
	void arrange(Workspace& ws, const Rect& area) override;
	void client_added(Workspace& ws, Client* c, Client* focus) override;
	void client_removed(Workspace& ws, Client* c) override;
	void hint_cursor(double x, double y) override { cursor_hint_ = {x, y}; }
	std::string_view name() const override { return "dwindle"; }

	void toggle_split(Client* c) override;
	void adjust_ratio(Workspace&, Client* c, float delta) override;

	void set_gaps(int g, int og) override {
		gap = g;
		outer_gap = og;
	}

	int gap = 8;
	int outer_gap = 8;
	bool preserve_split = false;

private:
	struct Node {
		Node* parent = nullptr;
		std::unique_ptr<Node> a, b;
		Client* client = nullptr;
		bool horiz = true;
		bool locked = false;
		float ratio = 0.5f;
		Rect box;
	};

	void place(Node* n, std::vector<Client*>& order);
	static Node* last_leaf(Node* n);

	std::unique_ptr<Node> root_;
	std::unordered_map<Client*, Node*> leaves_;
	std::optional<std::pair<double, double>> cursor_hint_;
};

}  // namespace uwuwm::shell
