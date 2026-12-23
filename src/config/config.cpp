#include "config/config.hpp"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace uwuwm::config {

Config Config::defaults() {
	Config c;
	Binds& b = c.binds;

	auto meta = kSuper;

	std::string terminal = "wezterm";

	b.bind(meta, XKB_KEY_Return, {"spawn", terminal});
	b.bind(meta, XKB_KEY_q, {"close"});
	b.bind(meta | kShift, XKB_KEY_Page_Up, {"toggle_layout"});
	b.bind(meta | kShift, XKB_KEY_space, {"toggle_float"});
	b.bind(meta, XKB_KEY_f, {"fullscreen"});
	b.bind(meta | kShift, XKB_KEY_f, {"maximize"});
	b.bind(meta, XKB_KEY_j, {"focus_next"});
	b.bind(meta, XKB_KEY_k, {"focus_prev"});

	for(int i = 0; i < 9; ++i) {
		b.bind(meta, XKB_KEY_1 + i, {"workspace", "", i});
		b.bind(meta | kShift, XKB_KEY_1 + i, {"move_to_workspace", "", i});
	}
	b.bind_mouse(meta, BTN_LEFT, {"move_window"});
	b.bind_mouse(meta, BTN_RIGHT, {"resize_window"});

	c.kb_layout = "gb";
	c.outputs.push_back({
		.adaptive_sync = true,
		.mode = config::OutputRule::Mode{.width = 1920,
										 .height = 1080,
										 .refresh = 144},
	});

	return c;
}

}  // namespace uwuwm::config
