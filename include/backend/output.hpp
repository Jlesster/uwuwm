#pragma once

#include <wayland-server-core.h>
#include <wayland-util.h>
#include <ctime>
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm {
class UwUCore;

struct Output {
	Output(UwUCore* owner, wlr_output* out) : owner_(owner), output(out) {
		output->data = this;
	}
	~Output() {
		if(render_timer) wl_event_source_remove(render_timer);
		if(output) output->data = nullptr;
	}
	Output(const Output&) = delete;
	Output& operator=(const Output&) = delete;

	UwUCore* owner_ = nullptr;
	wlr_output* output = nullptr;
	wl_event_source* render_timer = nullptr;
	wlr_scene_output* scene_output = nullptr;

	bool allow_tearing = false;

	int max_render_time = 0;
	int64_t refresh_ns = 0;

	timespec last_present{};

	Listener frame;
	Listener destroy;
	Listener request_state;
	Listener present;
};
}  // namespace uwuwm
