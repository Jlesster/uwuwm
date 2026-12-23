#pragma once

#include "config/config.hpp"
#include "shell/client.hpp"

#include <functional>
#include <iostream>
#include <string>
#include <unordered_map>

namespace uwuwm {

struct Ctx {
	shell::Client* target = nullptr;
	bool from_pointer = false;
};

class Actions {
public:
	using Handler = std::function<void(const config::Action&, const Ctx&)>;

	void add(std::string name, Handler h) {
		handlers_[std::move(name)] = std::move(h);
	}

	bool run(const config::Action& a, const Ctx& ctx) const {
		auto it = handlers_.find(a.name);
		if(it == handlers_.end()) {
			std::cerr << "[WARN] unknown action: " << a.name << std::endl;
			return false;
		}
		it->second(a, ctx);
		return true;
	}

private:
	std::unordered_map<std::string, Handler> handlers_;
};

}  // namespace uwuwm
