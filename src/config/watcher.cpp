#include "config/watcher.hpp"

#include <sys/inotify.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string_view>

namespace uwuwm::config {

std::unique_ptr<Watcher> Watcher::create(wl_event_loop* loop,
										 const std::string& path,
										 std::function<void()> on_change) {
	std::unique_ptr<Watcher> w(new Watcher());
	w->on_change_ = std::move(on_change);

	w->fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if(w->fd_ < 0) return nullptr;

	const std::string dir = std::filesystem::path(path).parent_path().string();
	if(inotify_add_watch(
		   w->fd_, dir.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE) < 0) {
		std::cerr << "[WARN] can't watch " << dir << std::endl;
		return nullptr;
	}

	w->io_ = wl_event_loop_add_fd(
		loop, w->fd_, WL_EVENT_READABLE, handle_inotify, w.get());
	w->timer_ = wl_event_loop_add_timer(loop, handle_timer, w.get());
	if(!w->io_ || !w->timer_) return nullptr;
	return w;
}

Watcher::~Watcher() {
	if(io_) wl_event_source_remove(io_);
	if(timer_) wl_event_source_remove(timer_);
	if(fd_ >= 0) close(fd_);
}

int Watcher::handle_inotify(int fd, uint32_t, void* data) {
	auto* self = static_cast<Watcher*>(data);
	alignas(inotify_event) char buf[4096];

	ssize_t len;
	while((len = read(fd, buf, sizeof buf)) > 0) {
		for(char* p = buf; p < buf + len;) {
			auto* ev = reinterpret_cast<inotify_event*>(p);
			if(ev->len && std::string_view(ev->name).ends_with(".lua"))
				wl_event_source_timer_update(self->timer_, 100);
			p += sizeof(inotify_event) + ev->len;
		}
	}
	return 0;
}

int Watcher::handle_timer(void* data) {
	static_cast<Watcher*>(data)->on_change_();
	return 0;
}

}  // namespace uwuwm::config

