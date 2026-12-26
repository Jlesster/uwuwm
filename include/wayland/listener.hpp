#pragma once

#include <functional>

#include "wayland/wayland_headers.hpp"

namespace uwuwm {
struct Listener : wl_listener {
	Listener() {
		notify = nullptr;
		wl_list_init(&link);
	}
	~Listener() { disconnect(); }

	Listener(Listener&&) = delete;
	Listener(const Listener&) = delete;
	Listener& operator=(Listener&&) = delete;
	Listener& operator=(const Listener&) = delete;

	void connect(wl_signal* signal, std::function<void(void*)> f) {
		disconnect();
		fn = std::move(f);
		notify = [](wl_listener* l, void* d) {
			static_cast<Listener*>(l)->fn(d);
		};
		wl_signal_add(signal, this);
	}

	// member function taking the event, or nothing
	template <class T, class E>
	void connect(wl_signal* signal, T* self, void (T::*f)(E*)) {
		connect(signal, [self, f](void* d) { (self->*f)(static_cast<E*>(d)); });
	}
	template <class T>
	void connect(wl_signal* signal, T* self, void (T::*f)()) {
		connect(signal, [self, f](void*) { (self->*f)(); });
	}

	void disconnect() {
		wl_list_remove(&link);
		wl_list_init(&link);
	}

private:
	std::function<void(void*)> fn;
};
}  // namespace uwuwm
