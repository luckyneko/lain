// rigplan's panes (M15 slice 8e), drawn in a headless ImGui frame: no backend and no device, as
// libs/gui's own frame cases run. Every pane is drawn for every kind of selection, and the frame is held
// to no error ImGui recovers from (an End or a TreePop missing, an id stack left pushed), which ImGui
// counts even where its asserts are compiled out. And the document's guard, which every request that
// would throw away the plan goes through, is driven through the menu bar's own request, as K and Space are
// through the keys a frame is handed (9b). And the Specifications menu's picker and clash question (9j),
// driven past their native panels, as the menu's items are once a file is picked.

#include "appcontext.h"
#include "editorplan.h"
#include "panes/inspector.h"
#include "panes/issues.h"
#include "panes/menubar.h"
#include "panes/outliner.h"
#include "panes/specifications.h"
#include "panes/statusbar.h"
#include "panes/timeline.h"
#include "selection.h"

#include <lain/app/application.h>
#include <lain/app/applicationdelegate.h>
#include <lain/core/length.h>
#include <lain/core/time.h>
#include <lain/core/uri.h>
#include <lain/editor/guard.h>
#include <lain/gui/gui.h>
#include <lain/gui/keys.h>
#include <lain/image/procedural.h>
#include <lain/io/data/codecs.h>
#include <lain/io/data/save.h>
#include <lain/rigplan/serialize/rigplan.h>
#include <lain/testing/scratch.h>

#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h> // GImGui->ErrorCountCurrentFrame: the errors ImGui recovered from this frame

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace rp = lain::rigplan;
using rigplan::Selected;
using rigplan::Selection;

// An ImGui context for a test, with the font atlas built so NewFrame runs, and nothing read or written.
struct HeadlessImGui
{
	ImGuiContext* context = ImGui::CreateContext();

	HeadlessImGui()
	{
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.DisplaySize = ImVec2(1280.0f, 800.0f);
		unsigned char* pixels = nullptr;
		int width = 0, height = 0;
		io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
	}
	~HeadlessImGui() { ImGui::DestroyContext(context); }

	// One frame of `draw`, and how many errors ImGui recovered from in it.
	int frame(const std::function<void()>& draw)
	{
		ImGui::NewFrame();
		draw();
		ImGui::Render();
		return GImGui->ErrorCountCurrentFrame;
	}
};

// An Application for the menu bar's Quit to end, never run.
struct Idle : lain::app::ApplicationDelegate
{
	bool onStart(lain::app::Application&) override { return true; }
};

static std::vector<Selection> everySelection()
{
	return {
		Selection::nothing(),
		Selection::plan(),
		Selection::room(),
		Selection::object(Selected::Mount, editorplan::poleId),
		Selection::object(Selected::Mount, editorplan::bracketId),
		Selection::object(Selected::Camera, editorplan::cam1Id),
		Selection::object(Selected::Light, editorplan::lightId),
		Selection::object(Selected::Plane, editorplan::planeId),
		Selection::object(Selected::Box, editorplan::boxId),
		Selection::object(Selected::Prop, editorplan::propId),
		Selection::object(Selected::Board, editorplan::boardId),
		Selection::keyOf(editorplan::boardId, 1),
		Selection::specificationOf(rigplan::SpecificationKind::Sensor, "hd"),
		Selection::specificationOf(rigplan::SpecificationKind::Lens, "4mm"),
		Selection::specificationOf(rigplan::SpecificationKind::Camera, "hd-4mm"),
		Selection::specificationOf(rigplan::SpecificationKind::Light, "flood"),
	};
}

TEST_CASE("every pane draws every kind of selection, and leaves ImGui nothing to recover", "[rigplan][panes]")
{
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	// A prop that moves, so a prop's key table is drawn too; and a camera on no mount, a problem check()
	// reports with an owner, so the Issues pane draws a row that selects.
	rp::RigPlan plan = editorplan::plan(lain::core::Uri{"/assets/chair.obj"});
	plan.props.front().path = rp::Path{{rp::PathKey{0, {1.0, 1.0, 0.0}, {}}, rp::PathKey{5, {1.5, 1.0, 0.0}, {}}}};
	plan.cameras.back().mount = editorplan::id("a999");
	ctx.document = rigplan::Document(plan);
	REQUIRE_FALSE(ctx.document.problems().empty());

	rigplan::MenuBarPane menuBar;
	rigplan::OutlinerPane outliner;
	rigplan::InspectorPane inspector;
	rigplan::TimelinePane timeline;
	rigplan::IssuesPane issues;
	rigplan::StatusBarPane statusBar;
	const auto everyPane = [&]
	{
		bool resetLayout = false;
		menuBar.draw(ctx, app, resetLayout);
		outliner.draw(ctx);
		inspector.draw(ctx);
		timeline.draw(ctx);
		issues.draw(ctx);
		statusBar.draw(ctx);
		menuBar.drawModals(ctx, app);
	};
	const lain::data::Value before = rp::rigPlanToValue(ctx.document.plan);
	for (const Selection& selection : everySelection())
	{
		INFO("selection kind " << int(selection.kind) << " " << selection.name);
		REQUIRE(rigplan::exists(ctx.document.plan, selection));
		ctx.selection = selection;
		CHECK(imgui.frame(everyPane) == 0);
		CHECK(imgui.frame(everyPane) == 0); // a second, with every window and table known
		CHECK(ctx.selection == selection);	// drawing selects nothing
	}
	// Drawing changes nothing either: only an edit does.
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before);
	ctx.document.settle(false);
	CHECK_FALSE(ctx.document.dirty());

	// With every Begin answering false, as ImGui's own check of the Begin/End pairing makes it.
	ImGui::GetIO().ConfigDebugBeginReturnValueOnce = true;
	CHECK(imgui.frame(everyPane) == 0);
}

// The Inspector drawn on the editor's plan and worked as a person works it, by the keyboard and the mouse
// through ImGui itself, each frame ended as the window ends it: so what changes the plan is the Inspector's
// own code, and nothing says so to the document.
struct InspectorDriver
{
	HeadlessImGui imgui;
	rigplan::AppContext ctx;
	rigplan::InspectorPane inspector;

	InspectorDriver() { ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"})); }

	void select(const Selection& selection)
	{
		ctx.selection = selection;
		frames(2); // the window and its fields known
	}

	void frames(int count = 1)
	{
		for (int i = 0; i < count; ++i)
		{
			REQUIRE(imgui.frame([&]
								{
									ImGui::SetNextWindowPos({0.0f, 0.0f});
									ImGui::SetNextWindowSize({500.0f, 780.0f});
									inspector.draw(ctx); }) == 0);
			ctx.settle(ImGui::IsAnyItemActive());
		}
	}

	// The id of the item under `labels`, each but the last an id pushed round the next, in `window`.
	static ImGuiID idOf(std::initializer_list<const char*> labels, const char* window = "Inspector")
	{
		const ImGuiWindow* in = ImGui::FindWindowByName(window);
		REQUIRE(in);
		ImGuiID id = in->ID;
		for (const char* label : labels)
			id = ImGui::GetIDWithSeed(label, nullptr, id);
		return id;
	}

	void press(ImGuiID id)
	{
		ImGui::ActivateItemByID(id);
		frames(3); // pressed, acted on, and let go of
	}

	void key(ImGuiKey key)
	{
		ImGui::GetIO().AddKeyEvent(key, true);
		frames();
		ImGui::GetIO().AddKeyEvent(key, false);
		frames(2);
	}

	// Types over what the field `id` holds, as a Ctrl-click on it or a Tab to it lets a person do, and leaves
	// it with Enter.
	void type(ImGuiID id, const char* text)
	{
		GImGui->NavNextActivateId = id;
		GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
		frames(2);
		REQUIRE(ImGui::GetActiveID() == id);
		ImGui::GetIO().AddInputCharactersUTF8(text);
		frames(2);
		key(ImGuiKey_Enter);
		REQUIRE(ImGui::GetActiveID() == 0);
	}

	// Drags the field `id` by `points` to the right, over ten frames.
	void drag(ImGuiID id, float points)
	{
		ImGuiIO& io = ImGui::GetIO();
		ImVec2 at{60.0f, 0.0f};
		while (GImGui->HoveredId != id)
		{
			at.y += 4.0f;
			REQUIRE(at.y < 780.0f);
			io.AddMousePosEvent(at.x, at.y);
			frames();
		}
		io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		frames();
		for (int i = 1; i <= 10; ++i)
		{
			io.AddMousePosEvent(at.x + points * float(i) / 10.0f, at.y);
			frames();
		}
		io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		frames(2);
	}
};

TEST_CASE("an edit in the Inspector reaches the document, and is one step of history", "[rigplan][panes]")
{
	InspectorDriver driver;
	rigplan::Document& document = driver.ctx.document;
	rp::RigPlan& plan = document.plan;
	// A second camera specification, for the combo to pick, and a shininess with room under it.
	rp::RigPlan held = editorplan::plan(lain::core::Uri{"/assets/chair.obj"});
	held.specifications.cameras.push_back({"other", "hd", "4mm"});
	held.boxes.front().material.shininess = 20.0;
	document = rigplan::Document(held);
	const lain::data::Value before = rp::rigPlanToValue(plan);
	const Selection box = Selection::object(Selected::Box, editorplan::boxId);

	SECTION("a number typed")
	{
		driver.select(box);
		driver.type(driver.idOf({"Yaw"}), "45");
		CHECK(plan.boxes.front().yawDegrees == 45.0);
	}
	SECTION("a number typed past its bounds, which is the bound")
	{
		driver.select(box);
		driver.type(driver.idOf({"Shininess"}), "1e9");
		CHECK(plan.boxes.front().material.shininess == 10000.0);
	}
	SECTION("and past the lower")
	{
		driver.select(box);
		driver.type(driver.idOf({"Shininess"}), "-5");
		CHECK(plan.boxes.front().material.shininess == 0.0);
	}
	SECTION("a number dragged")
	{
		driver.select(box);
		const double from = plan.boxes.front().yawDegrees;
		driver.drag(driver.idOf({"Yaw"}), -50.0f);
		CHECK(plan.boxes.front().yawDegrees < from - 1.0);
	}
	SECTION("a combo's pick")
	{
		driver.select(Selection::object(Selected::Camera, editorplan::cam1Id));
		driver.press(driver.idOf({"Specification"}));
		driver.press(driver.idOf({"other"}, "##Combo_00"));
		CHECK(plan.cameras.front().camera == "other");
	}
	SECTION("a rename")
	{
		driver.select(box);
		driver.type(driver.idOf({"Name"}), "chest");
		CHECK(plan.boxes.front().name == "chest");
	}
	SECTION("a file")
	{
		driver.select(Selection::object(Selected::Prop, editorplan::propId));
		driver.type(driver.idOf({"Mesh", "##uri"}), "/assets/table.obj");
		CHECK(plan.props.front().mesh == lain::core::Uri{"/assets/table.obj"});
	}
	SECTION("a tick")
	{
		driver.select(Selection::object(Selected::Prop, editorplan::propId));
		driver.press(driver.idOf({"A mesh clip"}));
		CHECK(plan.props.front().clip);
	}
	SECTION("a button")
	{
		driver.select(Selection::object(Selected::Board, editorplan::boardId));
		driver.press(driver.idOf({"Add key"}));
		CHECK(plan.boards.front().path.keys.size() == 3);
		CHECK(driver.ctx.selection == Selection::keyOf(editorplan::boardId, 2));
	}

	CHECK(document.dirty());
	REQUIRE(document.undo());
	CHECK(rp::rigPlanToValue(plan) == before);
	CHECK_FALSE(document.canUndo());
}

// Every double in `value`, in the order it holds them.
static void doublesOf(const lain::data::Value& value, std::vector<double>& out)
{
	if (value.type() == lain::data::Value::Type::Double)
		out.push_back(*value.asDouble());
	else if (const auto* array = value.asArray())
	{
		for (const lain::data::Value& item : *array)
			doublesOf(item, out);
	}
	else if (const auto* object = value.asObject())
	{
		for (const auto& [name, member] : *object)
			doublesOf(member, out);
	}
}

static std::vector<double> doublesOf(const rp::RigPlan& plan)
{
	std::vector<double> out;
	doublesOf(rp::rigPlanToValue(plan), out);
	return out;
}

TEST_CASE("no field of the Inspector takes a number that is not finite", "[rigplan][panes]")
{
	// Every field of every editor, by tabbing from each to the next and typing over it: a drag field is
	// typed into where Tab reaches it. "3" is the control, a number each of them takes.
	for (const char* text : {"3", "nan", "inf", "-inf", "1e999"})
	{
		INFO("typing " << text);
		std::size_t changed = 0;
		for (const Selection& selection : everySelection())
		{
			INFO("selection kind " << int(selection.kind) << " " << selection.name);
			InspectorDriver driver;
			rp::RigPlan held = driver.ctx.document.plan;
			held.scales.locked = false; // so the installation scale is a field too
			held.planes.front().material.surface = lain::image::ProceduralTexture{3, 1.0};
			held.props.front().path = rp::Path{{rp::PathKey{0, {1.0, 1.0, 0.0}, {}}, rp::PathKey{5, {1.5, 1.0, 0.0}, {}}}};
			driver.ctx.document = rigplan::Document(held);
			const std::vector<double> before = doublesOf(held);
			driver.select(selection);
			for (int tab = 0; tab < 40; ++tab)
			{
				driver.key(ImGuiKey_Tab);
				ImGui::GetIO().AddInputCharactersUTF8(text);
				driver.frames(2);
			}
			const std::vector<double> after = doublesOf(driver.ctx.document.plan);
			REQUIRE(after.size() == before.size());
			for (std::size_t i = 0; i < after.size(); ++i)
			{
				CHECK(std::isfinite(after[i]));
				changed += after[i] != before[i];
			}
		}
		// The control says it is the fields that were typed into. Of the others a length would show nothing as a
		// number that is not finite, having none, but would come out another length.
		if (std::string(text) == "3")
			CHECK(changed > 60);
		else
			CHECK(changed == 0);
	}

	// Typed, and then dragged to the left, where infinity less infinity would be no number at all.
	InspectorDriver driver;
	const double& yaw = driver.ctx.document.plan.boxes.front().yawDegrees;
	const double from = yaw;
	driver.select(Selection::object(Selected::Box, editorplan::boxId));
	driver.type(driver.idOf({"Yaw"}), "inf");
	CHECK(yaw == from);
	driver.drag(driver.idOf({"Yaw"}), -50.0f);
	CHECK(std::isfinite(yaw));
	CHECK(yaw < from);
	// One the plan holds already, from elsewhere, is no worse for it.
	driver.ctx.document.plan.boxes.front().yawDegrees = std::numeric_limits<double>::infinity();
	driver.drag(driver.idOf({"Yaw"}), -50.0f);
	CHECK(yaw == std::numeric_limits<double>::infinity());
}

TEST_CASE("the Timeline draws a timeline of one frame, keys past it and a plan with nothing moving", "[rigplan][panes]")
{
	HeadlessImGui imgui;
	rigplan::AppContext ctx;
	rigplan::TimelinePane timeline;
	const auto draw = [&]
	{ timeline.draw(ctx); };

	// One frame, so the board's key at 10 and the prop's at 5 are both past it, in the strip.
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	ctx.document.plan.props.front().path = rp::Path{{rp::PathKey{0, {1.0, 1.0, 0.0}, {}}, rp::PathKey{5, {1.5, 1.0, 0.0}, {}}}};
	ctx.document.plan.timeline.frames = 1;
	for (const Selection& selection : everySelection())
	{
		INFO("selection kind " << int(selection.kind) << " " << selection.name);
		ctx.selection = selection;
		ctx.followFrame(); // a key past the timeline is the frame shown while it is selected
		CHECK(imgui.frame(draw) == 0);
		CHECK(imgui.frame(draw) == 0);
		CHECK(ctx.selection == selection);
	}

	// Nothing moves in a New plan: the pane says so.
	ctx.document = rigplan::newDocument();
	ctx.selection = Selection::nothing();
	CHECK(imgui.frame(draw) == 0);
	ImGui::GetIO().ConfigDebugBeginReturnValueOnce = true;
	CHECK(imgui.frame(draw) == 0);
}

TEST_CASE("K keys the selected mover at the frame shown, and Space plays the timeline at its rate", "[rigplan][panes]")
{
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::TimelinePane timeline;
	const auto draw = [&]
	{
		bool resetLayout = false;
		menuBar.draw(ctx, app, resetLayout);
		timeline.draw(ctx);
	};
	// One frame with `key` down, and one with it let go.
	const auto press = [&](ImGuiKey key)
	{
		ImGui::GetIO().AddKeyEvent(key, true);
		CHECK(imgui.frame(draw) == 0);
		ImGui::GetIO().AddKeyEvent(key, false);
		CHECK(imgui.frame(draw) == 0);
	};

	// The board, at frame 3 of 12: K makes its key there, selected, and the frame stays.
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	ctx.selection = Selection::object(Selected::Board, editorplan::boardId);
	ctx.frame = 3;
	press(ImGuiKey_K);
	const rp::Path& path = ctx.document.plan.boards.front().path;
	REQUIRE(path.keys.size() == 3);
	CHECK(path.keys[1].frame == 3);
	CHECK(ctx.selection == Selection::keyOf(editorplan::boardId, 1));
	ctx.settle(false);
	CHECK(ctx.document.dirty());
	CHECK(ctx.frame == 3);
	// Again, on the key it made: that frame is keyed already, so nothing changes.
	press(ImGuiKey_K);
	CHECK(path.keys.size() == 3);
	// With a static prop selected, K says why it cannot, and keys nothing.
	ctx.selection = Selection::object(Selected::Prop, editorplan::propId);
	press(ImGuiKey_K);
	CHECK_FALSE(ctx.document.plan.props.front().path);
	CHECK(ctx.messageIsError);

	// Space plays: at no stated rate the timeline plays at 24 fps, so 0.26 s is six frames and a little,
	// and the twelve frames go round. The frame pressed in starts the clock, and moves nothing.
	ctx.frame = 0;
	ImGui::GetIO().DeltaTime = 0.26f; // six frames and a little over, each time
	REQUIRE_FALSE(ctx.document.plan.timeline.rate.specified());
	press(ImGuiKey_Space);
	CHECK(ctx.playback.playing());
	CHECK(ctx.frame == 6); // the frame Space was let go in
	CHECK(imgui.frame(draw) == 0);
	CHECK(ctx.frame == 0);
	CHECK(imgui.frame(draw) == 0);
	CHECK(ctx.frame == 6);
	press(ImGuiKey_Space);
	CHECK_FALSE(ctx.playback.playing());
	const std::size_t paused = ctx.frame;
	CHECK(imgui.frame(draw) == 0);
	CHECK(ctx.frame == paused);
}

TEST_CASE("the Timeline's clock runs while its pane is not drawn", "[rigplan][panes]")
{
	// ImGui's Begin answers false the first time a window is made, under this flag, as it does for a tab
	// behind another: the frame still moves on.
	HeadlessImGui imgui;
	ImGui::GetIO().ConfigDebugBeginReturnValueOnce = true;
	ImGui::GetIO().DeltaTime = 0.26f;
	rigplan::AppContext ctx;
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	ctx.playback.play();
	rigplan::TimelinePane timeline;
	CHECK(imgui.frame([&]
					  { timeline.draw(ctx); }) == 0);
	CHECK(ctx.frame == 6);
}

TEST_CASE("a message shows for its time and no longer, with the Issues pane never drawn", "[rigplan][panes]")
{
	using lain::core::Time;
	HeadlessImGui imgui;
	rigplan::AppContext ctx;
	CHECK_FALSE(ctx.messageShowing()); // nothing said yet

	ctx.note("said");
	const Time noted = Time::now();
	rigplan::StatusBarPane statusBar;
	CHECK(imgui.frame([&]
					  { statusBar.draw(ctx); }) == 0);
	CHECK(ctx.message == "said");
	CHECK(ctx.messageShowing(noted));
	CHECK(ctx.messageShowing(noted + Time::from<Time::Seconds>(3.0)));
	CHECK_FALSE(ctx.messageShowing(noted + Time::from<Time::Seconds>(4.0)));
}

TEST_CASE("the unsaved-changes question draws, and a held request waits for it", "[rigplan][panes]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;

	// With nothing unsaved a New is carried out at once.
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	ctx.selection = Selection::object(Selected::Box, editorplan::boxId);
	CHECK(menuBar.request(ctx, app, {rigplan::DocumentRequest::Kind::New, {}}));
	CHECK(ctx.document.plan.boxes.empty());
	CHECK(ctx.selection == Selection::nothing());

	// With unsaved work it is held, and the question opens on the next frame.
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	ctx.document.plan.seed += 1;
	ctx.settle(false);
	CHECK_FALSE(menuBar.request(ctx, app, {rigplan::DocumentRequest::Kind::New, {}}));
	CHECK(ctx.document.plan.boxes.size() == 1);
	REQUIRE(ctx.guard.pending());
	bool open = false;
	const auto modal = [&]
	{
		menuBar.drawModals(ctx, app);
		open = ImGui::IsPopupOpen("Unsaved changes"); // asked inside the frame, where there is a window
	};
	CHECK(imgui.frame(modal) == 0);
	CHECK(open);
	CHECK(imgui.frame(modal) == 0);
	CHECK(open); // it stays open, unanswered

	// Quit is held the same way: the window's close button asks this too (MainWindow::onCloseRequested).
	CHECK_FALSE(menuBar.request(ctx, app, {rigplan::DocumentRequest::Kind::Quit, {}}));
	CHECK(ctx.guard.pending()->kind == rigplan::DocumentRequest::Kind::Quit);
}

TEST_CASE("a plan that will not open keeps the open one, and says why", "[rigplan][panes]")
{
	lain::io::data::registerDataCodecs();
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	const fs::path folder = lain::testing::scratchDir() / "panes-open";
	fs::create_directories(folder);
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	REQUIRE(ctx.document.save(folder / "plan.json").empty());

	// A recent file that has gone leaves the list; the open plan stays, its reasons said.
	ctx.session.plans.recent = {folder / "gone.json", folder / "plan.json"};
	CHECK_FALSE(menuBar.openPath(ctx, folder / "gone.json"));
	CHECK(ctx.document.path() == folder / "plan.json");
	CHECK(ctx.session.plans.recent == std::vector<fs::path>{folder / "plan.json"});
	REQUIRE(ctx.openProblems.size() == 1);
	CHECK(ctx.messageIsError);

	// One that opens is the document, at the head of Open Recent.
	rigplan::AppContext other;
	CHECK(menuBar.openPath(other, folder / "plan.json"));
	CHECK(other.document.plan.boxes.size() == 1);
	CHECK(other.session.plans.last == folder / "plan.json");
	CHECK(other.openProblems.empty());
}

TEST_CASE("the session file keeps the plans and the dialog folder, under their keys", "[rigplan][panes]")
{
	lain::io::data::registerDataCodecs();
	const fs::path file = lain::testing::scratchDir() / "rigplan-session.json";
	rigplan::Session written;
	written.plans.last = "/projects/hall/plan.json";
	written.plans.recent = {"/projects/hall/plan.json", "/projects/stage/plan.json"};
	written.lastDialogDir = "/projects";
	rigplan::saveSession(file, written);
	const rigplan::Session read = rigplan::loadSession(file);
	CHECK(read.plans.last == written.plans.last);
	CHECK(read.plans.recent == written.plans.recent);
	CHECK(read.lastDialogDir == written.lastDialogDir);

	// A file of another shape is a fresh session, not an error.
	std::ofstream(file) << "[1, 2, 3]";
	CHECK(rigplan::loadSession(file).plans.recent.empty());
	// And an empty path writes nothing, so a context with none keeps its hands off the home folder.
	rigplan::saveSession({}, written);
}

static std::string bytesOf(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A catalogue whose "hd" is a 1080p sensor where the New plan's is 720p, whose "4mm" is the plan's
// exactly, and whose "hd-4mm" is made of the two: written as a catalogue document at `file`.
static void writeCatalogue(const fs::path& file)
{
	const rp::RigPlan fresh = rigplan::newPlan();
	rp::SensorSpecification hd = *rp::findSensor(fresh.specifications, "hd");
	hd.image = {1920, 1080};
	hd.pixelPitch = lain::core::Length::from<lain::core::Length::Micrometres>(3.0);
	rp::Specifications c;
	c.sensors = {hd};
	c.lenses = {*rp::findLens(fresh.specifications, "4mm")};
	c.cameras = {{"hd-4mm", "hd", "4mm"}};
	REQUIRE(lain::io::data::save(lain::core::Uri::fromPath(file), rp::catalogueToValue(c)));
}

TEST_CASE("Copy In from Catalogue opens a picker on a catalogue, and copies what it picks as one step", "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-copy-in";
	fs::create_directories(folder);
	const fs::path file = folder / "catalogue.json";
	writeCatalogue(file);

	bool open = false;
	const auto modals = [&]
	{
		menuBar.drawModals(ctx, app);
		open = ImGui::IsPopupOpen("Copy In from Catalogue");
	};

	// It opens on the first specification of the first kind the catalogue has: a camera specification.
	const lain::data::Value before = rp::rigPlanToValue(ctx.document.plan);
	REQUIRE(specifications.beginCopyIn(ctx, file));
	REQUIRE(ctx.copyingIn);
	CHECK(ctx.copyingIn->kind == rigplan::SpecificationKind::Camera);
	CHECK(ctx.copyingIn->name == "hd-4mm");
	CHECK(imgui.frame(modals) == 0);
	CHECK(open);

	// Every kind draws, one the catalogue has none of and one whose pick the plan has already included.
	for (const auto& [kind, name] : std::vector<std::pair<rigplan::SpecificationKind, std::string>>{
			 {rigplan::SpecificationKind::Sensor, "hd"},
			 {rigplan::SpecificationKind::Lens, "4mm"},
			 {rigplan::SpecificationKind::Light, ""},
			 {rigplan::SpecificationKind::Camera, "hd-4mm"}})
	{
		INFO("kind " << int(kind));
		ctx.copyingIn->kind = kind;
		ctx.copyingIn->name = name;
		CHECK(imgui.frame(modals) == 0);
		CHECK(open);
	}
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before); // drawing it copies nothing

	// Copied: the camera specification arrives numbered, its 1080p sensor with it and numbered too, its lens
	// the plan's already. Selected, said, and the picker closed.
	specifications.copyPicked(ctx);
	CHECK_FALSE(ctx.copyingIn);
	const rp::CameraSpecification* arrived = rp::findCamera(ctx.document.plan.specifications, "hd-4mm 2");
	REQUIRE(arrived);
	CHECK(arrived->sensor == "hd 2");
	CHECK(arrived->lens == "4mm");
	CHECK(ctx.selection == Selection::specificationOf(rigplan::SpecificationKind::Camera, "hd-4mm 2"));
	CHECK(ctx.message == "Copied in camera specification 'hd-4mm 2' and sensor 'hd 2' from catalogue.json");
	CHECK_FALSE(ctx.messageIsError);
	ctx.settle(false);
	CHECK(ctx.document.dirty());
	CHECK(imgui.frame(modals) == 0);
	CHECK_FALSE(open);

	// One step of history.
	REQUIRE(ctx.document.undo());
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before);
	CHECK_FALSE(ctx.document.undo());

	// A question opened over the picker (the unsaved-changes one, asked by a shortcut) closes it, and it is
	// let go of rather than left waiting.
	REQUIRE(specifications.beginCopyIn(ctx, file));
	CHECK(imgui.frame(modals) == 0);
	REQUIRE(open);
	REQUIRE(ctx.document.dirty()); // an undo is a change too
	REQUIRE_FALSE(menuBar.request(ctx, app, {rigplan::DocumentRequest::Kind::New, {}}));
	CHECK(imgui.frame(modals) == 0);
	CHECK_FALSE(open);
	CHECK_FALSE(ctx.copyingIn);
	ctx.guard.answer(lain::editor::UnsavedAnswer::Cancel, []
					 { return false; });
	CHECK(imgui.frame(modals) == 0);

	// What the plan has already changes nothing, and is selected.
	REQUIRE(specifications.beginCopyIn(ctx, file));
	ctx.copyingIn->kind = rigplan::SpecificationKind::Lens;
	ctx.copyingIn->name = "4mm";
	specifications.copyPicked(ctx);
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before);
	CHECK(ctx.selection == Selection::specificationOf(rigplan::SpecificationKind::Lens, "4mm"));
	CHECK_FALSE(ctx.messageIsError);
}

TEST_CASE("Copy In from a file that is not a catalogue opens no picker, and says why", "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	rigplan::AppContext ctx;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-copy-in-refused";
	fs::create_directories(folder);

	// A rig plan is a document, of another kind.
	const fs::path plan = folder / "plan.json";
	REQUIRE(ctx.document.save(plan).empty());
	CHECK_FALSE(specifications.beginCopyIn(ctx, plan));
	CHECK_FALSE(ctx.copyingIn);
	CHECK(ctx.messageIsError);

	ctx.message.clear();
	ctx.messageIsError = false;
	CHECK_FALSE(specifications.beginCopyIn(ctx, folder / "gone.json"));
	CHECK_FALSE(ctx.copyingIn);
	CHECK(ctx.messageIsError);
}

TEST_CASE("Save to Catalogue saves the selected specification, or asks about a clash and does what the answer says",
		  "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-save-out";
	fs::create_directories(folder);
	bool open = false;
	const auto modals = [&]
	{
		menuBar.drawModals(ctx, app);
		open = ImGui::IsPopupOpen("Already in the Catalogue");
	};
	const auto width = [](const fs::path& file, const std::string& name) -> std::uint32_t
	{
		const lain::data::StrictRead<rp::Specifications> read = rigplan::readCatalogue(file);
		REQUIRE(read.value);
		const rp::SensorSpecification* s = rp::findSensor(*read.value, name);
		return s ? s->image.width : 0;
	};

	// With no specification selected there is nothing to save.
	specifications.saveSelected(ctx, folder / "nothing.json", rigplan::CatalogueTarget::New);
	CHECK(ctx.messageIsError);
	CHECK_FALSE(fs::exists(folder / "nothing.json"));

	// To a new catalogue, given its extension: saved, and said.
	ctx.selection = Selection::specificationOf(rigplan::SpecificationKind::Lens, "4mm");
	specifications.saveSelected(ctx, folder / "new", rigplan::CatalogueTarget::New);
	CHECK(ctx.message == "Saved lens '4mm' to new.json");
	CHECK_FALSE(ctx.messageIsError);
	REQUIRE(rigplan::readCatalogue(folder / "new.json").value);
	CHECK(rp::findLens(*rigplan::readCatalogue(folder / "new.json").value, "4mm"));
	// Never over a file that is there, which a save panel will have offered to replace: the sensor it
	// lacks is not added to it.
	ctx.selection = Selection::specificationOf(rigplan::SpecificationKind::Sensor, "hd");
	const std::string saved = bytesOf(folder / "new.json");
	specifications.saveSelected(ctx, folder / "new.json", rigplan::CatalogueTarget::New);
	CHECK(ctx.messageIsError);
	CHECK(bytesOf(folder / "new.json") == saved);

	// To one with a different "hd": nothing written, and the question opens.
	const fs::path file = folder / "catalogue.json";
	writeCatalogue(file);
	const std::string original = bytesOf(file);
	specifications.saveSelected(ctx, file, rigplan::CatalogueTarget::Existing);
	REQUIRE(ctx.savingOut);
	CHECK(ctx.savingOut->clashes == std::vector<std::string>{"sensor 'hd'"});
	CHECK(bytesOf(file) == original);
	CHECK(imgui.frame(modals) == 0);
	CHECK(open);
	CHECK(imgui.frame(modals) == 0);
	CHECK(open); // it stays open, unanswered

	// Cancel writes nothing.
	specifications.cancelClash(ctx);
	CHECK_FALSE(ctx.savingOut);
	CHECK(bytesOf(file) == original);
	CHECK(imgui.frame(modals) == 0);
	CHECK_FALSE(open);

	// Keep both saves the plan's under a numbered name, beside the catalogue's.
	specifications.saveSelected(ctx, file, rigplan::CatalogueTarget::Existing);
	REQUIRE(ctx.savingOut);
	specifications.answerClash(ctx, rigplan::ClashAnswer::KeepBoth);
	CHECK(ctx.message == "Saved sensor 'hd' to catalogue.json as 'hd 2'");
	CHECK(width(file, "hd") == 1920);
	CHECK(width(file, "hd 2") == 1280);

	// Replace overwrites the catalogue's, with what the plan had when it was asked: an edit made while
	// the question is open is not what was asked about.
	writeCatalogue(file);
	specifications.saveSelected(ctx, file, rigplan::CatalogueTarget::Existing);
	REQUIRE(ctx.savingOut);
	for (rp::SensorSpecification& s : ctx.document.plan.specifications.sensors)
	{
		if (s.name == "hd")
			s.image.width = 640;
	}
	specifications.answerClash(ctx, rigplan::ClashAnswer::Replace);
	CHECK(ctx.message == "Saved sensor 'hd' to catalogue.json");
	CHECK(width(file, "hd") == 1280);
	CHECK(width(file, "hd 2") == 0);
}

TEST_CASE("Cancel lets a clash go whatever has become of the catalogue since it was asked", "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-cancel-clash";
	fs::create_directories(folder);
	const fs::path file = folder / "catalogue.json";
	const auto modals = [&]
	{ menuBar.drawModals(ctx, app); };
	// Asks about the clash, then has `disturb` at the catalogue, then answers with Escape.
	const auto cancelAfter = [&](const std::function<void()>& disturb)
	{
		writeCatalogue(file);
		ctx.selection = Selection::specificationOf(rigplan::SpecificationKind::Sensor, "hd");
		specifications.saveSelected(ctx, file, rigplan::CatalogueTarget::Existing);
		REQUIRE(ctx.savingOut);
		CHECK(imgui.frame(modals) == 0);
		disturb();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
		CHECK(imgui.frame(modals) == 0);
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
		CHECK(imgui.frame(modals) == 0);
		CHECK_FALSE(ctx.savingOut);
		CHECK_FALSE(ctx.messageIsError);
	};

	const std::string unreadable = "not a catalogue";
	cancelAfter([&]
				{ std::ofstream(file, std::ios::binary) << unreadable; });
	CHECK(bytesOf(file) == unreadable);

	cancelAfter([&]
				{ fs::remove(file); });
	CHECK_FALSE(fs::exists(file));
}

TEST_CASE("Escape is Cancel in each of the menu bar's questions", "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-escape";
	fs::create_directories(folder);
	const fs::path file = folder / "catalogue.json";
	writeCatalogue(file);
	const auto modals = [&]
	{ menuBar.drawModals(ctx, app); };
	// A frame with Escape down, and one with it let go.
	const auto escape = [&]
	{
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
		CHECK(imgui.frame(modals) == 0);
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
		CHECK(imgui.frame(modals) == 0);
	};
	// One frame of the modals, and whether the question `name` is open in it.
	const auto isOpen = [&](const char* name)
	{
		bool open = false;
		const auto probe = [&]
		{
			modals();
			open = ImGui::IsPopupOpen(name);
		};
		CHECK(imgui.frame(probe) == 0);
		return open;
	};

	// The picker: closed, copying nothing.
	const lain::data::Value before = rp::rigPlanToValue(ctx.document.plan);
	REQUIRE(specifications.beginCopyIn(ctx, file));
	REQUIRE(isOpen("Copy In from Catalogue"));
	escape();
	CHECK_FALSE(ctx.copyingIn);
	CHECK_FALSE(isOpen("Copy In from Catalogue"));
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before);

	// The clash question: closed, saving nothing.
	const std::string original = bytesOf(file);
	ctx.selection = Selection::specificationOf(rigplan::SpecificationKind::Sensor, "hd");
	specifications.saveSelected(ctx, file, rigplan::CatalogueTarget::Existing);
	REQUIRE(isOpen("Already in the Catalogue"));
	escape();
	CHECK_FALSE(ctx.savingOut);
	CHECK_FALSE(isOpen("Already in the Catalogue"));
	CHECK(bytesOf(file) == original);

	// The unsaved-changes question: closed, the request dropped and the plan kept.
	ctx.document.plan.seed += 1;
	ctx.settle(false);
	REQUIRE_FALSE(menuBar.request(ctx, app, {rigplan::DocumentRequest::Kind::New, {}}));
	REQUIRE(isOpen("Unsaved changes"));
	escape();
	CHECK_FALSE(ctx.guard.pending());
	CHECK_FALSE(isOpen("Unsaved changes"));
	CHECK(ctx.document.dirty());
}

TEST_CASE("a key or a shortcut edits nothing behind an open question", "[rigplan][panes][catalogue]")
{
	lain::io::data::registerDataCodecs();
	HeadlessImGui imgui;
	Idle idle;
	lain::app::Application app(idle, {"test-rigplan-app", {0, 0, 0}});
	rigplan::AppContext ctx;
	rigplan::MenuBarPane menuBar;
	rigplan::TimelinePane timeline;
	rigplan::SpecificationsMenu specifications;
	const fs::path folder = lain::testing::scratchDir() / "panes-keys-behind";
	fs::create_directories(folder);
	const fs::path file = folder / "catalogue.json";
	writeCatalogue(file);
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
	const auto draw = [&]
	{
		bool resetLayout = false;
		menuBar.draw(ctx, app, resetLayout);
		timeline.draw(ctx);
		menuBar.drawModals(ctx, app);
	};
	// A press of `key`, with what the shortcuts call Ctrl held when `ctrl`: on macOS ImGui swaps Cmd and
	// Ctrl as a key comes in, so that is the Cmd key (Super) there.
	const auto press = [&](ImGuiKey key, bool ctrl)
	{
		ImGuiIO& io = ImGui::GetIO();
		const ImGuiKey command = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
		if (ctrl)
			io.AddKeyEvent(command, true);
		io.AddKeyEvent(key, true);
		CHECK(imgui.frame(draw) == 0);
		io.AddKeyEvent(key, false);
		if (ctrl)
			io.AddKeyEvent(command, false);
		CHECK(imgui.frame(draw) == 0);
	};

	ctx.selection = Selection::object(Selected::Box, editorplan::boxId);
	REQUIRE(specifications.beginCopyIn(ctx, file));
	CHECK(imgui.frame(draw) == 0);
	REQUIRE(ctx.copyingIn);
	const lain::data::Value before = rp::rigPlanToValue(ctx.document.plan);
	for (ImGuiKey key : {ImGuiKey_Delete, ImGuiKey_Backspace, ImGuiKey_K, ImGuiKey_Space})
	{
		INFO("key " << int(key));
		press(key, false);
	}
	for (ImGuiKey key : {ImGuiKey_D, ImGuiKey_Z, ImGuiKey_N})
	{
		INFO("ctrl key " << int(key));
		press(key, true);
	}
	CHECK(rp::rigPlanToValue(ctx.document.plan) == before);
	CHECK(ctx.selection == Selection::object(Selected::Box, editorplan::boxId));
	CHECK_FALSE(ctx.playback.playing());
	CHECK(ctx.copyingIn); // the picker is still open: none of them answered it

	// With the question gone the same presses act, so it was the question that held them back.
	// The picker is let go of, and closes; a frame later nothing is open.
	ctx.copyingIn.reset();
	CHECK(imgui.frame(draw) == 0);
	bool anyOpen = true;
	const auto probe = [&]
	{
		draw();
		anyOpen = lain::gui::popupOpen();
	};
	CHECK(imgui.frame(probe) == 0);
	REQUIRE_FALSE(anyOpen);
	press(ImGuiKey_D, true);
	CHECK(ctx.document.plan.boxes.size() == 2);
	press(ImGuiKey_Delete, false);
	CHECK(ctx.document.plan.boxes.size() == 1);
	press(ImGuiKey_Space, false);
	CHECK(ctx.playback.playing());
}
