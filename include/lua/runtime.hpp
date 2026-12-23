#pragma once

#include "config/config.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct lua_State;

namespace uwuwm::shell {
class Client;
}

namespace uwuwm::lua {

struct Host {
	std::function<void(const config::Action&, shell::Client*)> run;
	std::function<shell::Client*()> focused;
	std::function<shell::Client*(uint64_t)> find;
	std::function<std::vector<shell::Client*>()> clients;
	std::function<size_t()> workspace;
};

std::string config_path();

class Runtime {
public:
	static std::unique_ptr<Runtime> load(const std::string& path,
										 std::string& error);
	~Runtime();
	Runtime(const Runtime&) = delete;
	Runtime& operator=(const Runtime&) = delete;

	bool loading() const { return loading_; }

	void set_host(Host h) { host_ = std::move(h); }
	const Host& host() const { return host_; }

	void call(int ref, std::optional<shell::Client*> under);
	shell::Client* target() const { return under_ ? *under_ : host_.focused(); }

	config::Config config = config::Config::defaults();

	bool own_binds = false;

private:
	Runtime() = default;
	bool run(const std::string& path, std::string& error);

	lua_State* L_ = nullptr;
	Host host_;

	std::optional<shell::Client*> under_;

	bool loading_ = true;
};

}  // namespace uwuwm::lua
