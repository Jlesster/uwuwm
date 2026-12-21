#pragma once

#include <wayland-server-core.h>
#include <wayland-util.h>
#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

namespace uwuwm {
class UwUCore;

struct Output {
	Output(UwUCore* owner, wlr_output* out) : owner_(owner), output(out) {
		output->data = this;
	}
	~Output() {
		if(output) output->data = nullptr;
	}
	Output(const Output&) = delete;
	Output& operator=(const Output&) = delete;

	UwUCore* owner_ = nullptr;
	wlr_output* output = nullptr;
	wlr_scene_output* scene_output = nullptr;

	Listener frame;
	Listener destroy;
	Listener request_state;
};
}  // namespace uwuwm
