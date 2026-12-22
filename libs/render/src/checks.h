#pragma once

// Why a render is refused before anything of it reaches the device: the first thing wrong with what it
// was given, for a person, or empty. Private to lain::render.

#include "lain/render/camera.h"
#include "lain/render/draw.h"
#include "lain/render/scene.h"
#include "lain/render/target.h"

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

	// Any of the above, or a picture not drawn yet: `scene` seen by `camera` into `target`, with `draw` over
	// it.
	std::string renderProblem(const Target& target, const Scene& scene, const Camera& camera, const Draw& draw);

	// Whether `camera`'s model bends its rays, so that it is drawn through a ray table.
	bool distorted(const Camera& camera);
} // namespace lain::render::detail
