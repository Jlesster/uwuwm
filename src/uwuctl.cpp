#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <format>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

bool color = false;

std::string paint(const char* sgr, std::string_view s) {
	return color ? std::format("\033[{}m{}\033[0m", sgr, s) : std::string(s);
}

std::string ask(const char* path, std::string_view cmd) {
	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	if(std::strlen(path) >= sizeof(addr.sun_path)) return {};
	std::strcpy(addr.sun_path, path);

	const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	const timeval wait{2, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));

	std::string reply;
	ssize_t n = -1;
	if(connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 &&
	   send(fd, cmd.data(), cmd.size(), MSG_NOSIGNAL) > 0) {
		char buf[4096];
		while((n = read(fd, buf, sizeof(buf))) > 0)
			reply.append(buf, n);
	}
	close(fd);
	return n == 0 ? reply : std::string();
}

std::string request(std::string_view cmd) {
	if(const char* env = std::getenv("UWUWM_SOCK"))
		if(auto reply = ask(env, cmd); !reply.empty()) return reply;

	// the variable is unset or stale: take the first socket that answers
	const char* dir = std::getenv("XDG_RUNTIME_DIR");
	if(!dir) return {};
	std::error_code ec;
	for(const auto& e : std::filesystem::directory_iterator(dir, ec)) {
		const std::string name = e.path().filename();
		if(name.starts_with("uwuwm-") && name.ends_with(".sock"))
			if(auto reply = ask(e.path().c_str(), cmd); !reply.empty())
				return reply;
	}
	return {};
}

struct Win {
	std::string mon, ws, flags, app, title;
	int x = 0, y = 0, w = 0, h = 0;
	bool focused = false, visible = false;
	std::string initial_app, initial_title;
};

std::vector<Win> parse(const std::string& reply) {
	std::vector<Win> wins;
	std::istringstream lines(reply);
	for(std::string line; std::getline(lines, line);) {
		if(line.starts_with('{')) continue;
		std::istringstream in(line);
		std::vector<std::string> f;
		for(std::string s; std::getline(in, s, '\t');)
			f.push_back(s);
		f.resize(11);
		auto num = [&f](int i) { return std::atoi(f[i].c_str()); };
		wins.push_back({f[0],
		                f[1],
		                f[6],
		                f[7],
		                f[8],
		                num(2),
		                num(3),
		                num(4),
		                num(5),
		                f[6].contains('a'),
		                f[6].contains('v'),
		                f[9],
		                f[10]});
	}
	std::ranges::sort(wins, {}, [](const Win& c) {
		return std::tuple(c.mon, c.ws.size(), c.ws, c.y, c.x);
	});
	return wins;
}

std::string clip(const std::string& s, int cols) {
	std::mbstate_t st{};
	size_t i = 0, cut = 0;
	int used = 0;
	while(i < s.size()) {
		wchar_t wc;
		const size_t n = std::mbrtowc(&wc, s.data() + i, s.size() - i, &st);
		if(n == 0 || n > s.size() - i) break;
		used += std::max(0, wcwidth(wc));
		if(used <= cols - 1) cut = i + n;
		if(used > cols) return s.substr(0, cut) + "…";
		i += n;
	}
	return s;
}

std::string pair(int a, int b, const char* sgr) {
	return paint(sgr, std::to_string(a)) + paint("2", "x") +
	       paint(sgr, std::to_string(b));
}

std::string flags(const std::string& set) {
	static constexpr std::pair<char, const char*> kFlags[] = {
	    {'f', "33"}, {'F', "31"}, {'M', "35"}, {'s', "36"}, {'x', "34"}};
	std::string out;
	for(const auto& [ch, sgr] : kFlags)
		out += set.contains(ch) ? paint(sgr, {&ch, 1}) : paint("1", "-");
	return out;
}

std::string
node(const std::string& indent, bool last, const std::string& text) {
	std::printf("%s%s%s\n",
	            indent.c_str(),
	            paint("2", last ? "└── " : "├── ").c_str(),
	            text.c_str());
	return indent + (last ? "    " : paint("2", "│   "));
}

void print(const std::vector<Win>& wins) {
	winsize term{};
	const bool sized = ioctl(STDOUT_FILENO, TIOCGWINSZ, &term) == 0;

	size_t spaces = 0;
	std::string ws_indent, win_indent;
	for(size_t i = 0; i < wins.size(); ++i) {
		const Win& c = wins[i];
		const bool new_mon = i == 0 || wins[i - 1].mon != c.mon;
		const bool new_ws = new_mon || wins[i - 1].ws != c.ws;
		const bool last_win = i + 1 == wins.size() ||
		                      wins[i + 1].mon != c.mon ||
		                      wins[i + 1].ws != c.ws;

		if(new_mon) std::printf("%s\n", paint("1;35", c.mon).c_str());
		if(new_ws) {
			const bool last_ws = std::ranges::none_of(
			    wins.begin() + i + 1, wins.end(), [&c](const Win& o) {
				    return o.mon == c.mon && o.ws != c.ws;
			    });
			ws_indent = node("", last_ws, paint("1;33", c.ws));
			++spaces;
		}

		const std::string dot = c.focused ? paint("1;95", "● ") : "";
		win_indent = node(ws_indent, last_win, dot + paint("1;36", c.app));

		// 3 tree levels of 4 cells, then "Title: "
		const std::string title =
		    sized ? clip(c.title, std::max(8, term.ws_col - 19)) : c.title;
		const std::string set = flags(c.flags);

		const std::string initial =
		    sized ? clip(c.initial_title, std::max(8, term.ws_col - 27))
			      : c.initial_title;

		node(win_indent, false, paint("2", "Title: ") + title);
		node(win_indent, false, paint("2", "App Id: ") + c.app);
		node(win_indent, false, paint("2", "Initial Title: ") + initial);
		node(win_indent, false, paint("2", "Initial App Id: ") + c.initial_app);
		node(
		    win_indent, false, paint("2", "Position: ") + pair(c.x, c.y, "34"));
		node(win_indent,
		     set.empty(),
		     paint("2", "Size: ") + pair(c.w, c.h, "32"));
		if(!set.empty()) node(win_indent, true, paint("2", "Flags: ") + set);
	}

	std::printf("\n%s %zu client%s across %zu workspace%s\n",
	            paint("1;32", ">").c_str(),
	            wins.size(),
	            wins.size() == 1 ? "" : "s",
	            spaces,
	            spaces == 1 ? "" : "s");
}

}  // namespace

int main(int argc, char** argv) {
	if(argc != 2 || std::string_view(argv[1]) != "clients") {
		std::fputs("usage: uwuctl clients\n", stderr);
		return 2;
	}
	std::setlocale(LC_CTYPE, "");
	color = isatty(STDOUT_FILENO) && !std::getenv("NO_COLOR");

	const std::string reply = request("clients\n");
	if(reply.empty()) {
		std::fputs("uwuctl: no reply (is $UWUWM_SOCK a running uwuwm?)\n",
		           stderr);
		return 1;
	}
	print(parse(reply));
}
