// A board mover in a rig plan's render scene, drawn by a stand-in board renderer: its own executable,
// since a renderer registry only grows and test_scene.cpp's must have none. The sheet's geometry is held
// to the board frame on the CPU, and its plain back on the device (SKIPs where there is none). A ray
// through the board meets it at its frame and the room behind it in the still scene. And a moving
// board's frames share every other mesh and texture by pointer, which is what lets a renderer keep them
// (lain::render's own tests hold it to that).

#include <lain/camera/board/rendering.h>
#include <lain/camera/projection.h>
#include <lain/render/renderer.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/rendered.h>
#include <lain/render/testing/testscene.h>
#include <lain/rigplan/mover.h>
#include <lain/rigplan/scene/sceneassets.h>
#include <lain/rigplan/testing/scenecast.h>
#include <lain/rigplan/testing/standinboard.h>
#include <lain/rigplan/testing/testplan.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <optional>
#include <string>

using namespace lain;
using namespace lain::rigplan;

static RigPlan planWithBoard()
{
	RigPlan plan = testplan::plan();
	plan.boards.push_back(testplan::board());
	return plan;
}

// A board's printed sheet as a scene draws it: its print faces along the board frame's -Z, toward a camera
// in front of it, and its back along +Z.
struct Sheet
{
	const render::Instance* print = nullptr;
	const render::Instance* back = nullptr;
};

// The one board's sheet in `scene`, which must outlive it.
static Sheet sheetIn(const SceneResult& scene)
{
	Sheet sheet;
	for (const SceneInstance& drawn : scene.instances)
	{
		if (drawn.owner.object != SceneObject::Board)
			continue;
		REQUIRE(drawn.owner.id == testplan::boardId);
		const render::Instance*& side = drawn.instance.mesh->normals[0].z < 0 ? sheet.print : sheet.back;
		REQUIRE_FALSE(side);
		side = &drawn.instance;
	}
	REQUIRE(sheet.print);
	REQUIRE(sheet.back);
	return sheet;
}

TEST_CASE("a board's sheet spans its raster, with the squares where the board frame puts them", "[rigplan][scene][mover]")
{
	registerStandIn();
	const RigPlan plan = planWithBoard();
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	const SceneResult scene = assets.renderScene(plan, 0);
	const Sheet sheet = sheetIn(scene);

	// 24 mm squares at 100 pixels each, and a 10 mm margin to the nearest pixel: 41.67, so 42.
	const double perMetre = 100 / 0.024;
	const std::shared_ptr<const image::Image> raster = sheet.print->materials[0].texture;
	REQUIRE(raster);
	REQUIRE(raster->width() == 7 * 100 + 2 * 42);
	REQUIRE(raster->height() == 5 * 100 + 2 * 42);
	REQUIRE(raster->colorSpace() == image::ColorSpace::sRGB);
	REQUIRE(raster->pixelFormat() == image::PixelFormat::RGBA8); // stored as the device keeps it

	// The print's corners are the raster's outer edges in the board frame, facing a camera in front.
	const mesh::Mesh& print = *sheet.print->mesh;
	REQUIRE(print.positions.size() == 4);
	const double x0 = -42 / perMetre, x1 = (784 - 42) / perMetre;
	const double y0 = -42 / perMetre, y1 = (584 - 42) / perMetre;
	CHECK(print.positions[0].x == Catch::Approx(x0).margin(1e-7));
	CHECK(print.positions[0].y == Catch::Approx(y0).margin(1e-7));
	CHECK(print.positions[2].x == Catch::Approx(x1).margin(1e-7));
	CHECK(print.positions[2].y == Catch::Approx(y1).margin(1e-7));
	CHECK(print.positions[0].z == 0.0f);
	CHECK(print.normals[0] == math::Vec3f{0.0f, 0.0f, -1.0f});

	// A corner of the squares, mapped through the print's coordinates, lands on the raster pixel boundary
	// that draws it: corner (i, j) of the squares at pixel (42 + 100 i, 42 + 100 j), with the raster's top
	// row at v = 1.
	const camera::board::Specification specification = *specificationOf(plan.boards[0]);
	for (std::uint32_t id = 0; id < specification.pattern().cornerCount(); ++id)
	{
		const math::Vec3d at = *specification.cornerPosition(id);
		const double u = (at.x - print.positions[0].x) / (print.positions[2].x - print.positions[0].x);
		const double v = (at.y - print.positions[0].y) / (print.positions[2].y - print.positions[0].y);
		const double expectedU = (42 + 100 * (at.x / 0.024)) / 784.0;
		const double expectedV = (42 + 100 * (at.y / 0.024)) / 584.0;
		REQUIRE(u == Catch::Approx(expectedU).margin(1e-6));
		REQUIRE(v == Catch::Approx(expectedV).margin(1e-6));
		REQUIRE(print.uvs[0] == math::Vec2f{0.0f, 1.0f}); // (x0, y0) is the raster's top-left
	}

	// The back is the same rectangle, plain, its backing behind the print and facing the other way.
	const mesh::Mesh& back = *sheet.back->mesh;
	CHECK(back.positions[0].z == Catch::Approx(0.003));
	CHECK(back.normals[0] == math::Vec3f{0.0f, 0.0f, 1.0f});
}

TEST_CASE("a board follows its path through the frames of a scene", "[rigplan][scene][mover]")
{
	registerStandIn();
	const RigPlan plan = planWithBoard();
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	const SceneResult first = assets.renderScene(*realised.realisation, 0);
	const Sheet drawn = sheetIn(first);
	// The stand-in's raster: a white margin of 42 pixels, then black.
	const std::shared_ptr<const image::Image> raster = drawn.print->materials[0].texture;
	REQUIRE(raster);
	REQUIRE(raster->width() == 784);
	CHECK(raster->data()[0] == 255);
	CHECK(raster->data()[(std::size_t(42) * 784 + 42) * 4] == 0);
	for (std::size_t frame : {std::size_t{0}, std::size_t{6}, std::size_t{23}})
	{
		const SceneResult scene = assets.renderScene(*realised.realisation, frame);
		REQUIRE(scene.problems.empty());
		// The board's print and back, the same meshes at every frame, are both placed by planFromBoard.
		const Sheet sheet = sheetIn(scene);
		CHECK(sheet.print->mesh == drawn.print->mesh);
		CHECK(sheet.back->mesh == drawn.back->mesh);
		const math::Mat4d expected = planFromBoard(plan.boards[0], frame).matrix();
		CHECK(sheet.print->worldFromMesh == expected);
		CHECK(sheet.back->worldFromMesh == expected);
		// The print shows the raster on white; the back is plain white.
		const render::Material& print = sheet.print->materials[0];
		const render::Material& back = sheet.back->materials[0];
		CHECK(print.texture == raster);
		CHECK(print.diffuse == image::ColorRGBf{1.0f, 1.0f, 1.0f});
		CHECK_FALSE(back.texture);
		CHECK(back.diffuse == image::ColorRGBf{1.0f, 1.0f, 1.0f});
	}
}

TEST_CASE("a board the renderer will not draw is named", "[rigplan][scene][mover]")
{
	registerStandIn();
	StandInBoard::fail = true;
	const RigPlan plan = planWithBoard();
	const SceneAssets assets = SceneAssets::load(plan);
	StandInBoard::fail = false;
	REQUIRE(assets.problems().size() == 1);
	CHECK(assets.problems()[0].find("board 'charuco'") != std::string::npos);
	const SceneResult scene = assets.renderScene(plan, 0);
	REQUIRE(scene.problems.size() == 1);
	CHECK(scene.problems[0] == "board 'charuco': the assets hold no drawing of it");
	CHECK(std::none_of(scene.instances.begin(), scene.instances.end(), [](const SceneInstance& drawn)
					   { return drawn.owner.object == SceneObject::Board; }));
}

TEST_CASE("a ray through the board meets it at its frame, and the wall behind it in the still scene", "[rigplan][scene][mover][cast]")
{
	registerStandIn();
	RigPlan plan = planWithBoard();
	Room room;
	room.centre = {0.0, 1.0};
	room.size = {10.0, 8.0, 3.2}; // its north wall at y = 5, a metre behind the board's first key
	plan.room = room;
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());

	// The pixel where cam0 sees the centre of the board's squares at frame 0, 0.875 m in front of it.
	const RealisedCamera& cam0 = realised.realisation->cameras[0];
	const math::Vec3d centre = plan.boards[0].path.keys[0].position;
	const math::Vec3d inCamera = cam0.planFromCamera.inverse().apply(centre);
	const camera::Projection<double> seen = camera::project(cam0.model, inCamera.x, inCamera.y, inCamera.z);
	REQUIRE(seen.ok());
	const math::Vec2d pixel{seen.u, seen.v};

	const SceneResult atFrame = assets.renderScene(*realised.realisation, 0);
	REQUIRE(atFrame.problems.empty());
	const std::optional<rigplan::testing::SceneHit> board = rigplan::testing::cast(atFrame, cam0, pixel);
	REQUIRE(board);
	CHECK(board->owner.object == SceneObject::Board);
	CHECK(board->owner.id == testplan::boardId);
	CHECK(math::distance(board->point, centre) < 1e-6);

	// What a feature recorded there would be if it were the room's: the wall, the board left out.
	const SceneResult still = assets.staticScene(*realised.realisation);
	REQUIRE(still.problems.empty());
	const std::optional<rigplan::testing::SceneHit> behind = rigplan::testing::cast(still, cam0, pixel);
	REQUIRE(behind);
	CHECK(behind->owner.object == SceneObject::Room);
	CHECK(behind->point.y == Catch::Approx(5.0).margin(1e-9));
}

TEST_CASE("a camera behind a board sees its plain back, not its pattern", "[rigplan][scene][mover][gpu]")
{
	registerStandIn();
	acm::Device& device = render::testing::device();
	render::Renderer renderer(device);

	// A board whose squares are all black, at rest 2 m along +Y, between two bulbs.
	RigPlan plan;
	BoardMover board = testplan::board();
	board.path.keys = {{0, {0.0, 2.0, 1.5}, Aim{}}};
	plan.boards.push_back(board);
	LightSpecification bulb;
	bulb.name = "bulb";
	plan.specifications.lights.push_back(bulb);
	for (const double y : {1.0, 3.0})
	{
		Mount hook;
		hook.id = core::Uuid::generate();
		hook.name = "hook";
		hook.kind = FixedPoint{{0.0, y, 1.5}};
		plan.mounts.push_back(hook);
		PlacedLight light;
		light.id = core::Uuid::generate();
		light.name = "bulb";
		light.light = "bulb";
		light.mount = hook.id;
		plan.lights.push_back(light);
	}
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	const SceneResult scene = assets.renderScene(*realised.realisation, 0);
	REQUIRE(scene.problems.empty());
	// The squares' centre, seen from a metre in front (a camera at rest) and from a metre behind (turned
	// round). The renderer lights both sides of a surface, so only the back keeps the print out of view.
	const auto centreFrom = [&](double y, double pan)
	{
		render::Camera view = render::testing::pinhole(33, 33, 200.0, 16.0, 16.0);
		view.worldFromCamera = mountFromPlacement({0.0, y, 1.5}, Aim{pan, 0.0, 0.0});
		return render::testing::pixel(render::testing::rendered(device, renderer, scene.scene(), view), 16, 16).r;
	};
	CHECK(centreFrom(1.0, 0.0) < 1e-3);	  // the black print
	CHECK(centreFrom(3.0, 180.0) > 0.5f); // the white back, a metre from its bulb
}

// The test plan in a room, with a procedural plane and the board moving across it: everything but the
// board stands still from one frame to the next.
static RigPlan movingInARoom()
{
	RigPlan plan = planWithBoard();
	Room room;
	room.size = {10.0, 8.0, 3.2};
	room.ceiling.present = false;
	plan.room = room;
	Plane patch;
	patch.id = testplan::partitionId;
	patch.name = "patch";
	patch.centre = {2.0, 5.0, 1.2};
	patch.size = {1.0, 1.0};
	patch.material.surface = image::ProceduralTexture{5, 0.05};
	plan.planes.push_back(patch);
	return plan;
}

TEST_CASE("two frames of a rig plan's scene share every mesh and texture", "[rigplan][scene][mover]")
{
	registerStandIn();
	const RigPlan plan = movingInARoom();
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	const SceneResult first = assets.renderScene(*realised.realisation, 0);
	const SceneResult later = assets.renderScene(*realised.realisation, 6);
	REQUIRE(first.problems.empty());
	REQUIRE(later.problems.empty());
	REQUIRE(later.instances.size() == first.instances.size());
	// The same meshes and textures, by pointer, and what moved is only the board.
	const Sheet sheet = sheetIn(first);
	for (std::size_t i = 0; i < first.instances.size(); ++i)
	{
		const render::Instance& was = first.instances[i].instance;
		const render::Instance& now = later.instances[i].instance;
		CHECK(now.mesh == was.mesh);
		REQUIRE(now.materials.size() == was.materials.size());
		for (std::size_t m = 0; m < was.materials.size(); ++m)
			CHECK(now.materials[m].texture == was.materials[m].texture); // by its pointer
		const bool board = &was == sheet.print || &was == sheet.back;
		CHECK((was.worldFromMesh == now.worldFromMesh) != board);
	}
}

TEST_CASE("a frame drawn after another shows what it shows alone", "[rigplan][scene][mover][gpu]")
{
	registerStandIn();
	acm::Device& device = render::testing::device();
	render::Renderer renderer(device);
	const RigPlan plan = movingInARoom();
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());

	// cam0 sees frame 0, then frame 6, whose meshes and textures the renderer then holds already; and a
	// renderer that draws frame 6 alone, holding nothing, shows the same.
	render::Camera view = render::testing::pinhole(64, 36, 50.0, 31.5, 17.5);
	view.worldFromCamera = realised.realisation->cameras[0].planFromCamera;
	const image::Image first = render::testing::rendered(device, renderer, assets.renderScene(*realised.realisation, 0).scene(), view);
	const render::Scene later = assets.renderScene(*realised.realisation, 6).scene();
	const image::Image followed = render::testing::rendered(device, renderer, later, view);
	render::Renderer fresh(device);
	const image::Image alone = render::testing::rendered(device, fresh, later, view);
	CHECK(std::memcmp(followed.data(), alone.data(), alone.byteSize()) == 0);
	CHECK(std::memcmp(followed.data(), first.data(), first.byteSize()) != 0); // the board moved
}

TEST_CASE("a board whose drawing changed is drawn again, and one that only moved is not", "[rigplan][scene][mover]")
{
	registerStandIn();
	RigPlan plan = planWithBoard();
	SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	REQUIRE(assets.missing(plan).empty());
	const auto rasterNow = [&]
	{
		const SceneResult scene = assets.renderScene(plan, 0);
		return sheetIn(scene).print->materials[0].texture;
	};
	const std::shared_ptr<const image::Image> first = rasterNow();
	REQUIRE(first);

	// Moved, and its identity's text changed: neither is part of its drawing.
	plan.boards[0].path.keys[0].position.x += 0.5;
	plan.boards[0].instance.identity = "board-2";
	CHECK(assets.missing(plan).empty());

	// Drawn more finely: drawn again, and shown as it was until it is.
	plan.boards[0].pixelsPerSquare = 50;
	const std::vector<AssetJob> jobs = assets.missing(plan);
	REQUIRE(jobs.size() == 1);
	CHECK(jobs[0].what == "drawing board 'charuco'");
	CHECK(rasterNow() == first);
	assets.keep(jobs[0].run());
	const std::shared_ptr<const image::Image> redrawn = rasterNow();
	REQUIRE(redrawn);
	CHECK(redrawn->width() < first->width());
	CHECK(assets.missing(plan).empty());

	// Taken out of the plan, it is dropped: put back, it is drawn again.
	assets.update(testplan::plan());
	CHECK(assets.missing(plan).size() == 1);
}
