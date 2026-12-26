// Unit: a rig plan's assets as an editor keeps them (M15 sub-slice 8c). The work is jobs that run on any
// thread; what a plan lacks, and only that, is asked for; a failure is not retried while the plan asks
// for the same thing; a mesh is kept while the plan still says what it was made from, and never drawn
// once it does not; a scene says which object of the plan each instance draws, and draws a surface waiting
// on its asset grey.

#include <lain/io/image/codecs.h>
#include <lain/io/image/load.h>
#include <lain/io/image/reader.h>
#include <lain/io/image/save.h>
#include <lain/io/mesh/codecs.h>
#include <lain/io/mesh/load.h>
#include <lain/rigplan/scene/sceneassets.h>
#include <lain/rigplan/testing/testplan.h>
#include <lain/testing/scratch.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace lain;
using namespace lain::rigplan;
namespace fs = std::filesystem;

static void write(const fs::path& path, const std::string& text)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << text;
}

// A small sRGB picture of one grey.
static core::Uri picture(const fs::path& path, std::uint8_t grey)
{
	io::image::registerImageCodecs();
	if (!io::image::readerRegistry().contains("png"))
		SKIP("this build has no PNG codec");
	image::Image pixels(2, 2, image::PixelFormat::RGB8, image::ColorSpace::sRGB);
	std::fill(pixels.data(), pixels.data() + pixels.byteSize(), grey);
	fs::create_directories(path.parent_path());
	REQUIRE(io::image::save(core::Uri::fromPath(path), pixels));
	return core::Uri::fromPath(path);
}

// A one-triangle OBJ whose first vertex is at x = `first`, so which file was read shows.
static core::Uri triangle(const fs::path& path, int first)
{
	io::mesh::registerMeshCodecs();
	if (!io::mesh::readerRegistry().contains("obj"))
		SKIP("this build has no OBJ codec");
	write(path, "v " + std::to_string(first) + " 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
	return core::Uri::fromPath(path);
}

// The test plan in a room of procedural surfaces, with a plane and a box of the default flat colour:
// nothing to read from disk, and nothing but the room to bake.
static RigPlan furnishedInMemory()
{
	RigPlan plan = testplan::plan();
	Room room;
	room.size = {6.0, 5.0, 3.0};
	for (RoomSurface* surface : {&room.floor, &room.ceiling, &room.north, &room.south, &room.east, &room.west})
		surface->material.surface = image::ProceduralTexture{11, 0.25};
	plan.room = room;
	Plane partition;
	partition.id = testplan::partitionId;
	partition.name = "partition";
	partition.centre = {1.0, 2.0, 1.0};
	plan.planes.push_back(partition);
	Box crate;
	crate.id = testplan::crateId;
	crate.name = "crate";
	plan.boxes.push_back(crate);
	return plan;
}

static SceneResult nominalScene(const RigPlan& plan, const SceneAssets& assets)
{
	return assets.renderScene(plan, 0);
}

static bool samePixels(const image::Image& a, const image::Image& b)
{
	return a.width() == b.width() && a.height() == b.height() && a.pixelFormat() == b.pixelFormat() && a.byteSize() == b.byteSize() &&
		   std::memcmp(a.data(), b.data(), a.byteSize()) == 0;
}

// What each job is, for a person, in alphabetical order.
static std::vector<std::string> whatOf(const std::vector<AssetJob>& jobs)
{
	std::vector<std::string> what;
	for (const AssetJob& job : jobs)
		what.push_back(job.what);
	std::sort(what.begin(), what.end());
	return what;
}

// The meshes `scene` draws of the plan's objects of one kind, in drawing order.
static std::vector<std::shared_ptr<const mesh::Mesh>> meshesOf(const SceneResult& scene, SceneObject object)
{
	std::vector<std::shared_ptr<const mesh::Mesh>> meshes;
	for (const SceneInstance& drawn : scene.instances)
	{
		if (drawn.owner.object == object)
			meshes.push_back(drawn.instance.mesh);
	}
	return meshes;
}

TEST_CASE("every instance of a scene says which object of the plan it draws", "[rigplan][scene][assets]")
{
	const RigPlan plan = furnishedInMemory();
	const SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	const SceneResult scene = nominalScene(plan, assets);
	REQUIRE(scene.problems.empty());
	REQUIRE(scene.instances.size() == scene.instances.size());

	// The room's six surfaces, the plane, the box's six faces, then the pole, in renderScene's order.
	std::vector<SceneOwner> expected(6, SceneOwner{SceneObject::Room, core::Uuid{}});
	expected.push_back({SceneObject::Plane, testplan::partitionId});
	for (int face = 0; face < 6; ++face)
		expected.push_back({SceneObject::Box, testplan::crateId});
	expected.push_back({SceneObject::Pole, testplan::poleId});
	REQUIRE(scene.instances.size() == expected.size());
	for (std::size_t i = 0; i < expected.size(); ++i)
	{
		INFO("instance " << i);
		CHECK(scene.instances[i].owner.object == expected[i].object);
		CHECK(scene.instances[i].owner.id == expected[i].id);
	}
}

TEST_CASE("a plan's assets made on several threads in another order are the ones SceneAssets::load makes", "[rigplan][scene][assets]")
{
	const fs::path folder = testing::scratchPath("threaded");
	RigPlan plan = furnishedInMemory();
	plan.room->north.material.surface = ImageTexture{picture(folder / "north.png", 90), {1.0, 1.0}};
	plan.planes[0].material.surface = ImageTexture{picture(folder / "plane.png", 160), {1.0, 1.0}};
	Prop prop;
	prop.id = testplan::walkerId;
	prop.name = "stool";
	prop.mesh = triangle(folder / "stool.obj", 7);
	plan.props.push_back(prop);
	REQUIRE(check(plan).empty());

	const SceneAssets serial = SceneAssets::load(plan);
	REQUIRE(serial.problems().empty());

	SceneAssets threaded;
	threaded.update(plan);
	int rounds = 0;
	for (std::vector<AssetJob> jobs = threaded.missing(plan); !jobs.empty(); jobs = threaded.missing(plan))
	{
		std::vector<AssetOutcome> outcomes(jobs.size());
		std::vector<std::thread> threads;
		for (std::size_t i = 0; i < jobs.size(); ++i)
			threads.emplace_back([&, i]
								 { outcomes[i] = jobs[i].run(); });
		for (std::thread& thread : threads)
			thread.join();
		for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it) // kept in the other order
			threaded.keep(std::move(*it));
		REQUIRE(++rounds < 4);
	}

	CHECK(threaded.problems().empty());
	CHECK(threaded.missing(plan).empty()); // the prop's mesh was made from what the plan says, as every other
	const SceneResult expected = nominalScene(plan, serial);
	const SceneResult scene = nominalScene(plan, threaded);
	REQUIRE(expected.problems.empty());
	REQUIRE(scene.problems.empty());
	REQUIRE(scene.instances.size() == expected.instances.size());
	std::size_t textured = 0;
	for (std::size_t i = 0; i < expected.instances.size(); ++i)
	{
		INFO("instance " << i);
		const render::Instance& one = scene.instances[i].instance;
		const render::Instance& other = expected.instances[i].instance;
		CHECK(one.mesh->positions == other.mesh->positions);
		CHECK(one.mesh->uvs == other.mesh->uvs);
		REQUIRE(one.materials.size() == other.materials.size());
		for (std::size_t m = 0; m < other.materials.size(); ++m)
		{
			REQUIRE(bool(one.materials[m].texture) == bool(other.materials[m].texture));
			if (!other.materials[m].texture)
				continue;
			CHECK(samePixels(*one.materials[m].texture, *other.materials[m].texture));
			++textured;
		}
	}
	CHECK(textured == 7); // five bakes and two pictures
	const std::vector<std::shared_ptr<const mesh::Mesh>> stool = meshesOf(scene, SceneObject::Prop);
	REQUIRE(stool.size() == 1);
	CHECK(stool[0]->positions[0].x == 7.0f);
}

TEST_CASE("after a room is resized, only its resized surfaces are baked again", "[rigplan][scene][assets]")
{
	RigPlan plan = furnishedInMemory();
	SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());
	REQUIRE(assets.missing(plan).empty());
	const RigPlan before = plan;
	std::set<std::shared_ptr<const image::Image>> bakes;
	for (const SceneInstance& drawn : nominalScene(plan, assets).instances)
	{
		if (drawn.instance.materials[0].texture)
			bakes.insert(drawn.instance.materials[0].texture);
	}
	REQUIRE(bakes.size() == 6); // the room's surfaces: the plane and the box are flat colours

	// Wider: the floor, the ceiling and the north and south walls change their extent; the east and west
	// walls do not.
	plan.room->size.x = 7.0;
	const std::vector<std::string> resized = {"baking the room's ceiling", "baking the room's floor", "baking the room's north wall",
											  "baking the room's south wall"};
	CHECK(whatOf(assets.missing(plan)) == resized);
	CHECK(assets.missing(before).empty()); // nothing is dropped by asking
	assets.update(plan);
	CHECK(whatOf(assets.missing(plan)) == resized);

	// While the four bake, those surfaces are waiting, and are drawn grey; the rest keep theirs.
	const SceneResult waiting = nominalScene(plan, assets);
	CHECK(waiting.problems.size() == 4);
	CHECK(waiting.instances.size() == 6 + 1 + 6 + 1);
	// The old four went, unwanted, so the room as it was would bake them again; the east and west walls'
	// stayed.
	CHECK(whatOf(assets.missing(before)) == resized);
}

TEST_CASE("a surface or a pole edited since the assets were updated is named, and never drawn as it was", "[rigplan][scene][assets]")
{
	const RigPlan plan = furnishedInMemory();
	SceneAssets assets;
	assets.update(plan);
	REQUIRE(meshesOf(nominalScene(plan, assets), SceneObject::Room).size() == 6);
	const RealisationResult realised = realise(plan);
	REQUIRE(realised.realisation);

	const auto noMesh = [](const SceneResult& scene)
	{
		std::vector<std::string> owners;
		for (const std::string& problem : scene.problems)
		{
			const std::size_t at = problem.find(": the assets hold no mesh for it");
			if (at != std::string::npos)
				owners.push_back(problem.substr(0, at));
		}
		return owners;
	};

	// Higher: the floor stands where it did, and nothing else of the room does.
	RigPlan higher = plan;
	higher.room->size.z = 4.0;
	const std::vector<std::string> moved = {"the room's ceiling", "the room's north wall", "the room's south wall", "the room's east wall",
											"the room's west wall"};
	Realisation build = *realised.realisation;
	build.plan = higher;
	for (const SceneResult& scene : {assets.renderScene(higher, 0), assets.staticScene(higher), assets.renderScene(build, 0), assets.staticScene(build)})
	{
		CHECK(noMesh(scene) == moved);
		CHECK(meshesOf(scene, SceneObject::Room).size() == 1);
		CHECK(meshesOf(scene, SceneObject::Box).size() == 6);
		CHECK(meshesOf(scene, SceneObject::Pole).size() == 1);
	}

	// A surface of the same place and size whose picture is laid out otherwise: its mesh holds the layout.
	RigPlan tiled = plan;
	tiled.planes[0].material.surface = ImageTexture{core::Uri{"/absent.png"}, {0.5, 0.5}};
	CHECK(noMesh(nominalScene(tiled, assets)) == std::vector<std::string>{"plane 'partition'"});
	assets.update(tiled);
	CHECK(noMesh(nominalScene(tiled, assets)).empty());
	std::get<ImageTexture>(tiled.planes[0].material.surface).tile.x = 0.25;
	CHECK(noMesh(nominalScene(tiled, assets)) == std::vector<std::string>{"plane 'partition'"});

	// A pole of another height, or another diameter.
	for (const Pole& other : {Pole{{2.0, 3.0}, 3.0, 0.05}, Pole{{2.0, 3.0}, 2.5, 0.08}})
	{
		assets.update(plan);
		RigPlan edited = plan;
		edited.mounts[0].kind = other;
		const SceneResult stale = nominalScene(edited, assets);
		CHECK(noMesh(stale) == std::vector<std::string>{"pole 'north pole'"});
		CHECK(meshesOf(stale, SceneObject::Pole).empty());
		assets.update(edited);
		const SceneResult scene = nominalScene(edited, assets);
		CHECK(noMesh(scene).empty());
		const std::vector<std::shared_ptr<const mesh::Mesh>> poles = meshesOf(scene, SceneObject::Pole);
		REQUIRE(poles.size() == 1);
		CHECK(poles[0]->positions[1].x == float(other.diameter / 2)); // its first side's top
		CHECK(poles[0]->positions[1].z == float(other.height));
	}
}

TEST_CASE("an update keeps the mesh of every surface and pole the edit did not touch", "[rigplan][scene][assets]")
{
	// A renderer finds its copy of a mesh by its pointer, so one made again would be uploaded again.
	RigPlan plan = furnishedInMemory();
	SceneAssets assets;
	assets.update(plan);
	const SceneResult first = nominalScene(plan, assets); // held, so no address is handed out again
	const std::vector<std::shared_ptr<const mesh::Mesh>> room = meshesOf(first, SceneObject::Room);
	const std::vector<std::shared_ptr<const mesh::Mesh>> pole = meshesOf(first, SceneObject::Pole);
	REQUIRE(room.size() == 6);
	REQUIRE(pole.size() == 1);

	// A higher room, its floor untouched, and a pole moved: a mount only places its mesh.
	plan.room->size.z = 4.0;
	std::get<Pole>(plan.mounts[0].kind).floor.x += 0.5;
	assets.update(plan);
	const SceneResult higher = nominalScene(plan, assets);
	const std::vector<std::shared_ptr<const mesh::Mesh>> after = meshesOf(higher, SceneObject::Room);
	REQUIRE(after.size() == 6);
	CHECK(after[0] == room[0]);
	for (std::size_t i = 1; i < 6; ++i)
	{
		INFO("surface " << i);
		CHECK(after[i] != room[i]);
	}
	CHECK(meshesOf(higher, SceneObject::Plane) == meshesOf(first, SceneObject::Plane));
	CHECK(meshesOf(higher, SceneObject::Box) == meshesOf(first, SceneObject::Box));
	CHECK(meshesOf(higher, SceneObject::Pole) == pole);

	// What the plan no longer draws is dropped: put back, it is made anew.
	const std::optional<Room> kept = plan.room;
	plan.room.reset();
	assets.update(plan);
	plan.room = kept;
	CHECK(meshesOf(nominalScene(plan, assets), SceneObject::Room).empty());
	assets.update(plan);
	CHECK(meshesOf(nominalScene(plan, assets), SceneObject::Room)[0] != room[0]);
}

TEST_CASE("a surface waiting on its asset is drawn a matte mid grey, never white", "[rigplan][scene][assets]")
{
	const fs::path folder = testing::scratchPath("waiting");
	RigPlan plan = furnishedInMemory();
	plan.room->north.material.surface = ImageTexture{picture(folder / "north.png", 90), {1.0, 1.0}};

	SceneAssets nothing; // the geometry, and no job run yet
	nothing.update(plan);
	const SceneResult scene = nominalScene(plan, nothing);
	CHECK(scene.problems.size() == 6); // five bakes, and the picture
	int awaited = 0;
	for (std::size_t i = 0; i < scene.instances.size(); ++i)
	{
		if (scene.instances[i].owner.object != SceneObject::Room)
			continue; // the plane and the box are flat colours, and a pole is grey whatever its assets hold
		const render::Material& material = scene.instances[i].instance.materials[0];
		INFO("instance " << i);
		CHECK_FALSE(material.texture);
		CHECK(material.diffuse.r == 0.5f);
		CHECK(material.diffuse.g == 0.5f);
		CHECK(material.diffuse.b == 0.5f);
		++awaited;
	}
	CHECK(awaited == 6);
}

TEST_CASE("a job that failed is not tried again until the plan stops asking for it", "[rigplan][scene][assets]")
{
	const fs::path folder = testing::scratchPath("failing");
	RigPlan plan = furnishedInMemory();
	const core::Uri absent = core::Uri::fromPath(folder / "absent.png");
	plan.room->north.material.surface = ImageTexture{absent, {1.0, 1.0}};

	SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().size() == 1);
	CHECK(assets.problems()[0].find("north wall") != std::string::npos);
	CHECK(assets.missing(plan).empty()); // not asked for again

	// Another file: a new job. The old failure stays until the plan is pruned, which forgets it.
	const core::Uri elsewhere = core::Uri::fromPath(folder / "elsewhere.png");
	plan.room->north.material.surface = ImageTexture{elsewhere, {1.0, 1.0}};
	REQUIRE(assets.missing(plan).size() == 1);
	assets.update(plan);
	CHECK(assets.problems().empty());

	// Back to the first file, which now exists: asked for again, and read.
	picture(folder / "absent.png", 40);
	plan.room->north.material.surface = ImageTexture{absent, {1.0, 1.0}};
	const std::vector<AssetJob> jobs = assets.missing(plan);
	REQUIRE(jobs.size() == 1);
	assets.keep(jobs[0].run());
	CHECK(assets.problems().empty());
	const SceneResult scene = nominalScene(plan, assets);
	const std::shared_ptr<const image::Image> read = scene.instances[2].instance.materials[0].texture; // the north wall's
	REQUIRE(read);
	CHECK(read->data()[0] == 40);
}

// Reads no picture: a codec that throws, as one would that ran out of memory.
class ThrowingReader : public io::image::ImageReader
{
public:
	image::Image decode(const memory::Buffer&) const override
	{
		throw std::runtime_error("no room to decode it");
	}
};

TEST_CASE("a job whose work throws made nothing, and says so", "[rigplan][scene][assets]")
{
	io::image::readerRegistry().registerType<ThrowingReader>("throwing");
	const fs::path folder = testing::scratchPath("throwing");
	write(folder / "north.throwing", "a picture");
	const core::Uri unreadable = core::Uri::fromPath(folder / "north.throwing");
	RigPlan plan = furnishedInMemory();
	plan.room->north.material.surface = ImageTexture{unreadable, {1.0, 1.0}};

	// On a thread of its own, where an exception let out would end the program.
	SceneAssets assets;
	assets.update(plan);
	std::vector<AssetJob> jobs = assets.missing(plan);
	REQUIRE(jobs.size() == 6); // the picture, then the other five surfaces' bakes
	REQUIRE(jobs[0].what == "reading " + unreadable.toString());
	AssetOutcome outcome;
	std::thread worker([&]
					   { outcome = jobs[0].run(); });
	worker.join();
	assets.keep(std::move(outcome));
	REQUIRE(assets.problems().size() == 1);
	CHECK(assets.problems()[0] == jobs[0].key + ": no room to decode it");
	CHECK(assets.missing(plan).size() == 5); // not asked for again

	// And the rest of the plan still loads.
	const SceneAssets loaded = SceneAssets::load(plan);
	CHECK(loaded.problems() == assets.problems());
	CHECK(nominalScene(plan, loaded).problems.size() == 1);
}

TEST_CASE("the problems are in the order the jobs were kept", "[rigplan][scene][assets]")
{
	// A plan's pictures before its props before its boards, as they load, and not by what each job is called.
	const fs::path folder = testing::scratchPath("ordered");
	RigPlan plan = testplan::furnished(folder);
	plan.boards.push_back(testplan::board()); // no board renderer is registered here
	const std::vector<std::string> problems = SceneAssets::load(plan).problems();
	REQUIRE(problems.size() == 3);
	CHECK(problems[0].find("the room's north wall") == 0);
	CHECK(problems[1].find("prop 'walker'") == 0);
	CHECK(problems[2].find("board 'charuco'") == 0);
}

TEST_CASE("a prop whose file changed is read again, and drawn as it was until it is", "[rigplan][scene][assets]")
{
	const fs::path folder = testing::scratchPath("reread");
	RigPlan plan = testplan::plan();
	Prop prop;
	prop.id = testplan::walkerId;
	prop.name = "stool";
	prop.up = UpAxis::Z;
	prop.mesh = triangle(folder / "first.obj", 3);
	plan.props.push_back(prop);
	SceneAssets assets = SceneAssets::load(plan);
	REQUIRE(assets.problems().empty());

	const auto firstVertex = [&](const SceneResult& scene)
	{
		for (std::size_t i = 0; i < scene.instances.size(); ++i)
		{
			if (scene.instances[i].owner.object == SceneObject::Prop)
				return scene.instances[i].instance.mesh->positions[0].x;
		}
		FAIL("no prop drawn");
	};
	CHECK(firstVertex(nominalScene(plan, assets)) == 3.0f);

	plan.props[0].mesh = triangle(folder / "second.obj", 5);
	const std::vector<AssetJob> jobs = assets.missing(plan);
	REQUIRE(jobs.size() == 1);
	CHECK(firstVertex(nominalScene(plan, assets)) == 3.0f); // the mesh it had, while the new one is read
	assets.keep(jobs[0].run());
	CHECK(firstVertex(nominalScene(plan, assets)) == 5.0f);
	CHECK(assets.missing(plan).empty());

	// Moving it is not a change to its file.
	plan.props[0].position = {1.0, 1.0, 0.0};
	CHECK(assets.missing(plan).empty());

	// Taken out of the plan, it is dropped: put back, it is read again.
	RigPlan without = plan;
	without.props.clear();
	assets.update(without);
	CHECK(assets.missing(plan).size() == 1);
}

TEST_CASE("a plan's nominal scene leaves out a pole whose mount has no pose, and draws the rest", "[rigplan][scene][assets]")
{
	RigPlan plan = furnishedInMemory();
	std::get<Pole>(plan.mounts[0].kind).floor.x = std::numeric_limits<double>::quiet_NaN();
	SceneAssets assets = SceneAssets::load(plan);
	const SceneResult scene = nominalScene(plan, assets);
	CHECK(scene.problems.empty()); // check() is what says why the pole is missing
	CHECK(std::none_of(scene.instances.begin(), scene.instances.end(), [](const SceneInstance& drawn)
					   { return drawn.owner.object == SceneObject::Pole; }));
	CHECK(scene.instances.size() == 6 + 1 + 6);
	CHECK(scene.lights.size() == 1); // the flood, on the wall bracket
}
