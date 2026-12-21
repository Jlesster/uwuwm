#include "backend/server.hpp"

#include <iostream>

int main() {
    wlr_log_init(WLR_DEBUG, nullptr);

    uwuwm::UwUCore server;

    if(!server.init()) {
        std::cerr << "[ERROR] Failed to init server" << std::endl;
        return 1;
    }
    server.run();

    return 0;
}
