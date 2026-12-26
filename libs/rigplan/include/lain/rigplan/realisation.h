#pragma once

#include "lain/rigplan/rigplan.h"

#include <lain/camera/cameramodel.h>
#include <lain/core/uuid.h>
#include <lain/math/rigidtransform.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lain::rigplan
{
	// One draw (CONTEXT.md, "Realisation"): a unit deviation in [-1, 1), the same on every platform,
	// chosen by the rig plan's seed, the stable identity of what the parameter belongs to and the
	// parameter's document key — never by list order or a display name, so an edit to one camera
	// re-rolls no other. It is core::seedOf over a versioned canonical text of the three (the first
	// eight bytes of its SHA-256), its first 53 bits read as a fraction. A realisation multiplies it by
	// its category's scale and the tolerance.
	double unitDeviation(std::uint64_t seed, const core::Uuid& owner, std::string_view key);

	// Where a plan's mounts, or its lights, stand: each one's pose into the plan frame, held and looked up
	// by its identity. One with no pose is not in it.
	using Poses = std::map<core::Uuid, math::RigidTransformd>;

	// `id`'s pose in `poses`, or null.
	const math::RigidTransformd* findPose(const Poses& poses, const core::Uuid& id);

	// A camera of a plan where it stands, and its model: what sees a scene. A realisation's are what its
	// capture renders use and its ground truth records; the visibility map counts a plan's nominal ones.
	struct PosedCamera
	{
		core::Uuid id;
		std::string name;
		camera::CameraModel model;
		// Camera-frame coordinates (X right, Y down, Z forward) into the plan frame.
		math::RigidTransformd planFromCamera;
	};

	// One physical build of a rig plan (CONTEXT.md, "Realisation"). It holds that rig plan, as realise()
	// read it, so whatever draws or measures a build reads the plan it is a build of and no other.
	struct Realisation
	{
		RigPlan plan;
		Poses mounts;					  // each mount's frame: plan-frame axes, turned by its yaw
		std::vector<PosedCamera> cameras; // in the rig plan's order
		Poses lights;					  // camera-frame axes: Z is the direction it shines; the plan's, as lights have no tolerances
	};

	enum class RealisationProblem
	{
		InvalidPlan,		  // the rig plan has a problem (check()); the detail is its diagnostic
		InvalidRealisedModel, // a camera's draws make no camera model
	};

	struct RealisationDiagnostic
	{
		RealisationProblem problem;
		std::string detail; // which camera and why, for a person
	};

	// The outcome of realise(): a realisation, or every reason there is none.
	struct RealisationResult
	{
		std::optional<Realisation> realisation;
		std::vector<RealisationDiagnostic> diagnostics; // empty exactly when `realisation` is set
	};

	// Draw every tolerance in `plan` once, under its scales. At scales of 0 this is the nominal rig
	// plan exactly: every camera's model is its specification's nominal model, every pose the planned
	// one. A camera whose draws make no camera model refuses the whole realisation, naming the camera,
	// and is never drawn again: a quiet redraw would bias the build toward the valid part of the band.
	//
	// Per camera, with s the intrinsic scale and u its draw for each key:
	//   * focalLength: fx and fy times (1 + s u tolerance);
	//   * principalPoint.x / .y: cx / cy plus s u (tolerance / pitch) pixels;
	//   * distortion: every coefficient times (1 + s u tolerance).
	// Per mount and placement, under the installation scale: position.x / .y (and .z for a fixed
	// point) and yaw on a mount; offset.x / .y / .z, pan, tilt and roll on a placement.
	RealisationResult realise(const RigPlan& plan);

	// A placed camera's or light's pose in its mount's frame: its mounting point at `offset`, aimed by
	// `aim` (see Aim), camera-frame axes. Exposed so a test can hold the aim convention to a hand-placed
	// camera, and the viewport can draw a plan's nominal poses without a realisation.
	math::RigidTransformd mountFromPlacement(const math::Vec3d& offset, const Aim& aim);

	// The aim that turns a placement by `rotation` (camera-frame axes into its mount's, as
	// mountFromPlacement's rotation is): its inverse, for an editor whose gizmo hands back a rotation.
	// The tilt comes back within [-90, 90] degrees and the pan and roll within (-180, 180]. At a tilt of
	// exactly +-90 degrees the pan and the roll turn about one axis, so the roll is 0 and the pan carries
	// both. mountFromPlacement(offset, aimOf(r)) has rotation r, within rounding.
	Aim aimOf(const math::Quatd& rotation);

	// A rig plan as it was meant, object by object (CONTEXT.md, "Viewport"): what an editor draws. Each
	// mount's, camera's and light's planned pose, and each camera's nominal model, as a Realisation holds a
	// build's. Each is there wherever its own data allows, exactly where realise() puts it at scales of 0,
	// and missing otherwise, for a reason check() reports: about that object, about the mount it is on,
	// or, for a model, about its specification. So a plan with a mistake in it still draws everything
	// else, where realise() refuses any plan check() does not accept. Of two mounts, two cameras or
	// two lights that share an identity, which check() refuses, one is held: the first with a pose, or, for
	// cameras of which none has one, the first.
	struct NominalLayout
	{
		struct Camera
		{
			core::Uuid id;
			std::string name;
			// Camera-frame coordinates into the plan frame, at its optical centre; at its mounting point when
			// no sensor specification says where the optical centre is. Missing when its mount has no pose or
			// its placement is not finite.
			std::optional<math::RigidTransformd> planFromCamera;
			std::optional<camera::CameraModel> model; // its specification's nominal model, where it makes one
		};

		Poses mounts;				 // every mount whose position and yaw are finite
		std::vector<Camera> cameras; // every camera, one an identity, in the rig plan's order
		Poses lights;				 // every light whose mount has a pose and whose placement is finite
	};

	NominalLayout nominalLayout(const RigPlan& plan);

	// The camera `id` names in `layout`, or null.
	const NominalLayout::Camera* findCamera(const NominalLayout& layout, const core::Uuid& id);
} // namespace lain::rigplan
