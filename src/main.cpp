#include "backend/server.hpp"

#include <iostream>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <cstdlib>
#include <filesystem>

namespace {
namespace fs = std::filesystem;

fs::path log_path() {
	const char* state = std::getenv("XDG_STATE_HOME");
	if(state && *state) return fs::path(state) / "uwuwm/uwuwm.log";
	const char* home = std::getenv("HOME");
	return fs::path(home ? home : "/tmp") / ".local/state/uwuwm/uwuwm.log";
}

int redirect_output(const fs::path& file) {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	fs::path old = file;
	old += ".old";
	fs::rename(file, old, ec);

	const int log =
	    open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if(log < 0) return STDERR_FILENO;
	const int term = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
	dup2(log, STDOUT_FILENO);
	dup2(log, STDERR_FILENO);
	close(log);
	return term;
}

void print_banner(int fd, const fs::path& file) {
	const bool color = isatty(fd);
	// the kernel console only has 16 colours, and rounds pastel RGB to white
	const char* term = std::getenv("TERM");
	const bool vt = term && std::string_view(term) == "linux";
	// the logo's colours: mauve, pink, teal
	const char* mauve = !color ? "" : vt ? "\033[35m" : "\033[38;2;203;166;247m";
	const char* pink = !color ? "" : vt ? "\033[95m" : "\033[38;2;245;194;231m";
	const char* teal = !color ? "" : vt ? "\033[96m" : "\033[38;2;148;226;213m";
	const char* dim = color ? "\033[2m" : "";
	const char* reset = color ? "\033[0m" : "";

	// left pane, then right pane
	static constexpr const char* logo[][2] = {
	    {" ▄█▄           ", "           ▄█▄ "},
	    {"▄█▀█▄▄         ", "         ▄▄█▀█▄"},
	    {"██   ▀█▄▄      ", "      ▄▄█▀   ██"},
	    {"██      ▀██████", "██████▀      ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "███████████████"},
	    {"██           ██", "               "},
	    {"██           ██", "███████████████"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"██           ██", "██           ██"},
	    {"▀██████████████", "██████████████▀"},
	};

	dprintf(fd, "\n");
	for(std::size_t row = 0; row < std::size(logo); ++row)
		dprintf(fd,
		        "  %s%s  %s%s%s\n",
		        mauve,
		        logo[row][0],
		        row < 9 ? pink : teal,
		        logo[row][1],
		        reset);

	dprintf(fd, "\n  %suwuwm%s    " UWUWM_VERSION "\n", mauve, reset);
	dprintf(fd, "  %spid%s      %d\n", dim, reset, getpid());
	dprintf(fd, "  %slog%s      %s\n\n", dim, reset, file.c_str());
}

}  // namespace

int main() {
	const fs::path log_file = log_path();
	print_banner(redirect_output(log_file), log_file);
	std::cerr << "[INFO] uwuwm " UWUWM_VERSION " starting" << std::endl;

	wlr_log_init(WLR_INFO, nullptr);

	uwuwm::UwUCore server;

	if(!server.init()) {
		std::cerr << "[ERROR] Failed to init server" << std::endl;
		return 1;
	}
	server.run();

	return 0;
}
