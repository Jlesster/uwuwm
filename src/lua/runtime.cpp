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

void require_loading(lua_State* L, const char* fn) {
	if(!self(L)->loading())
		luaL_error(L, "uwu.%s only works while the config loads", fn);
}

const char* opt_string(lua_State* L, int idx) {
	return lua_type(L, idx) == LUA_TSTRING ? lua_tostring(L, idx) : nullptr;
}

std::optional<lua_Integer>
opt_int(lua_State* L, int idx, lua_Integer lo, lua_Integer hi) {
	int ok = 0;
	const lua_Integer v = lua_tointegerx(L, idx, &ok);
	if(!ok || v < lo || v > hi) return std::nullopt;
	return v;
}

// calls f(key) for each entry of the table at t, with the value at -1
template <class F> const char* each_field(lua_State* L, int t, F&& f) {
	t = lua_absindex(L, t);
	lua_pushnil(L);
	while(lua_next(L, t)) {
		if(lua_type(L, -2) != LUA_TSTRING) return "keys must be strings";
		if(const char* err = f(std::string_view(lua_tostring(L, -2))))
			return err;
		lua_pop(L, 1);
	}
	return nullptr;
}

template <class S> struct Field {
	const char* key;
	const char* (*set)(lua_State*, S&);
};

template <class S, size_t N>
const char*
parse_table(lua_State* L, int t, S& out, const Field<S> (&fields)[N]) {
	return each_field(L, t, [&](std::string_view k) -> const char* {
		for(const auto& f : fields) {
			if(k != f.key) continue;
			const char* want = f.set(L, out);
			return want ? lua_pushfstring(L, "%s: expected %s", f.key, want)
			            : nullptr;
		}
		return lua_pushfstring(L, "unknown key \"%s\"", k.data());
	});
}

bool read_pair(lua_State* L,
               const char* a,
               const char* b,
               std::optional<config::Pair>& out) {
	if(!lua_istable(L, -1)) return false;
	int oka = 0, okb = 0;
	lua_getfield(L, -1, a);
	const int x = static_cast<int>(lua_tointegerx(L, -1, &oka));
	lua_getfield(L, -2, b);
	const int y = static_cast<int>(lua_tointegerx(L, -1, &okb));
	lua_pop(L, 2);
	if(oka && okb) out = config::Pair{x, y};
	return oka && okb;
}

template <class T>
const char* read_bool(lua_State* L, T& out, const char* err) {
	if(!lua_isboolean(L, -1)) return err;
	out = lua_toboolean(L, -1) != 0;
	return nullptr;
}

template <class T> void field(lua_State* L, const char* key, const T& v) {
	if constexpr(std::is_same_v<T, bool>)
		lua_pushboolean(L, v);
	else if constexpr(std::is_integral_v<T>)
		lua_pushinteger(L, static_cast<lua_Integer>(v));
	else
		lua_pushstring(L, v.c_str());
	lua_setfield(L, -2, key);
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

template <auto M, auto Min = 0, auto Max = 10000, class S>
const char* set(lua_State* L, S& obj) {
	auto& f = obj.*M;
	using T = std::remove_reference_t<decltype(f)>;

	if constexpr(std::is_same_v<T, bool> ||
	             std::is_same_v<T, std::optional<bool>>) {
		if(!lua_isboolean(L, -1)) return "a boolean";
		f = lua_toboolean(L, -1);
	} else if constexpr(std::is_integral_v<T>) {
		int ok = 0;
		const lua_Integer v = lua_tointegerx(L, -1, &ok);
		if(!ok || v < Min || v > Max) return "an integer in range";
		f = static_cast<T>(v);
	} else if constexpr(std::is_floating_point_v<T>) {
		int ok = 0;
		const lua_Number v = lua_tonumberx(L, -1, &ok);
		if(!ok || v < Min || v > Max) return "a number in range";
		f = static_cast<T>(v);
	} else if constexpr(std::is_same_v<T, std::string>) {
		if(lua_type(L, -1) != LUA_TSTRING) return "a string";
		f = lua_tostring(L, -1);
	} else {
		static_assert(std::is_array_v<T>);
		if(lua_type(L, -1) != LUA_TSTRING ||
		   !parse_color(lua_tostring(L, -1), f))
			return "\"#rrggbb\" or \"#rrggbbaa\"";
	}
	return nullptr;
}

const char* set_position(lua_State* L, OutputRule& r) {
	return read_pair(L, "x", "y", r.position) ? nullptr : "{x=, y=}";
}

const char* set_transform(lua_State* L, OutputRule& r) {
	const auto v = opt_int(L, -1, 0, 270);
	if(!v || *v % 90) return "0, 90, 180 or 270";
	r.transform = static_cast<wl_output_transform>(*v / 90);
	return nullptr;
}

const char* set_mode(lua_State* L, OutputRule& r) {
	constexpr const char* want = "\"1920x1080@144\"";
	const char* s = opt_string(L, -1);
	OutputRule::Mode m;
	int end = 0;
	if(!s || std::sscanf(s, "%dx%d%n", &m.width, &m.height, &end) != 2)
		return want;
	if(s[end] == '@') {
		int n = 0;
		if(std::sscanf(s + end, "@%d%n", &m.refresh, &n) != 1) return want;
		end += n;
	}
	if(s[end] || m.width <= 0 || m.height <= 0 || m.refresh < 0) return want;
	r.mode = m;
	return nullptr;
}

constexpr Field<OutputRule> kMonitor[] = {
    {"enabled", set<&OutputRule::enabled>},
    {"adaptive_sync", set<&OutputRule::adaptive_sync>},
    {"allow_tearing", set<&OutputRule::allow_tearing>},
    {"scale", set<&OutputRule::scale, 0.5, 4>},
    {"max_render_time", set<&OutputRule::max_render_time, 0, 100>},
    {"transform", set_transform},
    {"mode", set_mode},
    {"position", set_position},
};

constexpr const char* kCurves[] = {"linear",
                                   "in_quad",
                                   "out_quad",
                                   "in_out_quad",
                                   "in_expo",
                                   "out_expo",
                                   "in_out_expo"};

const char* set_curve(lua_State* L, Config& c) {
	const char* s = lua_type(L, 3) == LUA_TSTRING ? lua_tostring(L, 3) : "";
	for(size_t i = 0; i < std::size(kCurves); ++i)
		if(!std::strcmp(s, kCurves[i])) {
			c.anim_curve = static_cast<uwuwm::anim::Curve>(i);
			return nullptr;
		}
	return "linear, or in_/out_/in_out_ followed by quad or expo";
}

void get_curve(lua_State* L, const Config& c) {
	lua_pushstring(L, kCurves[static_cast<size_t>(c.anim_curve)]);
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

	if constexpr(std::is_same_v<T, bool>)
		lua_pushboolean(L, f);
	else if constexpr(std::is_integral_v<T>)
		lua_pushinteger(L, f);
	else if constexpr(std::is_floating_point_v<T>)
		lua_pushnumber(L, f);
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

constexpr const char* kCorners[4] = {
    "top_left", "top_right", "bottom_right", "bottom_left"};

const char* set_rounding(lua_State* L, Config& c) {
	constexpr const char* want =
	    "0-100, or {top_left=, top_right=, bottom_right=, bottom_left=}";
	auto read = [L](int idx, int& dst) {
		int ok = 0;
		const lua_Integer v = lua_tointegerx(L, idx, &ok);
		if(!ok || v < 0 || v > 100) return false;
		dst = static_cast<int>(v);
		return true;
	};

	std::array<int, 4> out{};
	if(lua_type(L, 3) == LUA_TNUMBER) {
		if(!read(3, out[0])) return want;
		out.fill(out[0]);
	} else if(lua_istable(L, 3)) {
		if(each_field(L, 3, [&](std::string_view k) -> const char* {
			   size_t i = 0;
			   while(i < 4 && k != kCorners[i])
				   ++i;
			   return i == 4 || !read(-1, out[i]) ? want : nullptr;
		   }))
			return want;
	} else
		return want;

	c.rounding = out;
	return nullptr;
}

void get_rounding(lua_State* L, const Config& c) {
	lua_createtable(L, 0, 4);
	for(int i = 0; i < 4; ++i) {
		lua_pushinteger(L, c.rounding[i]);
		lua_setfield(L, -2, kCorners[i]);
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
    OPT("window", "client_decorations", client_decorations),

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

    {"window", "rounding", set_rounding, get_rounding},
    OPT("layout", "smart_gaps", smart_gaps),
    OPT("layout", "connected", connected),

    OPT("anim", "enabled", anim_enabled),
    OPT("anim", "duration", anim_duration, 0, 2000),
    {"anim", "curve", set_curve, get_curve},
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

int monitors_newindex(lua_State* L) {
	const char* name = luaL_checkstring(L, 2);
	if(!lua_isnil(L, 3)) luaL_checktype(L, 3, LUA_TTABLE);

	const char* err = nullptr;
	{
		auto& outputs = self(L)->config.outputs;
		OutputRule rule;
		rule.name = name;
		if(!lua_isnil(L, 3)) err = parse_table(L, 3, rule, kMonitor);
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

std::optional<std::regex>* pattern(config::ClientRule& r, std::string_view k) {
	if(k == "app_id") return &r.app_id;
	if(k == "title") return &r.title;
	if(k == "initial_app_id") return &r.initial_app_id;
	if(k == "initial_title") return &r.initial_title;
	return nullptr;
}

const char* parse_rule(lua_State* L, config::ClientRule& r) {
	if(const char* err =
	       each_field(L, 1, [&](std::string_view k) -> const char* {
		       if(auto* re = pattern(r, k)) {
			       if(lua_type(L, -1) != LUA_TSTRING)
				       return "app_id/title: expected a string";
			       try {
				       re->emplace(lua_tostring(L, -1));
			       } catch(const std::regex_error&) {
				       return "app_id/title: bad regex";
			       }
		       } else if(k == "float" || k == "sticky" || k == "focusable" ||
			             k == "keep_aspect") {
			       auto& flag = k == "float"       ? r.floating
				                : k == "sticky"    ? r.sticky
				                : k == "focusable" ? r.focusable
				                                   : r.keep_aspect;
			       return read_bool(L,
				                    flag,
				                    "float/sticky/focusable/keep_aspect: "
				                    "expected a boolean");
		       } else if(k == "size") {
			       if(!read_pair(L, "w", "h", r.size) || r.size->x <= 0 ||
				      r.size->y <= 0)
				       return "size: expected {w=, h=}";
		       } else if(k == "position") {
			       if(!read_pair(L, "x", "y", r.position))
				       return "position: expected {x=, y=}";
		       } else if(k == "scratchpad") {
			       if(lua_type(L, -1) != LUA_TSTRING)
				       return "scratchpad: expected a name";
			       r.scratchpad = lua_tostring(L, -1);
		       } else if(k == "lock") {
			       return read_bool(L, r.lock, "lock: expected a boolean");
		       } else {
			       return "unknown key (app_id, title, float, size, position, "
			              "sticky, keep_aspect, focusable, scratchpad, lock)";
		       }
		       return nullptr;
	       }))
		return err;
	if(!r.app_id && !r.title && !r.initial_app_id && !r.initial_title)
		return "needs an app_id or a title";
	return nullptr;
}

int l_rule(lua_State* L) {
	Runtime* rt = self(L);
	luaL_checktype(L, 1, LUA_TTABLE);
	require_loading(L, "rule");

	const char* err = nullptr;
	{
		config::ClientRule r;
		err = parse_rule(L, r);
		if(!err) rt->config.rules.push_back(std::move(r));
	}
	if(err) return luaL_error(L, "uwu.rule: %s", err);
	return 0;
}

int l_env(lua_State* L) {
	Runtime* rt = self(L);
	const char* name = luaL_checkstring(L, 1);
	const char* value = luaL_checkstring(L, 2);
	require_loading(L, "env");

	bool valid = *name != '\0';
	for(const char* p = name; *p; ++p)
		if(!std::isalnum(static_cast<unsigned char>(*p)) && *p != '_')
			valid = false;
	if(!valid) return luaL_error(L, "uwu.env: bad name '%s'", name);

	rt->config.env.emplace_back(name, value);
	return 0;
}

int l_autostart(lua_State* L) {
	Runtime* rt = self(L);
	const bool list = lua_istable(L, 1);
	if(!list) luaL_checktype(L, 1, LUA_TSTRING);
	require_loading(L, "autostart");

	auto& out = rt->config.autostart;
	if(!list) {
		out.emplace_back(lua_tostring(L, 1));
		return 0;
	}

	const auto n = static_cast<lua_Integer>(lua_rawlen(L, 1));
	lua_Integer seen = 0;
	lua_pushnil(L);
	while(lua_next(L, 1)) {
		if(!lua_isinteger(L, -2) || lua_type(L, -1) != LUA_TSTRING)
			return luaL_error(L, "uwu.autostart expects a list of strings");
		++seen;
		lua_pop(L, 1);
	}
	if(seen != n) return luaL_error(L, "uwu.autostart: the list has holes");

	for(lua_Integer i = 1; i <= n; ++i) {
		lua_rawgeti(L, 1, i);
		out.emplace_back(lua_tostring(L, -1));
		lua_pop(L, 1);
	}
	return 0;
}

// cursor(theme, [size])
int l_cursor(lua_State* L) {
	Runtime* rt = self(L);
	const char* theme = luaL_checkstring(L, 1);
	const lua_Integer size = luaL_optinteger(L, 2, 24);
	require_loading(L, "cursor");
	luaL_argcheck(L, *theme != '\0', 1, "empty theme name");
	luaL_argcheck(L, size >= 1 && size <= 512, 2, "size must be 1 to 512");

	rt->config.cursor_theme = theme;
	rt->config.cursor_size = static_cast<int>(size);
	return 0;
}

constexpr const char* kEvents[] = {"startup",
                                   "reload",
                                   "window_open",
                                   "window_close",
                                   "window_focus",
                                   "workspace"};
static_assert(std::size(kEvents) == size_t(Event::Type::Count));

int l_on(lua_State* L) {
	Runtime* rt = self(L);
	const char* name = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TFUNCTION);
	require_loading(L, "on");

	for(size_t i = 0; i < std::size(kEvents); ++i) {
		if(std::strcmp(name, kEvents[i])) continue;
		lua_pushvalue(L, 2);
		rt->on(static_cast<Event::Type>(i), luaL_ref(L, LUA_REGISTRYINDEX));
		return 0;
	}
	return luaL_error(L, "uwu.on: unknown event \"%s\"", name);
}

int l_spawn(lua_State* L) {
	const char* cmd = luaL_checkstring(L, 1);
	uwuwm::spawn(cmd);
	return 0;
}

struct Combo {
	uint32_t mods = 0;
	uint32_t code = 0;
	bool mouse = false;
};

uint32_t single_char(std::string_view s) {
	if(s.empty()) return 0;
	const auto c = static_cast<unsigned char>(s[0]);
	const size_t len = c < 0x80         ? 1
	                   : (c >> 5) == 6  ? 2
	                   : (c >> 4) == 14 ? 3
	                   : (c >> 3) == 30 ? 4
	                                    : 0;
	if(s.size() != len) return 0;
	uint32_t cp = len == 1 ? c : c & (0x7F >> len);
	for(size_t i = 1; i < len; ++i)
		cp = (cp << 6) | (s[i] & 0x3F);
	return cp;
}

std::string_view trim(std::string_view s) {
	constexpr std::string_view ws = " \t";
	const size_t first = s.find_first_not_of(ws);
	if(first == std::string_view::npos) return {};
	return s.substr(first, s.find_last_not_of(ws) - first + 1);
}

bool parse_combo(std::string_view s, Combo& out) {
	while(true) {
		s = trim(s);
		const size_t plus = s.find('+', 1);
		std::string tok(trim(s.substr(0, plus)));
		if(plus == std::string_view::npos) {
			out.mouse = tok.starts_with("mouse:");
			if(out.mouse) {
				if(tok == "mouse:left")
					out.code = BTN_LEFT;
				else if(tok == "mouse:right")
					out.code = BTN_RIGHT;
				else if(tok == "mouse:middle")
					out.code = BTN_MIDDLE;
			} else if(const uint32_t cp = single_char(tok)) {
				out.code = xkb_keysym_to_lower(xkb_utf32_to_keysym(cp));
			} else {
				out.code = xkb_keysym_from_name(tok.c_str(),
				                                XKB_KEYSYM_CASE_INSENSITIVE);
			}
			return out.code != 0;
		}
		for(char& ch : tok)
			ch = std::tolower(static_cast<unsigned char>(ch));
		if(tok == "shift")
			out.mods |= config::kShift;
		else if(tok == "ctrl")
			out.mods |= config::kCtrl;
		else if(tok == "alt")
			out.mods |= config::kAlt;
		else if(tok == "super")
			out.mods |= config::kSuper;
		else
			return false;
		s.remove_prefix(plus + 1);
	}
}

// flags, plus (if `commands`) a list of strings to pipe together
const char*
parse_bind_table(lua_State* L, int idx, bool commands, config::Action& a) {
	lua_pushnil(L);
	while(lua_next(L, idx)) {
		if(lua_type(L, -2) == LUA_TNUMBER) {
			if(!commands) return "commands don't go in the options table";
		} else {
			if(lua_type(L, -2) != LUA_TSTRING) return "bad key";
			const std::string_view k = lua_tostring(L, -2);
			if(!lua_isboolean(L, -1)) return "options must be booleans";
			if(k == "locked")
				a.locked = lua_toboolean(L, -1);
			else if(k == "repeating")
				a.repeating = lua_toboolean(L, -1);
			else if(k == "follow")
				a.follow = lua_toboolean(L, -1);
			else
				return "unknown option (locked, repeating, follow)";
		}
		lua_pop(L, 1);
	}
	if(!commands) return nullptr;

	const auto n = static_cast<lua_Integer>(lua_rawlen(L, idx));
	if(n == 0) return "no command in the table";
	for(lua_Integer i = 1; i <= n; ++i) {
		lua_rawgeti(L, idx, i);
		if(lua_type(L, -1) != LUA_TSTRING) return "commands must be strings";
		const std::string cmd = lua_tostring(L, -1);
		// subshells keep a || or ; inside one command from eating the pipe
		if(n == 1)
			a.arg = cmd;
		else
			a.arg += (i > 1 ? " | ( " : "( ") + cmd + " )";
		lua_pop(L, 1);
	}
	return nullptr;
}

// bind(combo, fn, [opts]) or bind(combo, {cmd, ..., opts})
int l_bind(lua_State* L) {
	Runtime* rt = self(L);
	const char* str = luaL_checkstring(L, 1);
	const bool commands = lua_istable(L, 2);
	if(!commands) luaL_checktype(L, 2, LUA_TFUNCTION);
	if(!lua_isnoneornil(L, 3)) {
		if(commands)
			return luaL_error(L, "uwu.bind: put options in the command table");
		luaL_checktype(L, 3, LUA_TTABLE);
	}
	require_loading(L, "bind");

	Combo k;
	if(!parse_combo(str, k))
		return luaL_error(L, "uwu.bind: bad key combo \"%s\"", str);

	const char* err = nullptr;
	{
		config::Action a;
		a.name = commands ? "spawn" : "lua";
		if(commands)
			err = parse_bind_table(L, 2, true, a);
		else if(lua_istable(L, 3))
			err = parse_bind_table(L, 3, false, a);

		if(!err) {
			if(!commands) {
				lua_pushvalue(L, 2);
				a.n = luaL_ref(L, LUA_REGISTRYINDEX);
			}
			if(!rt->own_binds) {
				rt->config.binds.clear();
				rt->own_binds = true;
			}
			if(k.mouse)
				rt->config.binds.bind_mouse(k.mods, k.code, std::move(a));
			else
				rt->config.binds.bind(k.mods, k.code, std::move(a));
		}
	}
	if(err) return luaL_error(L, "uwu.bind(\"%s\"): %s", str, err);
	return 0;
}

int l_gesture(lua_State* L) {
	using G = config::Gesture;
	static constexpr std::pair<const char*, G> slots[] = {
	    {"left", G::SwipeLeft},
	    {"right", G::SwipeRight},
	    {"up", G::SwipeUp},
	    {"down", G::SwipeDown},
	    {"pinch_in", G::PinchIn},
	    {"pinch_out", G::PinchOut},
	    {"horizontal", G::SwipeHorizontal}};

	Runtime* rt = self(L);
	luaL_checktype(L, 1, LUA_TTABLE);
	require_loading(L, "gesture");

	// reject typos
	lua_pushnil(L);
	while(lua_next(L, 1)) {
		if(lua_type(L, -2) != LUA_TSTRING)
			return luaL_error(L, "uwu.gesture: keys must be names");
		const std::string_view k = lua_tostring(L, -2);
		bool known = k == "fingers" || k == "mods" || k == "locked";
		for(const auto& [name, g] : slots)
			known |= k == name;
		if(!known)
			return luaL_error(L, "uwu.gesture: unknown key \"%s\"", k.data());
		lua_pop(L, 1);
	}

	lua_getfield(L, 1, "fingers");
	const lua_Integer fingers = lua_tointeger(L, -1);
	if(fingers < 2 || fingers > 5)
		return luaL_error(L, "uwu.gesture: fingers must be 2 to 5");

	Combo k;
	lua_getfield(L, 1, "mods");
	if(const char* mods = lua_tostring(L, -1)) {
		// borrow the combo parser with a dummy button
		if(!parse_combo(std::string(mods) + "+mouse:left", k))
			return luaL_error(L, "uwu.gesture: bad mods \"%s\"", mods);
	}
	lua_getfield(L, 1, "locked");
	const bool locked = lua_toboolean(L, -1);

	for(const auto& [name, g] : slots) {
		lua_getfield(L, 1, name);
		if(lua_isnil(L, -1)) {
			lua_pop(L, 1);
			continue;
		}
		const char* err = nullptr;
		{
			config::Action a;
			a.locked = locked;
			if(g == G::SwipeHorizontal) {
				if(lua_type(L, -1) == LUA_TSTRING &&
				   std::string_view(lua_tostring(L, -1)) == "workspace")
					a.name = "workspace_swipe";
				else
					err = "expected \"workspace\"";
			} else if(lua_isfunction(L, -1)) {
				a.name = "lua";
				lua_pushvalue(L, -1);
				a.n = luaL_ref(L, LUA_REGISTRYINDEX);
			} else if(lua_istable(L, -1)) {
				a.name = "spawn";
				err = parse_bind_table(L, lua_gettop(L), true, a);
			} else
				err = "expected a function or a command table";

			if(!err)
				rt->config.binds.bind_gesture(
				    k.mods,
				    config::gesture_code(g, static_cast<uint32_t>(fingers)),
				    std::move(a));
		}
		if(err) return luaL_error(L, "uwu.gesture: %s: %s", name, err);
		lua_pop(L, 1);
	}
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

int run_on(
    lua_State* L, int idx, const char* name, const char* arg = "", int n = 0) {
	if(shell::Client* c = client_arg(L, idx)) {
		config::Action a{name, arg, n};
		a.follow = self(L)->follow();
		self(L)->host().run(a, c);
	}
	return 0;
}

const char* action_name(lua_State* L) {
	return lua_tostring(L, lua_upvalueindex(2));
}

int l_action(lua_State* L) {
	live(L)->host().run({action_name(L), "", 0}, nullptr);
	return 0;
}

int l_client_action(lua_State* L) {
	return run_on(L, 1, action_name(L));
}

int l_client_toggle(lua_State* L) {
	const char* state = "";
	if(!lua_isnoneornil(L, 2)) {
		luaL_checktype(L, 2, LUA_TBOOLEAN);
		state = lua_toboolean(L, 2) ? "on" : "off";
	}
	return run_on(L, 1, action_name(L), state);
}

int l_client_move(lua_State* L) {
	static constexpr const char* dirs[] = {
	    "left", "right", "up", "down", nullptr};
	const char* dir = dirs[luaL_checkoption(L, 1, nullptr, dirs)];
	return run_on(L, 2, "move_in_dir", dir);
}

void push_info(lua_State* L, const ClientInfo& c) {
	lua_createtable(L, 0, 9);
	field(L, "id", c.id);
	field(L, "app_id", c.app_id);
	field(L, "title", c.title);
	field(L, "initial_app_id", c.initial_app_id);
	field(L, "initial_title", c.initial_title);
	field(L, "workspace", c.workspace + 1);
	field(L, "floating", c.floating);
	field(L, "fullscreen", c.fullscreen);
	field(L, "maximized", c.maximized);
	field(L, "focused", c.focused);
	if(!c.scratchpad.empty()) field(L, "scratchpad", c.scratchpad);
}

void push_client(lua_State* L, const Runtime& rt, shell::Client* c) {
	push_info(L, snapshot(*c, c == rt.host().focused()));
}

// pushes the handler's argument, returns how many values
int push_payload(lua_State* L, const Event& ev) {
	switch(ev.type) {
	case Event::Type::WindowOpen:
	case Event::Type::WindowClose:
	case Event::Type::WindowFocus:
		if(ev.window)
			push_info(L, *ev.window);
		else
			lua_pushnil(L);
		return 1;
	case Event::Type::Workspace:
		lua_createtable(L, 0, 3);
		field(L, "workspace", ev.workspace + 1);
		field(L, "previous", ev.previous + 1);
		field(L, "monitor", ev.monitor);
		return 1;
	default:
		return 0;
	}
}

int l_client_focused(lua_State* L) {
	Runtime* rt = live(L);
	if(shell::Client* c = rt->host().focused())
		push_client(L, *rt, c);
	else
		lua_pushnil(L);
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
	if(lua_type(L, 1) == LUA_TSTRING)
		return run_on(L, 2, "scratchpad_send", lua_tostring(L, 1));
	const int n = static_cast<int>(workspace_arg(L));
	return run_on(L, 2, "move_to_workspace", "", n);
}

int l_workspace_current(lua_State* L) {
	const size_t n = live(L)->host().workspace();
	lua_pushinteger(L, static_cast<lua_Integer>(n + 1));
	return 1;
}

int l_layout_ratio(lua_State* L) {
	const int n = static_cast<int>(luaL_checkinteger(L, 1));
	return run_on(L, 2, "ratio", "", n);
}

const char* parse_scratchpad(lua_State* L, config::Scratchpad& p) {
	return each_field(L, 2, [&](std::string_view k) -> const char* {
		if(k == "padding") {
			const lua_Number v = lua_tonumber(L, -1);
			if(!lua_isnumber(L, -1) || !(v >= 0 && v <= 10000))
				return "padding: expected a number from 0 to 10000";
			p.padding = static_cast<int>(v);
		} else if(k == "spawn") {
			if(lua_type(L, -1) != LUA_TSTRING)
				return "spawn: expected a string";
			p.spawn = lua_tostring(L, -1);
		} else if(k == "locked") {
			p.locked = lua_toboolean(L, -1);
		} else
			return "unknown key (padding, spawn, locked)";
		return nullptr;
	});
}

int l_pad_define(lua_State* L) {
	Runtime* rt = self(L);
	const char* name = luaL_checkstring(L, 1);
	if(!lua_isnoneornil(L, 2)) luaL_checktype(L, 2, LUA_TTABLE);
	require_loading(L, "scratchpad.define");

	const char* err = nullptr;
	{
		config::Scratchpad p;
		if(lua_istable(L, 2)) err = parse_scratchpad(L, p);
		if(!err) rt->config.scratchpads[name] = std::move(p);
	}
	if(err) return luaL_error(L, "uwu.scratchpad \"%s\": %s", name, err);
	return 0;
}

int l_pad_toggle(lua_State* L) {
	const char* name = luaL_checkstring(L, 1);
	live(L)->host().run({"scratchpad_toggle", name, 0}, nullptr);
	return 0;
}

int l_run_deferred(lua_State* L) {
	const int n = static_cast<int>(lua_tointeger(L, lua_upvalueindex(2)));
	lua_pushvalue(L, lua_upvalueindex(1));
	for(int i = 1; i <= n; ++i)
		lua_pushvalue(L, lua_upvalueindex(2 + i));
	lua_call(L, n, 0);
	return 0;
}

// at load time, capture the args and hand back a callback
int l_deferrable(lua_State* L) {
	const int n = lua_gettop(L);
	luaL_argcheck(L, n <= 8, 9, "too many arguments");
	lua_pushvalue(L, lua_upvalueindex(2));
	lua_insert(L, 1);
	if(!self(L)->loading()) {
		lua_call(L, n, LUA_MULTRET);
		return lua_gettop(L);
	}
	lua_pushinteger(L, n);
	lua_insert(L, 2);
	lua_pushcclosure(L, l_run_deferred, n + 2);
	return 1;
}

void push_closure(lua_State* L,
                  Runtime* rt,
                  lua_CFunction fn,
                  const char* tag) {
	lua_pushlightuserdata(L, rt);
	lua_pushstring(L, tag);
	lua_pushcclosure(L, fn, 2);
}

// rawset, because the option namespaces have a __newindex
void add_action(lua_State* L,
                Runtime* rt,
                const char* name,
                lua_CFunction fn,
                const char* action = "") {
	lua_pushstring(L, name);
	push_closure(L, rt, fn, action);
	lua_rawset(L, -3);
}

void add_deferred(lua_State* L,
                  Runtime* rt,
                  const char* name,
                  lua_CFunction fn,
                  const char* action = "") {
	lua_pushstring(L, name);
	lua_pushlightuserdata(L, rt);
	push_closure(L, rt, fn, action);
	lua_pushcclosure(L, l_deferrable, 2);
	lua_rawset(L, -3);
}

void add_actions(lua_State* L, Runtime* rt) {
	lua_newtable(L);
	add_deferred(L, rt, "close", l_client_action, "close");
	add_deferred(L, rt, "focus", l_client_action, "focus");
	add_deferred(L, rt, "drag", l_client_action, "move_window");
	add_deferred(L, rt, "resize", l_client_action, "resize_window");
	add_deferred(L, rt, "float", l_client_toggle, "toggle_float");
	add_deferred(L, rt, "fullscreen", l_client_toggle, "fullscreen");
	add_deferred(L, rt, "maximize", l_client_toggle, "maximize");
	add_deferred(L, rt, "next", l_action, "focus_next");
	add_deferred(L, rt, "prev", l_action, "focus_prev");
	add_action(L, rt, "focused", l_client_focused);
	add_action(L, rt, "list", l_client_list);
	add_deferred(L, rt, "move", l_client_move);
	lua_setfield(L, -2, "client");

	lua_getfield(L, -1, "workspace");
	add_deferred(L, rt, "focus", l_workspace_focus);
	add_deferred(L, rt, "move", l_workspace_move);
	add_action(L, rt, "current", l_workspace_current);
	lua_pop(L, 1);

	lua_getfield(L, -1, "layout");
	add_deferred(L, rt, "toggle", l_action, "toggle_layout");
	add_deferred(L, rt, "toggle_split", l_client_action, "toggle_split");
	add_deferred(L, rt, "ratio", l_layout_ratio);
	lua_pop(L, 1);

	lua_newtable(L);
	add_action(L, rt, "define", l_pad_define);
	add_deferred(L, rt, "toggle", l_pad_toggle);
	add_deferred(L, rt, "release", l_client_action, "scratchpad_release");
	lua_setfield(L, -2, "scratchpad");

	add_deferred(L, rt, "quit", l_action, "quit");
}

int namespace_call(lua_State* L) {
	luaL_checktype(L, 2, LUA_TTABLE);
	lua_pushnil(L);
	while(lua_next(L, 2)) {
		lua_pushvalue(L, -2);
		lua_pushvalue(L, -2);
		lua_settable(L, 1);
		lua_pop(L, 1);
	}
	return 0;
}

void add_namespace(lua_State* L,
                   Runtime* rt,
                   const char* ns,
                   lua_CFunction index,
                   lua_CFunction newindex) {
	lua_newtable(L);  // proxy, holds no options itself
	lua_newtable(L);  // metatable
	if(index) {
		push_closure(L, rt, index, ns);
		lua_setfield(L, -2, "__index");
	}
	push_closure(L, rt, newindex, ns);
	lua_setfield(L, -2, "__newindex");
	lua_pushcfunction(L, namespace_call);
	lua_setfield(L, -2, "__call");
	lua_setmetatable(L, -2);
	lua_setfield(L, -2, ns);
}

void budget_hook(lua_State* L, lua_Debug*) {
	luaL_error(L, "config ran too long (infinite loop?)");
}

int traceback(lua_State* L) {
	luaL_traceback(L, L, luaL_tolstring(L, 1, nullptr), 1);
	return 1;
}

}  // namespace

ClientInfo snapshot(const shell::Client& c, bool focused) {
	return {
	    .id = c.id(),
	    .app_id = c.app_id(),
	    .title = c.title(),
	    .scratchpad = c.pad(),
	    .initial_app_id = c.initial_app_id(),
	    .initial_title = c.initial_title(),
	    .workspace = c.workspace(),
	    .floating = c.floating(),
	    .fullscreen = c.fullscreen(),
	    .focused = focused,
	    .maximized = c.maximized(),
	};
}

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
	config.env.clear();

	lua_newtable(L_);  // uwu
	for(const char* ns : {"window", "layout", "workspace", "input", "anim"})
		add_namespace(L_, this, ns, option_index, option_newindex);
	add_namespace(L_, this, "monitors", nullptr, monitors_newindex);
	add_action(L_, this, "autostart", l_autostart);
	add_action(L_, this, "env", l_env);
	add_action(L_, this, "cursor", l_cursor);
	add_deferred(L_, this, "spawn", l_spawn);
	add_action(L_, this, "bind", l_bind);
	add_action(L_, this, "gesture", l_gesture);
	add_action(L_, this, "rule", l_rule);
	add_action(L_, this, "on", l_on);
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

void Runtime::pcall(int nargs, const char* what) {
	lua_sethook(L_, budget_hook, LUA_MASKCOUNT, kBudget);
	if(lua_pcall(L_, nargs, 0, -(nargs + 2)) != LUA_OK) {
		std::cerr << "[ERROR] " << what << ": " << lua_tostring(L_, -1)
		          << std::endl;
		lua_pop(L_, 1);
	}
	lua_sethook(L_, nullptr, 0, 0);
	lua_pop(L_, 1);
}

void Runtime::call(int ref, std::optional<shell::Client*> under, bool follow) {
	under_ = under;
	follow_ = follow;
	lua_pushcfunction(L_, traceback);
	lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
	pcall(0, "bind");
	under_.reset();
	follow_ = false;
}

void Runtime::emit(const Event& ev) {
	const bool about_window = ev.type == Event::Type::WindowOpen ||
	                          ev.type == Event::Type::WindowClose ||
	                          ev.type == Event::Type::WindowFocus;
	for(int ref : handlers_[size_t(ev.type)]) {
		// a closed window resolves to nullptr, never to the focused one
		if(about_window)
			under_ = ev.window ? host_.find(ev.window->id) : nullptr;
		lua_pushcfunction(L_, traceback);
		lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
		const int n = push_payload(L_, ev);
		pcall(n, kEvents[size_t(ev.type)]);
		under_.reset();
	}
}

}  // namespace uwuwm::lua
