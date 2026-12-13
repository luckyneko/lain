#pragma once

#include <lain/image/color.h>
#include <lain/math/types.h>

#include <cstdint>
#include <string>
#include <vector>

namespace lain::render
{
	// A straight stroke from `from` to `to`, in the world: drawn in its own colour (linear light), unlit,
	// `width` pixels wide whatever the device, anti-aliased, with round ends.
	struct Stroke
	{
		math::Vec3d from{0.0};
		math::Vec3d to{0.0};
		image::ColorRGBf colour{1.0f, 1.0f, 1.0f};
		float width = 1; // pixels, more than 0
	};

	// A reference grid on a plane: a rig plan's floor, say. Lines every `spacing` metres along both
	// axes, a major one every `majorEvery` of them (none at 0), out to `extent` from the origin along
	// each, each 1 px wide and anti-aliased, fading out where they come closer on screen than a few
	// pixels, so a plane seen edge on does not shimmer. The plane is the one through `origin` spanned by
	// `u` and `v`, which must be unit length and at right angles.
	struct Grid
	{
		math::Vec3d origin{0.0};
		math::Vec3d u{1.0, 0.0, 0.0};
		math::Vec3d v{0.0, 1.0, 0.0};
		math::Vec2d extent{10.0};
		double spacing = 0.1;
		std::uint32_t majorEvery = 10;
		// Its lines' colours, linear light. Not `minor` and `major`, which glibc's <sys/sysmacros.h>
		// defines as function-like macros.
		image::ColorRGBf minorColour{0.25f, 0.25f, 0.25f};
		image::ColorRGBf majorColour{0.5f, 0.5f, 0.5f};
	};

	// What is drawn over a scene for whoever is looking, and a capture never records: frustums, paths,
	// markers, a floor's grid. A plain value, rebuilt each frame as a scene is, and handed with it to
	// Renderer::record. Grids are drawn under strokes, so a stroke along a grid's line shows over it.
	//
	// Every mark follows one rule: it is hidden where the scene is nearer than it, and drawn where the
	// scene is farther or the mark lies on a surface, whatever angle the surface is seen at. Marks never
	// hide each other. The rule is the scene's distance from the eye at each pixel, drawn first, against
	// the mark's own, with a little slack (shaders/overlay.glsl): a mark a little behind a surface seen
	// nearly edge on, within a pixel's worth of how fast its distance changes, shows through it.
	struct Overlay
	{
		std::vector<Stroke> strokes;
		std::vector<Grid> grids;

		bool empty() const { return strokes.empty() && grids.empty(); }

		// Why it cannot be drawn, numbered by stroke and grid: a stroke's end that is not finite, its
		// colour negative or not finite, or its width not positive and finite; a grid's axes not unit
		// length and at right angles, its spacing or extent not positive and finite, its origin not finite,
		// or a colour negative or not finite. Empty when it can be.
		std::vector<std::string> problems() const;
	};
} // namespace lain::render
