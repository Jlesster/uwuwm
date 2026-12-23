#include "lua/runtime.hpp"

#include "config/config.hpp"
#include "core/spawn.hpp"
#include "shell/client.hpp"

#include <cctype>
#include <lua.hpp>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <type_traits>

namespace uwuwm::lua {
namespace {

using config::Config;
using config::OutputRule;

constexpr int kBudget = 10'000'000;

Runtime* self(lua_State* L) {
	return static_cast<Runtime*>(lua_touserdata(L, lua_upvalueindex(1)));
}

bool parse_color(const char* s, float (&out)[4]) {
	const size_t len = std::strlen(s);
	if(s[0] != '#' || (len != 7 && len != 9)) return false;
	if(std::strspn(s + 1, "0123456789abcdefABCDEF") != len - 1) return false;
	unsigned r, g, b, a = 255;
	std::sscanf(s + 1, "%2x%2x%2x%2x", &r, &g, &b, &a);
	const float af = a / 255.0f;
	out[0] = r / 255.0f * af;
	out[1] = g / 255.0f * af;
	out[2] = b / 255.0f * af;
	out[3] = af;
	return true;
}

template <auto M, int Min = 0, int Max = 10000>
const char* set(lua_State* L, Config& c) {
	auto& f = c.*M;
	using T = std::remove_reference_t<decltype(f)>;

	if constexpr(std::is_same_v<T, bool>) {
		if(!lua_isboolean(L, 3)) return "a boolean";
		f = lua_toboolean(L, 3);
	} else if constexpr(std::is_integral_v<T>) {
		int ok = 0;
		const lua_Integer v = lua_tointegerx(L, 3, &ok);
		if(!ok || v < Min || v > Max) return "an integer in range";
		f = static_cast<T>(v);
	} else if constexpr(std::is_floating_point_v<T>) {
		int ok = 0;
		const lua_Number v = lua_tonumberx(L, 3, &ok);
		if(!ok || v < Min || v > Max) return "a number in range";
		f = static_cast<T>(v);
	} else if constexpr(std::is_same_v<T, std::string>) {
		if(lua_type(L, 3) != LUA_TSTRING) return "a string";
		f = lua_tostring(L, 3);
	} else {
		static_assert(std::is_array_v<T>);
		if(lua_type(L, 3) != LUA_TSTRING || !parse_color(lua_tostring(L, 3), f))
			return "\"#rrggbb\" or \"#rrggbbaa\"";
	}
	return nullptr;
}

const char* set_layout(lua_State* L, Config& c) {
	const char* s = lua_type(L, 3) == LUA_TSTRING ? lua_tostring(L, 3) : "";
	if(std::strcmp(s, "dwindle") && std::strcmp(s, "master-stack"))
		return "\"dwindle\" or \"master-stack\"";
	c.default_layout = s;
	return nullptr;
}

template <auto M> void get(lua_State* L, const Config& c) {
	const auto& f = c.*M;
	using T = std::remove_cvref_t<decltype(f)>;

	if constexpr(std::is_same_v<T, bool>) lua_pushboolean(L, f);
	else if constexpr(std::is_integral_v<T>) lua_pushinteger(L, f);
	else if constexpr(std::is_floating_point_v<T>) lua_pushnumber(L, f);
	else if constexpr(std::is_same_v<T, std::string>)
		lua_pushstring(L, f.c_str());
	else {
		const float a = f[3] > 0 ? f[3] : 1;
		char buf[10];
		std::snprintf(buf,
					  sizeof buf,
					  "#%02x%02x%02x%02x",
					  static_cast<int>(f[0] / a * 255 + 0.5f),
					  static_cast<int>(f[1] / a * 255 + 0.5f),
					  static_cast<int>(f[2] / a * 255 + 0.5f),
					  static_cast<int>(f[3] * 255 + 0.5f));
		lua_pushstring(L, buf);
	}
}

struct Option {
	const char* ns;
	const char* name;
	const char* (*set)(lua_State*, Config&);
	void (*get)(lua_State*, const Config&);
};

#define OPT(ns, name, field, ...)                                              \
	{ns,                                                                       \
	 name,                                                                     \
	 set<&Config::field __VA_OPT__(, ) __VA_ARGS__>,                           \
	 get<&Config::field>}

const Option kOptions[] = {
	OPT("window", "border_width", border_width, 0, 100),
	OPT("window", "border_focused", border_focused),
	OPT("window", "border_unfocused", border_unfocused),

	{"layout", "default", set_layout, get<&Config::default_layout>},
	OPT("layout", "gap", gap, 0, 500),
	OPT("layout", "outer_gap", outer_gap, 0, 500),

	OPT("workspace", "count", workspaces, 1, 32),

	OPT("input", "kb_layout", kb_layout),
	OPT("input", "kb_variant", kb_variant),
	OPT("input", "kb_options", kb_options),
	OPT("input", "repeat_rate", repeat_rate, 0, 200),
	OPT("input", "repeat_delay", repeat_delay, 0, 5000),
	OPT("input", "soft_cursor_focus", soft_cursor_focus),
	OPT("input", "tap_to_click", tap_to_click),
	OPT("input", "natural_scroll", natural_scroll),
	OPT("input", "disable_while_typing", disable_while_typing),
	OPT("input", "accel_speed", accel_speed, -1, 1),
	OPT("input", "flat_accel", flat_accel),
};

#undef OPT

const Option* find_option(const char* ns, const char* name) {
	for(const Option& o : kOptions)
		if(!std::strcmp(o.ns, ns) && !std::strcmp(o.name, name)) return &o;
	return nullptr;
}

int option_index(lua_State* L) {
	const char* ns = lua_tostring(L, lua_upvalueindex(2));
	const char* key = luaL_checkstring(L, 2);
	const Option* o = find_option(ns, key);
	if(!o) return luaL_error(L, "unknown option uwu.%s.%s", ns, key);
	o->get(L, self(L)->config);
	return 1;
}

int option_newindex(lua_State* L) {
	const char* ns = lua_tostring(L, lua_upvalueindex(2));
	const char* key = luaL_checkstring(L, 2);
	const Option* o = find_option(ns, key);
	if(!o) return luaL_error(L, "unknown option uwu.%s.%s", ns, key);
	if(const char* want = o->set(L, self(L)->config))
		return luaL_error(L, "uwu.%s.%s expects %s", ns, key, want);
	return 0;
}

const char* parse_monitor(lua_State* L, OutputRule& r) {
	lua_pushnil(L);
	while(lua_next(L, 3)) {
		if(lua_type(L, -2) != LUA_TSTRING) return "keys must be strings";
		const char* k = lua_tostring(L, -2);

		if(!std::strcmp(k, "enabled")) {
			if(!lua_isboolean(L, -1)) return "enabled: expected boolean";
			r.enabled = lua_toboolean(L, -1);
		} else if(!std::strcmp(k, "adaptive_sync")) {
			if(!lua_isboolean(L, -1)) return "adaptive_sync: expected boolean";
			r.adaptive_sync = lua_toboolean(L, -1);
		} else if(!std::strcmp(k, "scale")) {
			const lua_Number v = lua_tonumber(L, -1);
			if(v < 0.5 || v > 4) return "scale: expected 0.5 to 4";
			r.scale = static_cast<float>(v);
		} else if(!std::strcmp(k, "transform")) {
			int ok = 0;
			const lua_Integer v = lua_tointegerx(L, -1, &ok);
			if(!ok || v < 0 || v > 270 || v % 90)
				return "transform: expected 0, 90, 180 or 270";
			r.transform = static_cast<wl_output_transform>(v / 90);
		} else if(!std::strcmp(k, "mode")) {
			const char* s = lua_tostring(L, -1);
			OutputRule::Mode m;
			int end = 0;
			if(!s || std::sscanf(s, "%dx%d%n", &m.width, &m.height, &end) != 2)
				return "mode: expected \"1920x1080@144\"";
			if(s[end] == '@') {
				int n = 0;
				if(std::sscanf(s + end, "@%d%n", &m.refresh, &n) != 1)
					return "mode: bad refresh rate";
				end += n;
			}
			if(s[end] || m.width <= 0 || m.height <= 0 || m.refresh < 0)
				return "mode: expected \"1920x1080@144\"";
			r.mode = m;
		} else if(!std::strcmp(k, "position")) {
			if(!lua_istable(L, -1)) return "position: expected {x=, y=}";
			int okx = 0, oky = 0;
			lua_getfield(L, -1, "x");
			const int x = static_cast<int>(lua_tointegerx(L, -1, &okx));
			lua_getfield(L, -2, "y");
			const int y = static_cast<int>(lua_tointegerx(L, -1, &oky));
			lua_pop(L, 2);
			if(!okx || !oky) return "position: expected {x=, y=}";
			r.position = OutputRule::Position{x, y};
		} else {
			return "unknown key (enabled, adaptive_sync, mode, scale, "
				   "transform, position)";
		}
		lua_pop(L, 1);
	}
	return nullptr;
}

int monitors_newindex(lua_State* L) {
	const char* name = luaL_checkstring(L, 2);
	if(!lua_isnil(L, 3)) luaL_checktype(L, 3, LUA_TTABLE);

	const char* err = nullptr;
	{
		auto& outputs = self(L)->config.outputs;
		OutputRule rule;
		rule.name = name;
		if(!lua_isnil(L, 3)) err = parse_monitor(L, rule);
		if(!err) {
			std::erase_if(outputs, [&](const OutputRule& o) {
				return o.name == rule.name;
			});
			if(!lua_isnil(L, 3)) outputs.push_back(std::move(rule));
		}
	}
	if(err) return luaL_error(L, "uwu.monitors[\"%s\"]: %s", name, err);
	return 0;
}

int l_autostart(lua_State* L) {
	const char* cmd = luaL_checkstring(L, 1);
	self(L)->config.autostart.emplace_back(cmd);
	return 0;
}

int l_spawn(lua_State* L) {
	const char* cmd = luaL_checkstring(L, 1);
	if(self(L)->loading())
		return luaL_error(L, "use uwu.autostart at the top level");
	uwuwm::spawn(cmd);
	return 0;
}

struct Combo {
	uint32_t mods = 0;
	uint32_t code = 0;
	bool mouse = false;
};

bool parse_combo(std::string_view s, Combo& out) {
	while(true) {
		const size_t plus = s.find('+');
		std::string tok(s.substr(0, plus));
		if(plus == std::string_view::npos) {
			out.mouse = tok.starts_with("mouse:");
			if(!out.mouse)
				out.code = xkb_keysym_from_name(tok.c_str(),
												XKB_KEYSYM_CASE_INSENSITIVE);
			else if(tok == "mouse:left") out.code = BTN_LEFT;
			else if(tok == "mouse:right") out.code = BTN_RIGHT;
			else if(tok == "mouse:middle") out.code = BTN_MIDDLE;
			return out.code != 0;
		}
		for(char& ch : tok) ch = std::tolower(static_cast<unsigned char>(ch));
		if(tok == "shift") out.mods |= config::kShift;
		else if(tok == "ctrl") out.mods |= config::kCtrl;
		else if(tok == "alt") out.mods |= config::kAlt;
		else if(tok == "super") out.mods |= config::kSuper;
		else return false;
		s.remove_prefix(plus + 1);
	}
}

int l_bind(lua_State* L) {
	Runtime* rt = self(L);
	const char* str = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TFUNCTION);
	if(!rt->loading())
		return luaL_error(L, "uwu.bind only works while the config loads");

	Combo k;
	if(!parse_combo(str, k))
		return luaL_error(L, "uwu.bind: bad key combo \"%s\"", str);

	if(!rt->own_binds) {
		rt->config.binds.clear();
		rt->own_binds = true;
	}

	lua_settop(L, 2);
	const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
	if(k.mouse) rt->config.binds.bind_mouse(k.mods, k.code, {"lua", "", ref});
	else rt->config.binds.bind(k.mods, k.code, {"lua", "", ref});
	return 0;
}

Runtime* live(lua_State* L) {
	Runtime* rt = self(L);
	if(rt->loading())
		luaL_error(L,
				   "not available at the top level, use it inside a function");
	return rt;
}

shell::Client* client_arg(lua_State* L, int idx) {
	Runtime* rt = live(L);
	if(lua_isnoneornil(L, idx)) return rt->target();
	return rt->host().find(static_cast<uint64_t>(luaL_checkinteger(L, idx)));
}

const char* action_name(lua_State* L) {
	return lua_tostring(L, lua_upvalueindex(2));
}

int l_action(lua_State* L) {
	live(L)->host().run({action_name(L), "", 0}, nullptr);
	return 0;
}

int l_client_action(lua_State* L) {
	if(shell::Client* c = client_arg(L, 1))
		self(L)->host().run({action_name(L), "", 0}, c);
	return 0;
}

int l_client_toggle(lua_State* L) {
	shell::Client* c = client_arg(L, 1);
	const char* state = "";
	if(!lua_isnoneornil(L, 2)) {
		luaL_checktype(L, 2, LUA_TBOOLEAN);
		state = lua_toboolean(L, 2) ? "on" : "off";
	}
	if(c) self(L)->host().run({action_name(L), state, 0}, c);
	return 0;
}

void push_client(lua_State* L, const Runtime& rt, shell::Client* c) {
	lua_createtable(L, 0, 7);
	lua_pushinteger(L, static_cast<lua_Integer>(c->id()));
	lua_setfield(L, -2, "id");
	lua_pushstring(L, c->app_id());
	lua_setfield(L, -2, "app_id");
	lua_pushstring(L, c->title());
	lua_setfield(L, -2, "title");
	lua_pushinteger(L, static_cast<lua_Integer>(c->workspace() + 1));
	lua_setfield(L, -2, "workspace");
	lua_pushboolean(L, c->floating());
	lua_setfield(L, -2, "floating");
	lua_pushboolean(L, c->fullscreen());
	lua_setfield(L, -2, "fullscreen");
	lua_pushboolean(L, c == rt.host().focused());
	lua_setfield(L, -2, "focused");
}

int l_client_focused(lua_State* L) {
	Runtime* rt = live(L);
	if(shell::Client* c = rt->host().focused()) push_client(L, *rt, c);
	else lua_pushnil(L);
	return 1;
}

int l_client_list(lua_State* L) {
	Runtime* rt = live(L);
	lua_newtable(L);
	lua_Integer i = 0;
	for(shell::Client* c : rt->host().clients()) {
		push_client(L, *rt, c);
		lua_rawseti(L, -2, ++i);
	}
	return 1;
}

lua_Integer workspace_arg(lua_State* L) {
	const lua_Integer n = luaL_checkinteger(L, 1);
	const auto count = static_cast<lua_Integer>(live(L)->config.workspaces);
	luaL_argcheck(L, n >= 1 && n <= count, 1, "no such workspace");
	return n - 1;
}

int l_workspace_focus(lua_State* L) {
	const int n = static_cast<int>(workspace_arg(L));
	self(L)->host().run({"workspace", "", n}, nullptr);
	return 0;
}

// move(workspace, [id])
int l_workspace_move(lua_State* L) {
	const int n = static_cast<int>(workspace_arg(L));
	if(shell::Client* c = client_arg(L, 2))
		self(L)->host().run({"move_to_workspace", "", n}, c);
	return 0;
}

int l_workspace_current(lua_State* L) {
	const size_t n = live(L)->host().workspace();
	lua_pushinteger(L, static_cast<lua_Integer>(n + 1));
	return 1;
}

// rawset, because the option namespaces have a __newindex
void add_action(lua_State* L,
				Runtime* rt,
				const char* name,
				lua_CFunction fn,
				const char* action = "") {
	lua_pushstring(L, name);
	lua_pushlightuserdata(L, rt);
	lua_pushstring(L, action);
	lua_pushcclosure(L, fn, 2);
	lua_rawset(L, -3);
}

void add_actions(lua_State* L, Runtime* rt) {
	lua_newtable(L);
	add_action(L, rt, "close", l_client_action, "close");
	add_action(L, rt, "focus", l_client_action, "focus");
	add_action(L, rt, "drag", l_client_action, "move_window");
	add_action(L, rt, "resize", l_client_action, "resize_window");
	add_action(L, rt, "float", l_client_toggle, "toggle_float");
	add_action(L, rt, "fullscreen", l_client_toggle, "fullscreen");
	add_action(L, rt, "next", l_action, "focus_next");
	add_action(L, rt, "prev", l_action, "focus_prev");
	add_action(L, rt, "focused", l_client_focused);
	add_action(L, rt, "list", l_client_list);
	lua_setfield(L, -2, "client");

	lua_getfield(L, -1, "workspace");
	add_action(L, rt, "focus", l_workspace_focus);
	add_action(L, rt, "move", l_workspace_move);
	add_action(L, rt, "current", l_workspace_current);
	lua_pop(L, 1);

	lua_getfield(L, -1, "layout");
	add_action(L, rt, "toggle", l_action, "toggle_layout");
	lua_pop(L, 1);

	add_action(L, rt, "quit", l_action, "quit");
}

void add_namespace(lua_State* L,
				   Runtime* rt,
				   const char* ns,
				   lua_CFunction index,
				   lua_CFunction newindex) {
	lua_newtable(L);  // proxy, holds no options itself
	lua_newtable(L);  // metatable
	if(index) {
		lua_pushlightuserdata(L, rt);
		lua_pushstring(L, ns);
		lua_pushcclosure(L, index, 2);
		lua_setfield(L, -2, "__index");
	}
	lua_pushlightuserdata(L, rt);
	lua_pushstring(L, ns);
	lua_pushcclosure(L, newindex, 2);
	lua_setfield(L, -2, "__newindex");
	lua_setmetatable(L, -2);
	lua_setfield(L, -2, ns);
}

void add_function(lua_State* L,
				  Runtime* rt,
				  const char* name,
				  lua_CFunction fn) {
	lua_pushlightuserdata(L, rt);
	lua_pushcclosure(L, fn, 1);
	lua_setfield(L, -2, name);
}

void budget_hook(lua_State* L, lua_Debug*) {
	luaL_error(L, "config ran too long (infinite loop?)");
}

int traceback(lua_State* L) {
	luaL_traceback(L, L, luaL_tolstring(L, 1, nullptr), 1);
	return 1;
}

}  // namespace

std::string config_path() {
	if(const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x)
		return std::string(x) + "/uwuwm/config.lua";
	const char* home = std::getenv("HOME");
	return std::string(home ? home : "") + "/.config/uwuwm/config.lua";
}

std::unique_ptr<Runtime> Runtime::load(const std::string& path,
									   std::string& error) {
	std::error_code ec;
	if(!std::filesystem::exists(path, ec)) {
		std::cerr << "[INFO] no config at " << path << std::endl;
		return nullptr;
	}
	std::unique_ptr<Runtime> rt(new Runtime());
	if(!rt->run(path, error)) return nullptr;
	return rt;
}

Runtime::~Runtime() {
	if(L_) lua_close(L_);
}

bool Runtime::run(const std::string& path, std::string& error) {
	L_ = luaL_newstate();
	if(!L_) {
		error = "out of memory";
		return false;
	}
	luaL_openlibs(L_);

	// os.exit would take the whole session with it
	lua_getglobal(L_, "os");
	lua_pushnil(L_);
	lua_setfield(L_, -2, "exit");
	lua_pop(L_, 1);

	// require() relative to the config directory
	const std::string dir = std::filesystem::path(path).parent_path().string();
	lua_getglobal(L_, "package");
	lua_getfield(L_, -1, "path");
	const std::string search =
		dir + "/?.lua;" + dir + "/?/init.lua;" + lua_tostring(L_, -1);
	lua_pop(L_, 1);
	lua_pushstring(L_, search.c_str());
	lua_setfield(L_, -2, "path");
	lua_pop(L_, 1);

	// a config file owns these, don't stack on the C++ defaults
	config.autostart.clear();
	config.outputs.clear();

	lua_newtable(L_);  // uwu
	for(const char* ns : {"window", "layout", "workspace", "input"})
		add_namespace(L_, this, ns, option_index, option_newindex);
	add_namespace(L_, this, "monitors", nullptr, monitors_newindex);
	add_function(L_, this, "autostart", l_autostart);
	add_function(L_, this, "spawn", l_spawn);
	add_function(L_, this, "bind", l_bind);
	add_actions(L_, this);
	lua_setglobal(L_, "uwu");

	lua_pushcfunction(L_, traceback);
	int status = luaL_loadfile(L_, path.c_str());
	if(status == LUA_OK) {
		lua_sethook(L_, budget_hook, LUA_MASKCOUNT, kBudget);
		status = lua_pcall(L_, 0, 0, -2);
		lua_sethook(L_, nullptr, 0, 0);
	}
	if(status != LUA_OK) {
		std::cerr << "[ERROR] config: " << lua_tostring(L_, -1) << std::endl;
		error = lua_tostring(L_, -1);
		error = error.substr(0, error.find("\nstack traceback"));
		lua_pop(L_, 2);
		return false;
	}
	lua_pop(L_, 1);
	loading_ = false;
	return true;
}

void Runtime::call(int ref, std::optional<shell::Client*> under) {
	under_ = under;
	lua_pushcfunction(L_, traceback);
	lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
	lua_sethook(L_, budget_hook, LUA_MASKCOUNT, kBudget);
	if(lua_pcall(L_, 0, 0, -2) != LUA_OK) {
		std::cerr << "[ERROR] bind: " << lua_tostring(L_, -1) << std::endl;
		lua_pop(L_, 1);
	}
	lua_sethook(L_, nullptr, 0, 0);
	lua_pop(L_, 1);
	under_.reset();
}

}  // namespace uwuwm::lua
