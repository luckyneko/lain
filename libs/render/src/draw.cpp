#include "lain/render/draw.h"

namespace lain::render
{
	void Draw::line(const math::Vec3d& from, const math::Vec3d& to, const image::ColorRGBAf& colour, float width, Depth depth)
	{
		Mark mark;
		mark.shape = Mark::Shape::Line;
		mark.depth = depth;
		mark.points = {from, to, from};
		mark.colour = colour;
		mark.width = width;
		m_marks.push_back(mark);
	}

	void Draw::triangle(const math::Vec3d& a, const math::Vec3d& b, const math::Vec3d& c, const image::ColorRGBAf& colour, Depth depth)
	{
		Mark mark;
		mark.shape = Mark::Shape::Triangle;
		mark.depth = depth;
		mark.points = {a, b, c};
		mark.colour = colour;
		m_marks.push_back(mark);
	}

	void Draw::grid(const math::RigidTransformd& worldFromGrid, const math::Vec2d& extent, double spacing, const image::ColorRGBAf& colour, Depth depth)
	{
		Mark mark;
		mark.shape = Mark::Shape::Grid;
		mark.depth = depth;
		mark.points = {worldFromGrid.translation(), worldFromGrid.apply({extent.x, 0.0, 0.0}), worldFromGrid.apply({0.0, extent.y, 0.0})};
		mark.colour = colour;
		mark.spacing = spacing;
		m_marks.push_back(mark);
	}
} // namespace lain::render
