// The Viewport's picking (M15 slice 8d): a click on what the Viewport draws selects it, the nearest thing
// along the ray winning and the room only when nothing else is there. Drawn through the production render
// scene of the nominal layout, as the pane draws it.

#include "document.h"
#include "editorplan.h"
#include "orbit.h"
#include "picking.h"
#include "selection.h"

#include <lain/core/uri.h>
#include <lain/io/mesh/codecs.h>
#include <lain/rigplan/realisation.h>
#include <lain/rigplan/scene/sceneassets.h>
#include <lain/testing/scratch.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
namespace math = lain::math;
namespace rp = lain::rigplan;
using rigplan::Selected;
using rigplan::Selection;

static const lain::camera::ImageGeometry kPane{960, 720};

// The editor's plan, its prop's cube on disk, and the scene the Viewport draws of it at frame 0. Its
// board is not drawn (this executable has no board renderer), so it is picked by its keys.
struct Drawn
{
	rp::RigPlan plan;
	rp::NominalLayout layout;
	rp::SceneResult scene;
};

static Drawn drawn(rp::RigPlan plan)
{
	lain::io::mesh::registerMeshCodecs();
	Drawn d{std::move(plan), {}, {}};
	d.layout = rp::nominalLayout(d.plan);
	const rp::SceneAssets assets = rp::SceneAssets::load(d.plan);
	d.scene = assets.renderScene(d.plan, 0);
	return d;
}

static rp::RigPlan editorPlan()
{
	const fs::path cube = lain::testing::scratchDir() / "picking" / "chair.obj";
	editorplan::writeCube(cube);
	return editorplan::plan(lain::core::Uri::fromPath(cube));
}

// Where `view` puts plan point `p`, in pixels.
static math::Vec2d project(const lain::render::Camera& view, const math::Vec3d& p)
{
	const math::Vec3d c = view.worldFromCamera.inverse().apply(p);
	const lain::camera::Intrinsics& k = view.model.intrinsics();
	return {k.fx * c.x / c.z + k.cx, k.fy * c.y / c.z + k.cy};
}

TEST_CASE("a click on each object's projected centre picks it", "[rigplan][picking]")
{
	const Drawn d = drawn(editorPlan());
	REQUIRE(rp::check(d.plan).empty());
	rigplan::Orbit orbit;
	orbit.target = {0.0, 0.0, 1.0};
	orbit.distance = 9.0;
	orbit.pitchDegrees = 35.0;
	const lain::render::Camera view = rigplan::viewOf(orbit, kPane);

	struct Case
	{
		std::string what;
		math::Vec3d centre;
		Selection expected;
	};
	const auto cameraCentre = [&](std::size_t i)
	{ return d.layout.cameras[i].planFromCamera->translation(); };
	const std::vector<Case> cases{
		{"the pole", {-2.0, 0.0, 1.0}, Selection::object(Selected::Mount, editorplan::poleId)},
		{"cam1", cameraCentre(0), Selection::object(Selected::Camera, editorplan::cam1Id)},
		{"cam2", cameraCentre(1), Selection::object(Selected::Camera, editorplan::cam2Id)},
		{"the fixed point", d.layout.mounts.at(editorplan::bracketId).translation(), Selection::object(Selected::Mount, editorplan::bracketId)},
		{"the spot", d.layout.lights.at(editorplan::lightId).translation(), Selection::object(Selected::Light, editorplan::lightId)},
		{"the plane", d.plan.planes[0].centre, Selection::object(Selected::Plane, editorplan::planeId)},
		{"the box", d.plan.boxes[0].centre, Selection::object(Selected::Box, editorplan::boxId)},
		{"the prop", d.plan.props[0].position + math::Vec3d{0.0, 0.0, 0.2}, Selection::object(Selected::Prop, editorplan::propId)},
		{"the board's first key", d.plan.boards[0].path.keys[0].position, Selection::keyOf(editorplan::boardId, 0)},
		{"the board's second key", d.plan.boards[0].path.keys[1].position, Selection::keyOf(editorplan::boardId, 1)},
		{"the floor", {3.5, 2.5, 0.0}, Selection::room()},
	};
	for (const Case& c : cases)
	{
		const Selection picked = rigplan::pick(d.plan, d.layout, d.scene, view.ray(project(view, c.centre)));
		INFO(c.what << ": picked kind " << int(picked.kind) << " " << picked.id.toString());
		CHECK(picked == c.expected);
	}

	// Each is found in the layout by its identity: in another order, and short of the pole, whose cameras
	// keep their own poses, the same clicks pick the same.
	rp::NominalLayout shuffled = d.layout;
	std::reverse(shuffled.cameras.begin(), shuffled.cameras.end());
	shuffled.mounts.erase(editorplan::poleId);
	for (const Case& c : cases)
	{
		INFO(c.what);
		CHECK(rigplan::pick(d.plan, shuffled, d.scene, view.ray(project(view, c.centre))) == c.expected);
	}

	// What the layout has no pose for is not there to click, and the rest is.
	rp::NominalLayout lacking = d.layout;
	lacking.cameras.erase(lacking.cameras.begin());
	lacking.lights.clear();
	lacking.mounts.erase(editorplan::bracketId);
	for (const Case& c : cases)
	{
		const bool gone = c.what == "cam1" || c.what == "the spot" || c.what == "the fixed point";
		INFO(c.what);
		CHECK((rigplan::pick(d.plan, lacking, d.scene, view.ray(project(view, c.centre))) == c.expected) == !gone);
	}

	// A camera that shares its identity with one listed first, on no mount, is still there to click.
	rp::RigPlan shared = d.plan;
	shared.cameras.insert(shared.cameras.begin(), shared.cameras.front());
	shared.cameras.front().mount = editorplan::id("dead");
	CHECK(rigplan::pick(shared, rp::nominalLayout(shared), d.scene, view.ray(project(view, cameraCentre(0)))) ==
		  Selection::object(Selected::Camera, editorplan::cam1Id));

	// Looking away from the room, there is nothing to pick.
	CHECK(rigplan::pick(d.plan, d.layout, d.scene, lain::math::Ray3d{view.worldFromCamera.translation(), {0.0, -1.0, 0.0}}) == Selection::nothing());
}

TEST_CASE("a camera in front of a wall wins over the wall", "[rigplan][picking]")
{
	// A plane standing just behind cam1's body, square to it, and a click looking back at the camera from
	// in front of it: the camera is nearer.
	rp::RigPlan plan = editorPlan();
	const rp::NominalLayout layout = rp::nominalLayout(plan);
	const math::RigidTransformd cam1 = *layout.cameras[0].planFromCamera;
	const math::Vec3d forward = cam1.rotate({0.0, 0.0, 1.0});
	rp::Plane wall;
	wall.id = editorplan::id("e009");
	wall.name = "wall";
	wall.centre = cam1.translation() - forward * 0.07; // its body reaches 0.05 behind its optical centre
	wall.aim = rp::aimOf(cam1.rotation());
	plan.planes.push_back(wall);
	const lain::math::Ray3d look{cam1.translation() + forward * 2.0, -forward};

	const Drawn d = drawn(plan);
	CHECK(rigplan::pick(d.plan, d.layout, d.scene, look) == Selection::object(Selected::Camera, editorplan::cam1Id));

	// Without the camera, the same click is the wall's: so the wall is on the ray.
	rp::RigPlan bare = plan;
	bare.cameras.erase(bare.cameras.begin());
	const Drawn without = drawn(bare);
	CHECK(rigplan::pick(without.plan, without.layout, without.scene, look) == Selection::object(Selected::Plane, wall.id));
}

TEST_CASE("the ray through a pixel is the pinhole's", "[rigplan][picking]")
{
	rigplan::Orbit orbit;
	orbit.yawDegrees = 60;
	const lain::render::Camera view = rigplan::viewOf(orbit, kPane);
	const math::Vec3d point{1.5, -0.5, 2.0};
	const lain::math::Ray3d ray = view.ray(project(view, point));
	CHECK(math::length(ray.direction) == Catch::Approx(1.0));
	const math::Vec3d toPoint = point - ray.origin;
	CHECK(math::length(toPoint - ray.direction * math::dot(toPoint, ray.direction)) < 1e-9);
}
