#pragma once

#include <wayland-server-core.h>

#include <functional>
#include <string>
#include <vector>

namespace uwuwm::shell {

class Ipc {
public:
	Ipc(wl_event_loop* loop,
		std::function<std::string()> snapshot,
		std::function<std::string()> clients);

	~Ipc();
	Ipc(const Ipc&) = delete;
	Ipc& operator=(const Ipc&) = delete;

	void schedule();

private:
	struct Sub {
		int fd;
		wl_event_source* source;
	};

	static int handle_connect(int fd, uint32_t mask, void* data);
	static int handle_sub(int fd, uint32_t mask, void* data);
	static void handle_idle(void* data);
	static bool send_line(int fd, const std::string& line);
	static void close_sub(const Sub& s);

	wl_event_loop* loop_;
	std::function<std::string()> snapshot_;
	std::function<std::string()> clients_;
	std::string path_, last_;
	std::vector<Sub> subs_;
	int fd_ = -1;
	wl_event_source* listen_ = nullptr;
	wl_event_source* idle_ = nullptr;
};

}  // namespace uwuwm::shell
