#pragma once

#include "config/config.hpp"

#include <array>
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

struct ClientInfo {
	uint64_t id = 0;
	std::string app_id, title, scratchpad;
	std::string initial_app_id, initial_title;
	size_t workspace = 0;
	bool floating = false, fullscreen = false;
	bool focused = false, maximized = false;
};

ClientInfo snapshot(const shell::Client& c, bool focused);

struct Event {
	enum class Type {
		Startup,
		Reload,
		WindowOpen,
		WindowClose,
		WindowFocus,
		Workspace,
		Count
	};
	Type type;
	std::optional<ClientInfo> window{};
	size_t workspace = 0, previous = 0;
	std::string monitor{};
};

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

	void call(int ref, std::optional<shell::Client*> under, bool follow);
	bool follow() const { return follow_; }
	shell::Client* target() const { return under_ ? *under_ : host_.focused(); }

	void emit(const Event& ev);
	void on(Event::Type t, int ref) { handlers_[size_t(t)].push_back(ref); }
	bool wants(Event::Type t) const { return !handlers_[size_t(t)].empty(); }

	config::Config config = config::Config::defaults();

	bool own_binds = false;

private:
	Runtime() = default;
	bool run(const std::string& path, std::string& error);
	void pcall(int nargs, const char* what);

	lua_State* L_ = nullptr;
	Host host_;

	std::optional<shell::Client*> under_;
	std::array<std::vector<int>, size_t(Event::Type::Count)> handlers_;

	bool loading_ = true;
	bool follow_ = false;
};

}  // namespace uwuwm::lua
