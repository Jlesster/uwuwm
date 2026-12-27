#include "shell/ipc.hpp"

#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-server-core.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>

namespace uwuwm::shell {

Ipc::Ipc(wl_event_loop* loop,
		 std::function<std::string()> snapshot,
		 std::function<std::string()> clients)
	: loop_(loop), snapshot_(std::move(snapshot)),
	  clients_(std::move(clients)) {
	const char* dir = std::getenv("XDG_RUNTIME_DIR");
	if(!dir) return;
	path_ = std::string(dir) + "/uwuwm-" + std::to_string(getpid()) + ".sock";

	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	if(path_.size() >= sizeof(addr.sun_path)) return;
	std::memcpy(addr.sun_path, path_.c_str(), path_.size() + 1);

	fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if(fd_ < 0) return;
	unlink(path_.c_str());
	if(bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 ||
	   listen(fd_, 8) < 0) {
		std::cerr << "[ERROR] IPC: " << std::strerror(errno) << std::endl;
		return;
	}

	listen_ = wl_event_loop_add_fd(
		loop_, fd_, WL_EVENT_READABLE, handle_connect, this);
	setenv("UWUWM_SOCK", path_.c_str(), 1);
}

Ipc::~Ipc() {
	if(idle_) wl_event_source_remove(idle_);
	if(listen_) wl_event_source_remove(listen_);
	for(const Sub& s : subs_) close_sub(s);
	if(fd_ >= 0) {
		close(fd_);
		unlink(path_.c_str());
	}
}

void Ipc::schedule() {
	if(!idle_) idle_ = wl_event_loop_add_idle(loop_, handle_idle, this);
}

void Ipc::close_sub(const Sub& s) {
	wl_event_source_remove(s.source);
	close(s.fd);
}

bool Ipc::send_line(int fd, const std::string& line) {
	return send(fd, line.data(), line.size(), MSG_NOSIGNAL | MSG_DONTWAIT) ==
		   static_cast<ssize_t>(line.size());
}

void Ipc::handle_idle(void* data) {
	auto* self = static_cast<Ipc*>(data);
	self->idle_ = nullptr;

	std::string line = self->snapshot_() + '\n';
	if(line == self->last_) return;
	self->last_ = std::move(line);

	std::erase_if(self->subs_, [self](const Sub& s) {
		if(send_line(s.fd, self->last_)) return false;
		close_sub(s);
		return true;
	});
}

int Ipc::handle_connect(int fd, uint32_t, void* data) {
	auto* self = static_cast<Ipc*>(data);
	const int c = accept4(fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
	if(c < 0) return 0;
	if(!send_line(c, self->snapshot_() + '\n')) {
		close(c);
		return 0;
	}

	self->subs_.push_back(
		{c,
		 wl_event_loop_add_fd(
			 self->loop_, c, WL_EVENT_READABLE, handle_sub, self)});
	return 0;
}

int Ipc::handle_sub(int fd, uint32_t mask, void* data) {
	auto* self = static_cast<Ipc*>(data);
	char buf[256];

	const ssize_t n = read(fd, buf, sizeof(buf));
	const bool asked = n > 0 && std::string_view(buf, n).starts_with("clients");
	if(asked) send_line(fd, self->clients_());
	const bool gone =
		asked || n == 0 || (mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR));

	if(!gone) return 0;
	std::erase_if(self->subs_, [fd](const Sub& s) {
		if(s.fd != fd) return false;
		close_sub(s);
		return true;
	});
	return 0;
}

}  // namespace uwuwm::shell
