#pragma once

#include <lain/image/color.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>

#include <array>
#include <vector>

namespace lain::render
{
	// A list of marks to draw over a scene, in the world, for whoever is looking: a frustum, a path, a floor
	// grid, a gizmo's handles. Built afresh each frame and handed to Renderer::render with the scene.
	//
	// Marks are unlit, and drawn in the order they were added, a later one over an earlier. A colour is
	// linear light, and its alpha how opaque the mark is. They are not drawn into a Distance
	// target, nor yet over what a distorted camera sees: a render asked for either is refused.
	class Draw
	{
	public:
		enum class Depth
		{
			InScene, // hidden where the scene is nearer, and shown where the mark lies on a surface
			OnTop,	 // always shown
		};

		// A straight line, `width` pixels wide however far away it is, with round ends.
		void line(const math::Vec3d& from, const math::Vec3d& to, const image::ColorRGBAf& colour, float width = 1, Depth depth = Depth::InScene);

		// A filled triangle, seen from both sides.
		void triangle(const math::Vec3d& a, const math::Vec3d& b, const math::Vec3d& c, const image::ColorRGBAf& colour, Depth depth = Depth::InScene);

		// Lines 1 pixel wide every `spacing` metres both ways, on the X-Y plane of `worldFromGrid` out to
		// `extent` from its origin each way. They fade out where they crowd closer than a few pixels, which
		// separate lines could not, and cost the same however many there are. Major lines are a second grid,
		// of a wider spacing, over the first.
		void grid(const math::RigidTransformd& worldFromGrid, const math::Vec2d& extent, double spacing, const image::ColorRGBAf& colour,
				  Depth depth = Depth::InScene);

		void clear() { m_marks.clear(); }

		// One thing added, as marks() lists it. A host adds one by the calls above.
		struct Mark
		{
			enum class Shape
			{
				Line,	  // from points[0] to points[1]
				Triangle, // its three corners
				Grid,	  // its origin, and the middles of its +X and +Y edges
			};

			Shape shape = Shape::Line;
			Depth depth = Depth::InScene;
			std::array<math::Vec3d, 3> points = {};
			image::ColorRGBAf colour{1.0f, 1.0f, 1.0f, 1.0f};
			float width = 1;	// a line's, in pixels
			double spacing = 0; // a grid's, in metres
		};

		// What was added, in order.
		const std::vector<Mark>& marks() const { return m_marks; }

	private:
		std::vector<Mark> m_marks;
	};
} // namespace lain::render
