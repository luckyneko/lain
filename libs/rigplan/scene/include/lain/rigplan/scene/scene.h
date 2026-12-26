#pragma once

#include <lain/core/uuid.h>
#include <lain/render/scene.h>

#include <string>
#include <vector>

namespace lain::rigplan
{
	// A rig plan as lain::render draws it (CONTEXT.md, "Render scene"; ADR-0028): its room, planes,
	// boxes, props and poles, in the plan frame, lit by its lights. SceneAssets (sceneassets.h) makes one.
	// Camera and light housings are not in it yet; check() keeps a camera clear of its own pole
	// (PlanProblem::InsidePole).

	// What a plan object a render scene's instance draws is.
	enum class SceneObject
	{
		Room, // one of its surfaces
		Plane,
		Box, // one of its faces
		Prop,
		Board, // its print or its back
		Pole,  // a pole mount's
	};

	struct SceneOwner
	{
		SceneObject object;
		core::Uuid id; // nil for the room, which has no identity
	};

	// One instance of a rig plan's render scene, and the plan object it draws.
	struct SceneInstance
	{
		SceneOwner owner;
		render::Instance instance;
	};

	// A rig plan's render scene before it is drawn: its instances in drawing order, each beside what it
	// draws, so a host can leave some out (an editor's cutaway) or ask what a ray met (picking), and its
	// lights.
	struct SceneResult
	{
		std::vector<SceneInstance> instances;
		std::vector<render::Light> lights;
		std::vector<std::string> problems; // an asset or a pose it lacks; the scene is incomplete when any

		// What lain::render draws of it: every instance and every light, in order. No ambient light, and a
		// black background. A caller drawing less of it (the editor's cutaway) builds a SceneResult of less.
		render::Scene scene() const;
	};
} // namespace lain::rigplan
