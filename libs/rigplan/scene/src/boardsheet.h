#pragma once

// A board mover drawn as a printed sheet. Private to lain::rigplan::scene.

#include <lain/image/image.h>
#include <lain/mesh/mesh.h>
#include <lain/rigplan/mover.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lain::rigplan::detail
{
	// A board mover's printed sheet: the board renderer's raster, and the print and the plain back as
	// meshes in the board frame (camera::board::Specification), so a frame places them by planFromBoard.
	// The print spans the raster from its first texel's edge to its last's, so a texel centre sits where
	// the board frame puts it; the back is `backing` behind it.
	struct BoardSheet
	{
		std::shared_ptr<const image::Image> raster; // its codes as printed, stored as the device stores them
		std::shared_ptr<const mesh::Mesh> print;
		std::shared_ptr<const mesh::Mesh> back;
	};

	// `board` drawn, or, added to `problems`, why not.
	std::optional<BoardSheet> drawBoard(const BoardMover& board, std::vector<std::string>& problems);
} // namespace lain::rigplan::detail
