#pragma once

// The meshes a rig plan's own geometry makes. Private to lain::rigplan::scene.

#include "surfaces.h"

#include <lain/mesh/mesh.h>
#include <lain/rigplan/rigplan.h>

#include <memory>

namespace lain::rigplan::detail
{
	// `surface` as a mesh in the plan frame, its material's texture laid out over it. Whatever this reads
	// of the surface is in its meshKey().
	std::shared_ptr<const mesh::Mesh> surfaceMesh(const Surface& surface);

	// `pole` as a mesh in its mount's frame: a cylinder of 32 sides from the floor (Z = 0) to its top,
	// capped there, its normals pointing out, which keeps a 5 cm pole within 0.12 mm of round. Whatever
	// this reads of the pole is in its meshKey().
	std::shared_ptr<const mesh::Mesh> poleMesh(const Pole& pole);
} // namespace lain::rigplan::detail
