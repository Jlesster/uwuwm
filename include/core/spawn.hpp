#pragma once

#include <string>

namespace uwuwm {
void spawn(const std::string& cmd);
void notify(const std::string& title,
			const std::string& body,
			bool critical = false,
			unsigned delay = 0);
}  // namespace uwuwm
