#pragma once

// The flat surfaces of a rig plan, as one walk both its assets and its scenes are made by. Private to
// lain::rigplan::scene.

#include <lain/image/procedural.h>
#include <lain/math/types.h>
#include <lain/rigplan/environment.h>
#include <lain/rigplan/rigplan.h>
#include <lain/rigplan/scene/scene.h>

#include <cstdint>
#include <string>
#include <vector>

namespace lain::rigplan::detail
{
	// One flat rectangle of the plan: centred on `centre`, seen from the side `facing` points to,
	// `width` metres across and `height` along `up`. Across is up x facing, so it reads left to right
	// from that side.
	struct Surface
	{
		SceneOwner object;	  // what it belongs to
		std::string owner;	  // in a problem's text: "the room's floor", "plane 'partition'"
		std::string identity; // what its procedural pattern is mixed with, stable for the surface's life
		math::Vec3d centre;
		math::Vec3d facing;
		math::Vec3d up;
		double width;
		double height;
		const Material* material; // the plan's, which must outlive it
	};

	// Every flat surface of `plan`, in one order: the room's, its planes', its boxes'. One walk serves
	// both what is loaded and what is drawn, so the two cannot disagree about which surfaces exist.
	std::vector<Surface> surfacesOf(const RigPlan& plan);

	// A procedural surface's baked picture, by everything it depends on: the texture's seed (already
	// mixed with the surface's identity) and cell, the texel density, and the size in texels.
	struct Bake
	{
		std::uint64_t seed = 0;
		double cell = 0;
		double texelsPerMetre = 0;
		int width = 0;
		int height = 0;
	};

	// The bake `surface` needs of `texture`, its material's.
	Bake bakeOf(const image::ProceduralTexture& texture, const Surface& surface);
} // namespace lain::rigplan::detail
