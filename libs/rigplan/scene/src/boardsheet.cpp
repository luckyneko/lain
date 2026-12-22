#include "boardsheet.h"

#include <lain/camera/board/rendering.h>
#include <lain/image/convert.h>
#include <lain/math/types.h>
#include <lain/string/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace lain::rigplan::detail
{
	// A rectangle of the board frame's plane at depth `z`, from (x0, y0) to (x1, y1), facing along
	// `facing` (-1 toward a camera in front of the board, +1 behind it). With `textured`, the raster maps
	// onto it upright: its top row at y0, since the board frame's Y runs down and OBJ's v up.
	static std::shared_ptr<const mesh::Mesh> sheet(double x0, double y0, double x1, double y1, double z, float facing, bool textured)
	{
		mesh::Mesh mesh;
		const std::pair<double, double> corners[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
		const math::Vec2f uvs[4] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};
		for (int i = 0; i < 4; ++i)
		{
			mesh.positions.push_back(math::Vec3f{float(corners[i].first), float(corners[i].second), float(z)});
			mesh.normals.push_back(math::Vec3f{0.0f, 0.0f, facing});
			mesh.uvs.push_back(textured ? uvs[i] : math::Vec2f{0.0f});
		}
		mesh.indices = {0, 1, 2, 0, 2, 3};
		mesh.parts = {{0, 0, 6}};
		mesh.materials = {mesh::Material{}};
		return std::make_shared<const mesh::Mesh>(std::move(mesh));
	}

	std::optional<BoardSheet> drawBoard(const BoardMover& board, std::vector<std::string>& problems)
	{
		const std::string owner = string::format("board '{}'", board.name);
		const std::optional<camera::board::Specification> specification = specificationOf(board);
		if (!specification || board.pixelsPerSquare == 0)
		{
			problems.push_back(string::format("{}: its pattern and instance make no board to draw", owner));
			return std::nullopt;
		}
		const double square = specification->instance().squareLength.value.metres();
		const double perMetre = board.pixelsPerSquare / square;
		// The margin to the nearest pixel, since the raster is whole pixels; the corners do not depend on it.
		const auto margin = std::uint32_t(std::lround(std::max(board.margin, 0.0) * perMetre));
		camera::board::RenderResult rendered = camera::board::render(specification->pattern(), {board.pixelsPerSquare, margin});
		if (!rendered.rendering)
		{
			for (const camera::board::RenderDiagnostic& d : rendered.diagnostics)
				problems.push_back(string::format("{}: {}", owner, d.detail));
			return std::nullopt;
		}
		image::Image raster = std::move(rendered.rendering->raster);
		if (raster.colorSpace() == image::ColorSpace::Unspecified)
			raster.setColorSpace(image::ColorSpace::sRGB); // codes as printed
		raster = image::convert(raster, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
		const double x0 = -double(margin) / perMetre, x1 = (raster.width() - double(margin)) / perMetre;
		const double y0 = -double(margin) / perMetre, y1 = (raster.height() - double(margin)) / perMetre;
		return BoardSheet{std::make_shared<const image::Image>(std::move(raster)), sheet(x0, y0, x1, y1, 0.0, -1.0f, true),
						  sheet(x0, y0, x1, y1, board.backing, 1.0f, false)};
	}
} // namespace lain::rigplan::detail
