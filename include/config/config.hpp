#pragma once

#include "shell/easing.hpp"
#include "wayland/wayland_headers.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <regex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace uwuwm::config {

enum class Gesture : uint32_t {
	SwipeLeft,
	SwipeRight,
	SwipeUp,
	SwipeDown,
	SwipeHorizontal,
	PinchIn,
	PinchOut
};

constexpr uint32_t gesture_code(Gesture g, uint32_t fingers) {
	return 0x10000u | (static_cast<uint32_t>(g) << 8) | fingers;
}

inline constexpr uint32_t kShift = 1u << 0;
inline constexpr uint32_t kCtrl = 1u << 2;
inline constexpr uint32_t kAlt = 1u << 3;
inline constexpr uint32_t kSuper = 1u << 6;

inline constexpr uint32_t kModMask = kShift | kCtrl | kAlt | kSuper;

struct Action {
	std::string name;
	std::string arg;
	int n = 0;
	bool locked = false;
	bool repeating = true;
	bool follow = true;
};

class Binds {
public:
	void bind(uint32_t mods, uint32_t sym, Action a) {
		keys_[key(mods, sym)] = std::move(a);
	}

	void bind_mouse(uint32_t mods, uint32_t button, Action a) {
		mouse_[key(mods, button)] = std::move(a);
	}

	void bind_gesture(uint32_t mods, uint32_t code, Action a) {
		gestures_[key(mods, code)] = std::move(a);
	}

	void clear() {
		keys_.clear();
		mouse_.clear();
	}

	const Action* find(uint32_t mods, uint32_t button) const {
		return get(keys_, mods, button);
	}

	const Action* find_mouse(uint32_t mods, uint32_t button) const {
		return get(button >= 0x10000 ? gestures_ : mouse_, mods, button);
	}

private:
	using Map = std::unordered_map<uint64_t, Action>;

	static uint64_t key(uint32_t mods, uint32_t code) {
		return (uint64_t(mods) << 32) | code;
	}

	static const Action* get(const Map& m, uint32_t mods, uint32_t code) {
		auto it = m.find(key(mods, code));
		return it == m.end() ? nullptr : &it->second;
	}

	Map keys_, mouse_, gestures_;
};

struct Pair {
	int x = 0;
	int y = 0;
};

struct OutputRule {
	struct Mode {
		int width = 0;
		int height = 0;
		int refresh = 0;
	};
	std::string name = "*";
	bool enabled = true;
	bool adaptive_sync = true;
	std::optional<Mode> mode;
	float scale = 1.0f;
	wl_output_transform transform = WL_OUTPUT_TRANSFORM_NORMAL;
	std::optional<Pair> position;
	int max_render_time = 0;
	bool allow_tearing = false;
};

struct Scratchpad {
	int padding = 48;
	std::string spawn;
	bool locked = false;
};

struct ClientRule {
	std::optional<std::regex> app_id, title, initial_app_id, initial_title;
	std::optional<bool> floating, sticky, focusable, keep_aspect;
	std::optional<Pair> size, position;
	std::optional<std::string> scratchpad;
	std::optional<bool> lock;
};

struct Config {
	// appearance
	anim::Curve anim_curve = anim::Curve::OutExpo;
	bool anim_enabled = true;
	bool connected = false;
	bool smart_gaps = false;
	bool client_decorations = false;
	bool soft_cursor_focus = false;
	bool tap_to_click = true;
	bool natural_scroll = true;
	bool disable_while_typing = true;
	bool flat_accel = false;

	int anim_duration = 250;
	int gap = 8;
	int outer_gap = 8;
	int border_width = 2;
	int repeat_rate = 25;
	int repeat_delay = 250;
	int cursor_size = 24;
	size_t workspaces = 9;
	float border_focused[4] = {0.62f, 0.52f, 0.98f, 1.0f};
	float border_unfocused[4] = {0.22f, 0.22f, 0.30f, 1.0f};
	double accel_speed = 0.0;

	std::string kb_layout;
	std::string kb_variant;
	std::string kb_options;
	std::string cursor_theme;
	std::string default_layout = "dwindle";

	std::array<int, 4> rounding = {10, 10, 10, 10};

	std::vector<std::pair<std::string, std::string>> env;
	std::vector<std::string> autostart;
	std::vector<OutputRule> outputs;

	const OutputRule* output_rule(std::string_view name) const {
		const OutputRule* fallback = nullptr;
		for(const OutputRule& r : outputs) {
			if(r.name == name) return &r;
			if(r.name == "*") fallback = &r;
		}
		return fallback;
	}
	Binds binds;

	std::vector<ClientRule> rules;
	ClientRule rule_for(const char* app_id,
	                    const char* title,
	                    const char* initial_app_id,
	                    const char* initial_title) const {
		ClientRule out;
		auto take = [](auto& dst, const auto& src) {
			if(src) dst = src;
		};
		for(const ClientRule& r : rules) {
			if(r.app_id && !std::regex_search(app_id, *r.app_id)) continue;
			if(r.title && !std::regex_search(title, *r.title)) continue;
			if(r.initial_app_id &&
			   !std::regex_search(initial_app_id, *r.initial_app_id))
				continue;
			if(r.initial_title &&
			   !std::regex_search(initial_title, *r.initial_title))
				continue;
			take(out.floating, r.floating);
			take(out.sticky, r.sticky);
			take(out.focusable, r.focusable);
			take(out.size, r.size);
			take(out.position, r.position);
			take(out.keep_aspect, r.keep_aspect);
			take(out.scratchpad, r.scratchpad);
			take(out.lock, r.lock);
		}
		return out;
	}

	std::unordered_map<std::string, Scratchpad> scratchpads;
	Scratchpad scratchpad(const std::string& name) const {
		const auto it = scratchpads.find(name);
		return it == scratchpads.end() ? Scratchpad{} : it->second;
	}

	static Config defaults();
};

}  // namespace uwuwm::config
