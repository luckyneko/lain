#pragma once

// lain::math::Ray3 — a half-line: an origin and a direction.
//
// OWNED lain code, not a GLM alias, in its own header for the reason Rect2 is (rect.h): GLM has no ray,
// and types.h is typed names over GLM.

#include "lain/math/types.h"

namespace lain::math
{
	// The points origin + t * direction for t > 0, in the frame of whatever it is cast into. `direction`
	// is unit length by convention, so t is a distance; whatever takes a ray says when it relies on it.
	template <typename T>
	struct Ray3
	{
		Vec3<T> origin{T{0}};
		Vec3<T> direction{T{0}, T{0}, T{1}};

		constexpr bool operator==(const Ray3& other) const { return origin == other.origin && direction == other.direction; }
		constexpr bool operator!=(const Ray3& other) const { return !(*this == other); }
	};

	// The one concrete a consumer has asked for, as Rect2i is Rect2's.
	using Ray3d = Ray3<double>;
} // namespace lain::math
