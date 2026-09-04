#pragma once
#include "wayland/wayland_headers.hpp"

class Server {
public:
    Server();
    ~Server();

    void run();
    void cleanup();

private:
    wl_display*     display_;
    wlr_backend*    backend_;
    wlr_renderer*   renderer_;
    wlr_compositor* compositor_;
    wlr_scene*      scene_;
    wlr_allocator*  allocator_;
    wl_event_loop*  event_loop_;
    wlr_session*    session_ = nullptr;

    const char* SOCKET_NAME;
    int         SOCKET;
};
