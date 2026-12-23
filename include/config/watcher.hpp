#pragma once

#include <wayland-server-core.h>

#include <functional>
#include <memory>
#include <string>

namespace uwuwm::config {

class Watcher {
public:
	static std::unique_ptr<Watcher> create(wl_event_loop* loop,
										   const std::string& path,
										   std::function<void()> on_change);
	~Watcher();
	Watcher(const Watcher&) = delete;
	Watcher& operator=(const Watcher&) = delete;

private:
	Watcher() = default;

	static int handle_inotify(int fd, uint32_t mask, void* data);
	static int handle_timer(void* data);

	int fd_ = -1;

	wl_event_source* io_ = nullptr;
	wl_event_source* timer_ = nullptr;

	std::function<void()> on_change_;
};

}  // namespace uwuwm::config

