#pragma once

namespace uwuwm::shell {

struct Rect {
	int x = 0, y = 0, w = 0, h = 0;

	bool contains(double px, double py) const {
		return px >= x && px < x + w && py >= y && py < y + h;
	}
	bool operator==(const Rect&) const = default;
};

}  // namespace uwuwm::shell
