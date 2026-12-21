#pragma once

#include "wayland/listener.hpp"
#include "wayland/wayland_headers.hpp"

#include <memory>
#include <unordered_set>

namespace uwuwm::input {
class Seat;

class Keyboard {
public:
    static std::unique_ptr<Keyboard> create(Seat* owner);
    ~Keyboard();

    Keyboard(const Keyboard&) = delete;
    Keyboard& operator=(const Keyboard&) = delete;

    void add(wlr_keyboard* kb);
    wlr_keyboard_group* group() const { return wlr_group_; }

    static void handle_key(wl_listener* listener, void* data);
    static void handle_modifiers(wl_listener* listener, void* data);

private:
    explicit Keyboard(Seat* owner) : owner_(owner) {}

    Seat* owner_ = nullptr;
    wlr_keyboard_group* wlr_group_ = nullptr;
    Listener key_;
    Listener modifiers_;
    std::unordered_set<uint32_t> consumed_;
};

}  // namespace uwuwm::input
