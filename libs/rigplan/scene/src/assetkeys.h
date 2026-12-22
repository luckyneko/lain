#pragma once

// What each asset is made from, as text: two of one key are the same asset, and one whose key changed is
// to be made again. Private to lain::rigplan::scene.

#include "surfaces.h"

#include <lain/core/uri.h>
#include <lain/rigplan/environment.h>
#include <lain/rigplan/mover.h>
#include <lain/rigplan/rigplan.h>

#include <string>

namespace lain::rigplan::detail
{
	// A surface's mesh: where it lies, its size, and what its texture coordinates depend on.
	std::string meshKey(const Surface& surface);

	// A pole's mesh: its height and diameter. Not its mount, which only places it.
	std::string meshKey(const Pole& pole);

	std::string pictureKey(const core::Uri& uri);
	std::string bakeKey(const Bake& bake);

	// A prop's mesh: its file, and whether and at what rate it is a clip.
	std::string propKey(const Prop& prop);

	// A board's drawing: its pattern, its square's printed size, its margin, its pixels a square and its
	// backing. Not its identity's text, nor its path, which only place it.
	std::string boardKey(const BoardMover& board);
} // namespace lain::rigplan::detail
