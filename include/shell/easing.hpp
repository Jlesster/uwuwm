#pragma once
#include <cmath>

namespace uwuwm::anim {

enum class Curve {
	Linear,
	InQuad,
	OutQuad,
	InOutQuad,
	InExpo,
	OutExpo,
	InOutExpo
};

inline float ease(Curve c, float t) {
	if(t <= 0.0f) return 0.0f;
	if(t >= 1.0f) return 1.0f;
	const float u = 1.0f - t;
	switch(c) {
		case Curve::Linear: return t;
		case Curve::InQuad: return t * t;
		case Curve::OutQuad: return 1.f - u * u;
		case Curve::InOutQuad:
			return t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * u * u;
		case Curve::InExpo: return std::exp2(10.0f * t - 10.0f);
		case Curve::OutExpo: return 1.0f - std::exp2(-10.0f * t);
		case Curve::InOutExpo:
			return t < 0.5f ? std::exp2(20.0f * t - 10.0f) / 2.0f
							: 1.0f - std::exp2(10.0f - 20.0f * t) / 2.0f;
	}
	return t;
}

}  // namespace uwuwm::anim

