#pragma once

// Why a value cannot be drawn: the first thing wrong with each of lain::render's plain values, for a
// person, or empty. Private to lain::render.

#include "lain/render/camera.h"
#include "lain/render/draw.h"
#include "lain/render/scene.h"

#include <string>

namespace lain::render::detail
{
	// A pose that is not finite, or planes that are not 0 < near < far, both finite.
	std::string cameraProblem(const Camera& camera);

	// An instance with no mesh, a transform that is not finite or a material that cannot be drawn; a light
	// that is not finite, is negative, or whose angles are not 0 <= inner <= outer <= 180; a colour that is
	// negative or not finite. A mesh itself is checked when it is first copied (Assets), not every render.
	std::string sceneProblem(const Scene& scene);

	// A mark with a point, colour, width or spacing that cannot be drawn.
	std::string drawProblem(const Draw& draw);
} // namespace lain::render::detail
