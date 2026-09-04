#include "backend/server.hpp"

#include <iostream>

void Server::run() {
    display_ = wl_display_create();
    if(!display_) {
        std::cerr << "[WARN] Failed to create display" << std::endl;
    }

    event_loop_ = wl_display_get_event_loop(display_);
    backend_    = wlr_backend_autocreate(event_loop_, &session_);
    if(!backend_) {
        std::cerr << "[WARN] Failed to create backend" << std::endl;
    }

    renderer_ = wlr_renderer_autocreate(backend_);
    if(!renderer_) {
        std::cerr << "[WARN] Failed to create renderer" << std::endl;
    }

    allocator_ = wlr_allocator_autocreate(backend_, renderer_);
    if(!allocator_) {
        std::cerr << "[WARN] Failed to create allocator" << std::endl;
    }

    SOCKET_NAME = "wayland-uwu";
    SOCKET      = wl_display_add_socket(display_, SOCKET_NAME);
    if(SOCKET == -1) {
        std::cerr << "[WARN] Failed to create socket" << std::endl;
    }

    wlr_backend_start(backend_);
    wl_display_run(display_);
}

void Server::cleanup() {
    wlr_backend_destroy(backend_);
    wl_display_destroy(display_);
    wlr_scene_node_destroy(&scene_->tree.node);
}
