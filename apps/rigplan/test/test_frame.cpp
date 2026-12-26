// The current frame (CONTEXT.md, "Current frame"): which capture frame the editor shows, and what
// selecting, scrubbing, an edit and an undo do to it. And the end of a frame of the window
// (AppContext::settle), which brings the selection, the document and the plan's assets up to date in turn.

#include "appcontext.h"
#include "editorplan.h"
#include "selection.h"

#include <lain/core/uri.h>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>

using rigplan::AppContext;
using rigplan::Selected;
using rigplan::Selection;

// The editor's plan opened in `ctx`. An AppContext is not copied: the asset jobs it holds cannot be.
static void openPlan(AppContext& ctx)
{
	ctx.document = rigplan::Document(editorplan::plan(lain::core::Uri{"/assets/chair.obj"}));
}

TEST_CASE("while a key is selected the frame shown is the key's", "[rigplan][frame]")
{
	AppContext ctx;
	openPlan(ctx);
	// The board is keyed at frames 0 and 10, on a timeline of 12.
	ctx.frame = 3;
	ctx.selection = Selection::keyOf(editorplan::boardId, 1);
	ctx.followFrame();
	CHECK(ctx.frame == 10);

	SECTION("and follows the key when its frame is moved")
	{
		ctx.document.plan.boards.front().path.keys[1].frame = 7;
		ctx.followFrame();
		CHECK(ctx.frame == 7);
	}
	SECTION("wherever it stands, past the timeline included")
	{
		ctx.document.plan.boards.front().path.keys[1].frame = 30;
		ctx.followFrame();
		CHECK(ctx.frame == 30);
	}
	SECTION("and stays where the key was once the key is let go of")
	{
		ctx.selection = Selection::object(Selected::Board, editorplan::boardId);
		ctx.followFrame();
		CHECK(ctx.frame == 10);
	}
}

TEST_CASE("going to another frame lets a selected key go to its mover", "[rigplan][frame]")
{
	AppContext ctx;
	openPlan(ctx);
	ctx.selection = Selection::keyOf(editorplan::boardId, 1);
	ctx.followFrame();

	SECTION("another frame")
	{
		ctx.goToFrame(4);
		CHECK(ctx.frame == 4);
		CHECK(ctx.selection == Selection::object(Selected::Board, editorplan::boardId));
	}
	SECTION("the key's own frame keeps the key")
	{
		ctx.goToFrame(10);
		CHECK(ctx.frame == 10);
		CHECK(ctx.selection == Selection::keyOf(editorplan::boardId, 1));
	}
	SECTION("anything else selected stays selected")
	{
		ctx.selection = Selection::object(Selected::Camera, editorplan::cam1Id);
		ctx.goToFrame(6);
		CHECK(ctx.frame == 6);
		CHECK(ctx.selection == Selection::object(Selected::Camera, editorplan::cam1Id));
	}
	SECTION("a frame past the timeline is its last")
	{
		ctx.selection = Selection::nothing();
		ctx.goToFrame(40);
		CHECK(ctx.frame == 11);
	}
}

TEST_CASE("a timeline shortened under the editor brings the frame back within it", "[rigplan][frame]")
{
	AppContext ctx;
	openPlan(ctx);
	ctx.goToFrame(11);
	REQUIRE(ctx.frame == 11);

	ctx.document.plan.timeline.frames = 5; // an edit, or an undo to a plan with a shorter timeline
	ctx.followFrame();
	CHECK(ctx.frame == 4);

	ctx.document.plan.timeline.frames = 0; // a timeline check() refuses still has a frame to show
	ctx.followFrame();
	CHECK(ctx.frame == 0);
}

TEST_CASE("the end of a frame lets go of what an edit removed, records it, and brings the assets to it", "[rigplan][frame]")
{
	AppContext ctx;
	openPlan(ctx);
	ctx.settle(false);
	CHECK_FALSE(ctx.document.dirty());
	CHECK(ctx.assets.planRevision() == ctx.document.revision());
	const std::size_t posted = ctx.assets.posted();

	SECTION("an edit that removes what is selected")
	{
		ctx.selection = Selection::keyOf(editorplan::boardId, 1);
		ctx.followFrame();
		REQUIRE(ctx.frame == 10);
		ctx.document.plan.boards.clear();
		ctx.document.plan.timeline.frames = 5;
		ctx.settle(false);
		CHECK(ctx.selection == Selection::nothing());
		CHECK(ctx.frame == 4);
		CHECK(ctx.document.dirty());
		CHECK(ctx.document.canUndo());
		CHECK(ctx.assets.planRevision() == ctx.document.revision()); // this frame's edit, not the last one's
	}
	SECTION("a drag, whose step and whose asset jobs both wait for its end")
	{
		for (int i = 1; i <= 3; ++i)
		{
			ctx.document.plan.boards.front().pixelsPerSquare += 1; // a drawing of its own at each
			ctx.settle(true);
			CHECK(ctx.document.dirty());
			CHECK(ctx.assets.planRevision() == ctx.document.revision());
			CHECK(ctx.assets.posted() == posted);
		}
		ctx.settle(false);
		CHECK(ctx.assets.posted() == posted + 1); // the board as the drag left it, and no size it passed
		REQUIRE(ctx.document.undo());
		CHECK_FALSE(ctx.document.canUndo());
	}
	SECTION("a plan opened over this one, as many edits old, is drawn by assets of its own")
	{
		const std::uint64_t before = ctx.assets.planRevision();
		openPlan(ctx);
		ctx.settle(false);
		CHECK_FALSE(ctx.document.dirty());
		CHECK(ctx.assets.planRevision() == ctx.document.revision());
		CHECK(ctx.assets.planRevision() != before); // what every pane that draws the plan builds again by
	}
}
