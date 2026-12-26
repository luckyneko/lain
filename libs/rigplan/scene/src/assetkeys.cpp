#include "assetkeys.h"

#include <lain/string/format.h>

#include <variant>

namespace lain::rigplan::detail
{
	static std::string pointKey(const math::Vec3d& p)
	{
		return string::format("({:.17g} {:.17g} {:.17g})", p.x, p.y, p.z);
	}

	std::string meshKey(const Surface& surface)
	{
		// What surfaceMesh() reads of the material: a picture's tile, a bake's density and size.
		std::string texture = "plain";
		if (const auto* image = std::get_if<ImageTexture>(&surface.material->surface))
			texture = string::format("tile {:.17g} {:.17g}", image->tile.x, image->tile.y);
		else if (const auto* procedural = std::get_if<image::ProceduralTexture>(&surface.material->surface))
		{
			const Bake bake = bakeOf(*procedural, surface);
			texture = string::format("bake {:.17g} {}x{}", bake.texelsPerMetre, bake.width, bake.height);
		}
		return string::format("surface {} {} {} {:.17g} {:.17g} {}", pointKey(surface.centre), pointKey(surface.facing), pointKey(surface.up),
							  surface.width, surface.height, texture);
	}

	std::string meshKey(const Pole& pole)
	{
		return string::format("pole {:.17g} {:.17g}", pole.height, pole.diameter);
	}

	std::string pictureKey(const core::Uri& uri)
	{
		return string::format("picture {}", uri);
	}

	std::string bakeKey(const Bake& bake)
	{
		return string::format("bake {} {:.17g} {:.17g} {}x{}", bake.seed, bake.cell, bake.texelsPerMetre, bake.width, bake.height);
	}

	std::string propKey(const Prop& prop)
	{
		return string::format("prop {} {} {} {}/{}", prop.id.toString(), prop.mesh, prop.clip ? "clip" : "mesh", prop.clipRate.numerator,
							  prop.clipRate.denominator);
	}

	std::string boardKey(const BoardMover& board)
	{
		const camera::board::PatternParameters& p = board.pattern;
		return string::format("board {} {} {}x{} {:.17g} {} {} {} {:.17g} {} {:.17g}", board.id.toString(), int(p.dictionary), p.squaresX,
							  p.squaresY, p.markerToSquare, p.firstMarkerId, int(p.layout), board.instance.squareLength.value.nanometres(),
							  board.margin, board.pixelsPerSquare, board.backing);
	}
} // namespace lain::rigplan::detail
