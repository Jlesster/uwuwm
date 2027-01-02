#include "config/watcher.hpp"

#include <sys/inotify.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <filesystem>
#include <system_error>
#include <iostream>
#include <memory>
#include <string_view>

namespace uwuwm::config {
namespace {
bool watch_tree(int fd, const std::filesystem::path& root) {
	namespace fs = std::filesystem;
	constexpr uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE;
	if(inotify_add_watch(fd, root.c_str(), mask) < 0) return false;

	std::error_code ec;
	fs::recursive_directory_iterator it(
	    root,
	    fs::directory_options::follow_directory_symlink |
	        fs::directory_options::skip_permission_denied,
	    ec);

	for(; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
		std::error_code e;
		const fs::path& p = it->path();
		if(it->is_directory(e)) {
			const bool hidden = p.filename().string().starts_with('.');
			if(!hidden) inotify_add_watch(fd, p.c_str(), mask);
			if(hidden || it.depth() >= 3) it.disable_recursion_pending();
		} else if(it->is_symlink(e) && p.extension() == ".lua") {
			const fs::path target = fs::canonical(p, e);
			if(!e) inotify_add_watch(fd, target.parent_path().c_str(), mask);
		}
	}
	return true;
}
}  // namespace

std::unique_ptr<Watcher> Watcher::create(wl_event_loop* loop,
                                         const std::string& path,
                                         std::function<void()> on_change) {
	std::unique_ptr<Watcher> w(new Watcher());
	w->fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if(w->fd_ < 0) return nullptr;

	const std::filesystem::path dir = std::filesystem::path(path).parent_path();
	if(!watch_tree(w->fd_, dir)) {
		std::cerr << "[WARN] can't watch " << dir << std::endl;
		return nullptr;
	}

	w->on_change_ = [fd = w->fd_, dir, fn = std::move(on_change)] {
		watch_tree(fd, dir);
		fn();
	};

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
			if(ev->len && ((ev->mask & IN_ISDIR) ||
			               std::string_view(ev->name).ends_with(".lua")))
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
