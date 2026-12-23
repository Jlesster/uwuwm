#pragma once

namespace uwuwm::shell {

struct Rect {
	int x = 0, y = 0, w = 0, h = 0;

	bool operator==(const Rect&) const = default;
};

}  // namespace uwuwm::shell
