// The editor's document: a plan opened and saved goes through ADR-0027 at the file, and an undo snapshot
// never does, so an undo restores the plan exactly and the selection by identity. And it finds out for
// itself that its plan changed, once a frame: nothing here says so.

#include "document.h"
#include "editorplan.h"
#include "edits.h"
#include "selection.h"

#include <lain/core/uri.h>
#include <lain/io/data/codecs.h>
#include <lain/rigplan/serialize/rigplan.h>
#include <lain/testing/scratch.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>

namespace fs = std::filesystem;
namespace rp = lain::rigplan;

static const fs::path kExamples{LAIN_RIGPLAN_EXAMPLES_DIR};

static std::string bytesOf(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

TEST_CASE("a plan opened and saved unchanged is the bytes it was read from", "[rigplan][document]")
{
	// So the editor's Save writes what the example builder writes: the one reader, the one writer and
	// ADR-0027 applied the same way at both ends.
	lain::io::data::registerDataCodecs();
	lain::data::StrictRead<rigplan::Document> opened = rigplan::openDocument(kExamples / "three-poles.json");
	INFO((opened.problems.empty() ? std::string() : opened.problems.front()));
	REQUIRE(opened.value.has_value());
	rigplan::Document& document = *opened.value;
	CHECK_FALSE(document.dirty());
	CHECK(document.path() == fs::absolute(kExamples / "three-poles.json"));

	const fs::path folder = lain::testing::scratchDir() / "saved-three-poles";
	fs::create_directories(folder);
	REQUIRE(document.save(folder / "three-poles.json").empty());
	CHECK(bytesOf(folder / "three-poles.json") == bytesOf(kExamples / "three-poles.json"));
	CHECK_FALSE(document.dirty());
	CHECK(document.path() == folder / "three-poles.json");
}

TEST_CASE("a plan that will not read says why, naming the file", "[rigplan][document]")
{
	lain::io::data::registerDataCodecs();
	const fs::path missing = lain::testing::scratchDir() / "no-such-plan.json";
	const lain::data::StrictRead<rigplan::Document> opened = rigplan::openDocument(missing);
	CHECK_FALSE(opened.value.has_value());
	REQUIRE(opened.problems.size() == 1);
	CHECK(opened.problems.front().find(fs::absolute(missing).string()) != std::string::npos);
}

TEST_CASE("an undo restores the plan exactly, and keeps the selection by identity", "[rigplan][document]")
{
	// The plan names a prop's mesh inside the document's own folder, so a snapshot taken through the
	// document as it is written to a file (its paths relative) would come back with a relative mesh: an
	// undo meets no file.
	lain::io::data::registerDataCodecs();
	const fs::path folder = lain::testing::scratchDir() / "undo-plan";
	fs::create_directories(folder);
	rigplan::Document document(editorplan::plan(lain::core::Uri::fromPath(folder / "props" / "chair.obj")));
	REQUIRE(document.save(folder / "plan.json").empty());
	const lain::data::Value original = rp::rigPlanToValue(document.plan);

	// Moving a camera is a step; the selection names it, not its place in a list.
	const rigplan::Selection cam2 = rigplan::Selection::object(rigplan::Selected::Camera, editorplan::cam2Id);
	document.plan.cameras[1].offset.z += 0.3;
	document.settle(false);
	CHECK(document.dirty());

	// Deleting the camera before it reorders the list, so an index would now name another camera.
	REQUIRE(rigplan::remove(document.plan, rigplan::Selection::object(rigplan::Selected::Camera, editorplan::cam1Id)).changed());
	document.settle(false);
	CHECK(rigplan::exists(document.plan, cam2));

	// The first step back restores a snapshot settle took, not the baseline: the camera moved, cam1 back,
	// and the prop's mesh as it is held, absolute.
	const lain::core::Uri chair = lain::core::Uri::fromPath(folder / "props" / "chair.obj");
	REQUIRE(document.undo());
	CHECK(document.plan.cameras.size() == 2);
	CHECK(document.plan.props.front().mesh == chair);
	REQUIRE(document.undo());
	CHECK(rp::rigPlanToValue(document.plan) == original);
	CHECK(rigplan::exists(document.plan, cam2));
	CHECK(document.plan.cameras[1].id == editorplan::cam2Id);
	CHECK_FALSE(document.undo()); // nothing before the plan was opened

	// A selection whose object the step removes is recognised as gone, and comes back with a redo.
	rigplan::EditResult added = rigplan::addCamera(document.plan, rigplan::Selection::object(rigplan::Selected::Mount, editorplan::poleId));
	REQUIRE(added.changed());
	const rigplan::Selection fresh = *added.selection;
	document.settle(false);
	REQUIRE(document.undo());
	CHECK_FALSE(rigplan::exists(document.plan, fresh));
	REQUIRE(document.redo());
	CHECK(rigplan::exists(document.plan, fresh));
}

// A document holding the editor's plan, as it is when it has just been opened.
static rigplan::Document opened()
{
	return rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
}

TEST_CASE("a writer that says nothing leaves the document dirty, at a new revision, with a step to undo", "[rigplan][document]")
{
	rigplan::Document document = opened();
	const lain::data::Value before = rp::rigPlanToValue(document.plan);
	const std::uint64_t revision = document.revision();
	CHECK(revision != 0);

	// A frame nobody wrote in is no change.
	document.settle(false);
	CHECK_FALSE(document.dirty());
	CHECK_FALSE(document.canUndo());
	CHECK(document.revision() == revision);

	// The plan written to, and nothing else. It shows once the frame ends.
	document.plan.boxes.front().size.x = -1.0;
	CHECK_FALSE(document.dirty());
	document.settle(false);
	CHECK(document.dirty());
	CHECK(document.revision() != revision);
	REQUIRE(document.problems().size() == 1);
	CHECK(document.problems().front().owner == editorplan::boxId);
	REQUIRE(document.canUndo());
	REQUIRE(document.undo());
	CHECK(rp::rigPlanToValue(document.plan) == before);
	CHECK(document.problems().empty());
	CHECK(document.dirty());
	CHECK_FALSE(document.canUndo());
	CHECK(document.canRedo());
}

TEST_CASE("a gesture is one step of history, however many frames it changed the plan for", "[rigplan][document]")
{
	rigplan::Document document = opened();
	const double start = document.plan.boxes.front().centre.x;
	std::uint64_t revision = document.revision();
	for (int i = 1; i <= 3; ++i)
	{
		document.plan.boxes.front().centre.x = start + i;
		document.settle(true);
		CHECK(document.dirty()); // while the drag is under way, not only at its end
		CHECK(document.revision() != revision);
		revision = document.revision();
	}
	document.settle(false); // it ends, in a frame that changed nothing
	CHECK(document.revision() == revision);
	REQUIRE(document.undo());
	CHECK(document.plan.boxes.front().centre.x == start);
	CHECK_FALSE(document.canUndo());

	// One that comes back to where it started is no step, and leaves what was undone to redo.
	document.plan.boxes.front().centre.x = start + 1;
	document.settle(true);
	revision = document.revision();
	document.plan.boxes.front().centre.x = start;
	document.settle(true);
	CHECK(document.revision() != revision); // another plan than the one last seen, whatever came before it
	document.settle(false);
	CHECK_FALSE(document.canUndo());
	REQUIRE(document.redo());
	CHECK(document.plan.boxes.front().centre.x == start + 3);
}

TEST_CASE("an undo, a redo or a save in the frame of an edit does not lose it", "[rigplan][document]")
{
	lain::io::data::registerDataCodecs();
	rigplan::Document document = opened();
	const double start = document.plan.boxes.front().centre.x;

	SECTION("an undo takes back that edit, and a redo brings it back")
	{
		document.plan.boxes.front().centre.x = start + 1;
		REQUIRE(document.undo());
		CHECK(document.plan.boxes.front().centre.x == start);
		REQUIRE(document.redo());
		CHECK(document.plan.boxes.front().centre.x == start + 1);
	}
	SECTION("a redo keeps it, since an edit leaves nothing to redo")
	{
		document.plan.boxes.front().centre.x = start + 1;
		document.settle(false);
		REQUIRE(document.undo());
		document.plan.boxes.front().centre.x = start + 2;
		CHECK_FALSE(document.redo());
		CHECK(document.plan.boxes.front().centre.x == start + 2);
	}
	SECTION("a save writes it, and the frame's end finds nothing unsaved")
	{
		const fs::path folder = lain::testing::scratchDir() / "save-in-frame";
		fs::create_directories(folder);
		document.plan.boxes.front().centre.x = start + 1;
		REQUIRE(document.save(folder / "plan.json").empty());
		CHECK_FALSE(document.dirty());
		document.settle(false);
		CHECK_FALSE(document.dirty());
		const lain::data::StrictRead<rp::RigPlan> read = rigplan::readPlan(folder / "plan.json");
		REQUIRE(read.value);
		CHECK(read.value->boxes.front().centre.x == start + 1);
		// Saved is not a step of its own: the edit is still the one to undo.
		REQUIRE(document.undo());
		CHECK(document.plan.boxes.front().centre.x == start);
		CHECK(document.dirty());
	}
	SECTION("a save that fails leaves it unsaved")
	{
		document.plan.boxes.front().centre.x = start + 1;
		CHECK_FALSE(document.save(lain::testing::scratchDir() / "no-such-folder" / "plan.json").empty());
		CHECK(document.dirty());
		CHECK(document.path().empty());
	}
}

TEST_CASE("a revision is another exactly when the plan is, and check runs no oftener", "[rigplan][document]")
{
	rigplan::Document document = opened();
	std::uint64_t revision = document.revision();
	const auto moved = [&]
	{ return std::exchange(revision, document.revision()) != document.revision(); };

	document.plan.boxes.front().size.x = -1.0; // a problem, so there is something check() said
	document.settle(false);
	CHECK(moved());
	REQUIRE_FALSE(document.problems().empty());
	// check() answers with a vector of its own, so while this one stands it has not been asked again.
	const rp::PlanDiagnostic* const said = document.problems().data();
	document.settle(false);
	document.settle(true);
	CHECK_FALSE(moved());
	CHECK(document.problems().data() == said);

	document.plan.boxes.front().centre.x += 1e-9; // however little it moved
	document.settle(false);
	CHECK(moved());
	CHECK(document.problems().data() != said);

	// A step through the history is another plan at once, with no settle between.
	REQUIRE(document.undo());
	CHECK(moved());
	REQUIRE(document.redo());
	CHECK(moved());
}

TEST_CASE("a plan holding a NaN is one change and one step, and an undo leaves it", "[rigplan][document]")
{
	// A NaN is not equal to itself, and the plan that holds one is: or it would be another plan every frame,
	// each a step of history, until none that came before it was left.
	rigplan::Document document = opened();
	const lain::data::Value before = rp::rigPlanToValue(document.plan);
	document.plan.boxes.front().centre.x += 1.0;
	document.settle(false);
	const lain::data::Value moved = rp::rigPlanToValue(document.plan);

	document.plan.boxes.front().yawDegrees = std::numeric_limits<double>::quiet_NaN();
	document.settle(false);
	const std::uint64_t revision = document.revision();
	for (int i = 0; i < 200; ++i)
		document.settle(false);
	CHECK(document.revision() == revision);

	REQUIRE(document.undo());
	CHECK(rp::rigPlanToValue(document.plan) == moved);
	REQUIRE(document.undo());
	CHECK(rp::rigPlanToValue(document.plan) == before);
	CHECK_FALSE(document.canUndo());
	// And back into it, which is a change like any other.
	REQUIRE(document.redo());
	REQUIRE(document.redo());
	CHECK(std::isnan(document.plan.boxes.front().yawDegrees));
	CHECK_FALSE(document.canRedo());
}

TEST_CASE("no two documents share a revision, so a plan opened over another is seen as another", "[rigplan][document]")
{
	rigplan::Document document = opened();
	const std::uint64_t first = document.revision();
	document = opened(); // the same plan, opened again
	CHECK(document.revision() != first);
}

TEST_CASE("a new plan can take a camera at once, and checks clean", "[rigplan][document]")
{
	rigplan::Document document = rigplan::newDocument();
	CHECK(document.path().empty());
	CHECK_FALSE(document.dirty());
	REQUIRE(document.plan.room.has_value());
	CHECK(document.plan.mounts.empty());
	CHECK(rp::check(document.plan).empty());

	const rigplan::EditResult pole = rigplan::addPole(document.plan);
	REQUIRE(pole.changed());
	const rigplan::EditResult camera = rigplan::addCamera(document.plan, *pole.selection);
	INFO(camera.refusal);
	REQUIRE(camera.changed());
	REQUIRE(rigplan::addLight(document.plan, *pole.selection).changed());
	const std::vector<rp::PlanDiagnostic> problems = rp::check(document.plan);
	INFO((problems.empty() ? std::string() : problems.front().detail));
	CHECK(problems.empty());
}
