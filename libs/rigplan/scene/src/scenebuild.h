#pragma once

// A rig plan's scenes, built from the assets held for it. Private to lain::rigplan::scene.

#include "heldassets.h"

#include <lain/rigplan/realisation.h>
#include <lain/rigplan/rigplan.h>
#include <lain/rigplan/scene/scene.h>

#include <cstddef>

namespace lain::rigplan::detail
{
	// What a scene draws: everything at its frame, or only what never moves, untextured and unlit, for
	// a distance pass (SceneAssets::staticScene).
	enum class Drawn
	{
		Everything,
		Static,
	};

	// A scene of `realisation`: its mounts and lights where the build put them. Each is found by its
	// identity, so one a realisation made by hand leaves out is named, and no other takes its pose.
	SceneResult realisedScene(const Realisation& realisation, const HeldAssets& assets, std::size_t frame, Drawn drawn);

	// A scene of `plan` as it was meant, its mounts and lights where the nominal layout has a pose for them.
	SceneResult nominalScene(const RigPlan& plan, const HeldAssets& assets, std::size_t frame, Drawn drawn);
} // namespace lain::rigplan::detail
