#include "config/config.hpp"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace uwuwm::config {

Config Config::defaults() {
	Config c;
	Binds& b = c.binds;

	b.bind(kAlt, XKB_KEY_Return, {"spawn", c.terminal});
	b.bind(kAlt, XKB_KEY_q, {"close"});
	b.bind(kAlt, XKB_KEY_space, {"toggle_layout"});
	b.bind(kAlt | kShift, XKB_KEY_space, {"toggle_float"});
	b.bind(kAlt, XKB_KEY_f, {"fullscreen"});
	b.bind(kAlt, XKB_KEY_j, {"focus_next"});
	b.bind(kAlt, XKB_KEY_k, {"focus_prev"});
	b.bind(kAlt, XKB_KEY_l, {"spawn", "hyprlock"});

	// volume
	b.bind(0,
		   XKB_KEY_XF86AudioRaiseVolume,
		   {"spawn", "wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+"});
	b.bind(0,
		   XKB_KEY_XF86AudioLowerVolume,
		   {"spawn", "wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-"});
	b.bind(0,
		   XKB_KEY_XF86AudioMute,
		   {"spawn", "wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"});
	b.bind(0,
		   XKB_KEY_XF86AudioMicMute,
		   {"spawn", "wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"});

	// playback
	b.bind(0, XKB_KEY_XF86AudioPlay, {"spawn", "playerctl play-pause"});
	b.bind(0, XKB_KEY_XF86AudioPause, {"spawn", "playerctl play-pause"});
	b.bind(0, XKB_KEY_XF86AudioNext, {"spawn", "playerctl next"});
	b.bind(0, XKB_KEY_XF86AudioPrev, {"spawn", "playerctl previous"});

	// backlight
	b.bind(0, XKB_KEY_XF86MonBrightnessUp, {"spawn", "brightnessctl set 5%+"});
	b.bind(0,
		   XKB_KEY_XF86MonBrightnessDown,
		   {"spawn", "brightnessctl -n set 5%-"});

	for(int i = 0; i < 9; ++i) {
		b.bind(kAlt, XKB_KEY_1 + i, {"workspace", "", i});
		b.bind(kAlt | kShift, XKB_KEY_1 + i, {"move_to_workspace", "", i});
	}
	b.bind_mouse(kAlt, BTN_LEFT, {"move_window"});
	b.bind_mouse(kAlt, BTN_RIGHT, {"resize_window"});

	c.kb_layout = "gb";
	c.autostart = {"quickshell", "hyprpaper"};
	c.outputs.push_back({
		.name = "eDP-1",
		.adaptive_sync = true,
		.mode = config::OutputRule::Mode{.width = 1920,
										 .height = 1080,
										 .refresh = 144},
	});

	return c;
}

}  // namespace uwuwm::config
