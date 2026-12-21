#pragma once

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

    void connect(wl_signal* signal, wl_notify_func_t fn) {
        disconnect();
        notify = fn;
        wl_signal_add(signal, this);
    }

    void disconnect() {
        wl_list_remove(&link);
        wl_list_init(&link);
    }
};
}  // namespace uwuwm

