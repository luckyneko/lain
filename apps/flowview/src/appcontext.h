#pragma once

#include "canvasids.h" // the imnodes int <-> NodeId/PortAddress mapping (document-lifetime)
#include "freshness.h" // LevelFreshness — whether each node on screen shows a current value
#include "graphio.h"   // DocumentOptions — what the document says about itself (its run trigger)
#include "groupnav.h"  // PinRefusal, and the path helpers the panes are pointed with
#include "pinkey.h"
#include "session.h" // what persists between runs (last graph, recents, dialog folder)

#include <lain/data/value.h>				   // Value (pendingBaseline)
#include <lain/editor/guard.h>				   // DocumentGuard — a swap waits while work is unsaved
#include <lain/editor/undo.h>				   // UndoStack (the graph-document history)
#include <lain/flow/serialize/loadresult.h>	   // EditorData (a value member) + Graph (loadedGraph target)
#include <lain/flow/serialize/templatecache.h> // TemplateCache — one definition per template file
#include <lain/flow/types.h>				   // NodeId
#include <lain/io/image/writer.h>			   // ImageWriterOptions — how a pin's Save... encodes
#include <lain/math/types.h>				   // Vec2f / Vec2i (preview sizing)

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace flowview
{
	class FlowviewApp; // the app delegate: the graph, node palette, and re-run/replace hooks

	// A row in the Issues panel: a problem, and — for the ones that have one — somewhere to go and
	// look at it. There are exactly three kinds of row, and they are made by the three NAMED
	// constructors below rather than by filling fields in:
	//
	//   note   — nothing to point at (a load failure, a transient refusal). Seven of the ten sites.
	//   at     — a node on the level the issue was found on. Click selects and centres it.
	//   inside — another LEVEL: a map's failed element, which clicking descends into.
	//
	// The last two are ALTERNATIVES, and naming them is what keeps that true. As a plain aggregate
	// this was `{severity, message, node, path}`, which let a caller set both and have the node
	// silently ignored — and made every one of the seven message-only sites carry two `{}` tails
	// that said nothing. The general constructor is private so those shapes cannot be written.
	class Issue
	{
	public:
		enum class Severity
		{
			Info,	 // a heads-up (an unused output)
			Warning, // something's wrong (a required input unconnected, a rejected connect)
			Error,	 // a structural loss (a load error)
		};

		static Issue note(Severity severity, std::string message)
		{
			return Issue(severity, std::move(message), {}, {});
		}

		static Issue at(Severity severity, std::string message, lain::flow::NodeId node)
		{
			return Issue(severity, std::move(message), node, {});
		}

		static Issue inside(Severity severity, std::string message, lain::flow::EvalPath level)
		{
			return Issue(severity, std::move(message), {}, std::move(level));
		}

		Severity severity = Severity::Warning;
		std::string message;
		lain::flow::NodeId node;		 // set by `at`: the node to select and centre
		lain::flow::EvalPath navigateTo; // set by `inside`: the level to descend into

		// Whether the row leads anywhere — which is what makes it worth clicking.
		bool locatable() const { return node != lain::flow::NodeId{} || !navigateTo.empty(); }

	private:
		Issue(Severity s, std::string m, lain::flow::NodeId n, lain::flow::EvalPath p)
			: severity(s)
			, message(std::move(m))
			, node(n)
			, navigateTo(std::move(p))
		{
		}
	};

	// What would throw the open document away: New throws the graph away, Open replaces it, and Quit
	// ends the app with it. All three are DESTRUCTIVE, so all go through the unsaved-changes guard.
	enum class DocumentSwap
	{
		New,
		Open,
		Quit,
	};

	// A requested swap, held by the document guard while the unsaved-changes modal is up.
	struct PendingSwap
	{
		DocumentSwap kind = DocumentSwap::New;
		std::filesystem::path path = {}; // Open only: the file to open; empty means "ask with the file dialog"

		// The return stack (Edit Template… and its way back). Applied when the swap is CARRIED OUT,
		// not when it is requested, so a cancelled guard leaves the stack untouched — and so a Save
		// answered in the guard has already given an untitled document a path to return to.
		bool pushReturn = false; // remember the document being left
		// This swap IS a return: the size the return stack should have once it lands. A depth rather
		// than a flag so the breadcrumb can jump back several documents at once, not just one.
		std::optional<std::size_t> returnDepth = std::nullopt;
	};

	// The shared model the panes read and write — graph-adjacent metadata plus the cross-pane
	// signals (one pane sets a request, another consumes it) and the document / pending-load
	// state. Deliberately plain data + trivial setters: it is not a manager, just the "chairs"
	// the panes sit around. The MainWindow owns one and hands panes a reference. (The gui
	// Context and the preview cache are NOT here — the window owns those and passes them
	// separately, since they are GPU resources, not model state.)
	struct AppContext
	{
		// The app delegate — reached for graph()/nodeFactory()/requestRun()/bind()/replaceGraph(). Set once in
		// MainWindow::onInit (stable for the window's life); null before then.
		FlowviewApp* app = nullptr;

		// Add a catalog node (`key`) to the graph and cascade its grid position so successive adds
		// don't stack; returns its id. Shared by the menu-bar Add and the Nodes palette (both add from
		// the catalog list). The caller sets `edited` so the scene re-runs.
		lain::flow::NodeId addCatalogNode(const std::string& key);

		// The imnodes id boundary for the open document (see CanvasIds). Owned here because it must
		// outlive every pane and every edit: it resets when DOCUMENT identity changes, nothing less.
		CanvasIds canvas;

		// One definition per template file, shared by every linked group built from it (ADR-0013).
		// Owned here for the same reason as `canvas`: it spans edits and undo/redo — which is what
		// keeps a template's inner node ids, and so its preview keys and canvas ints, steady across
		// one — and is cleared only when the DOCUMENT changes (a New or an Open), so opening a document
		// re-reads its templates from disk. flow owns the type; the host owns the instance and the
		// question of when an entry is wrong.
		lain::flow::serialize::TemplateCache templates;

		// --- Navigation (which graph the panes are pointed at) ---
		// The path of group nodes descended from the root; empty = the root graph. MainWindow
		// resolves it once per frame and hands every pane the graph it names, so descending retargets
		// the canvas, Inspector, Preview and Issues together.
		lain::flow::EvalPath activePath;

		// The path the panes are DRAWING this frame — captured by MainWindow once the graph is
		// resolved, and the only honest answer to "which level is on screen" from inside a draw.
		// activePath is a REQUEST that a pane may change mid-frame (a breadcrumb click, a double-click
		// descent), so anything writing per-level state during the draw — the canvas layout capture
		// above all — must key it by this, or it files the level it is looking at under the level it
		// is moving to.
		lain::flow::EvalPath drawnPath;

		// How many evaluations each step of activePath currently has — 1 for a group, N for a map.
		// Filled by MainWindow each frame, because it is the one place that holds the ROOT evaluation
		// (a pane is handed only the active one). The breadcrumb's element stepper reads it to know
		// how far it may step.
		std::vector<std::size_t> pathElementCounts;
		// Whether each node on the ACTIVE level shows a value that reflects the document — Current,
		// Stale or Failed (ADR-0025). Worked out by MainWindow at the start of each frame, from the
		// document and the published evaluation, for the same reason as pathElementCounts: the walk
		// down to this level starts at the ROOT, which a pane is never handed. An edit made this frame
		// shows next frame; a node added this frame is simply missing, and reads as Stale.
		LevelFreshness freshness;
		// Set when the path changed this frame: the canvas must re-seed positions and clear its
		// selection. Still REQUIRED with unique canvas ids — imnodes destroys a node's data the first
		// frame it is not submitted, and frees selection-pool indices without pruning them (ADR-0011).
		bool pathChanged = false;
		void navigateTo(lain::flow::EvalPath path)
		{
			activePath = std::move(path);
			pathChanged = true;
		}
		void descendInto(lain::flow::NodeId group)
		{
			activePath.push_back(lain::flow::EvalStep{group, 0}); // descending always lands on the first element
			pathChanged = true;
		}

		// Canvas layout for the WHOLE nesting tree, not just the level on screen: imnodes only knows
		// positions for what it is currently drawing, so each level's positions are captured here as
		// it is shown and kept while other levels are displayed. Save and the undo snapshot read this
		// rather than imnodes directly.
		lain::flow::serialize::EditorTree layout;

		// --- Graph-adjacent metadata (extra data sitting alongside the graph) ---
		int addCounter = 0; // palette-added nodes cascade their grid position (menu Add + Nodes palette)
		// The chosen save format per output pin (the inline dropdown's selection), by format key ("png" /
		// "jpg" / … for an image, "json" for a camera model). Robust to the savable list changing — an
		// entry not (or no longer) in a port's list falls back to that list's first format.
		std::map<PinKey, std::string> saveFormat;
		// How that pin's Save... should encode, per pin for the same reason the format is: two image
		// outputs of one graph are two different pictures going to two different places. An entry
		// that was never touched is a default-constructed ImageWriterOptions, which is every codec's
		// own standing behaviour.
		std::map<PinKey, lain::io::image::ImageWriterOptions> saveOptions;

		// --- Cross-pane signals ---
		// Preview routing: a clicked thumbnail (Inspector / Interface) targets an asset; the Preview
		// pane shows it and, on the click frame, brings its tab to front.
		std::optional<PinKey> previewTarget;
		bool activatePreview = false;
		void previewAsset(const PinKey& key)
		{
			previewTarget = key;
			activatePreview = true;
		}

		// Locate: an Issue row asks the Graph pane to centre a node (applied on the next Graph draw,
		// where its drawn position + size are known). Also selects the node + flips to the Graph tab.
		std::optional<lain::flow::NodeId> locateTarget;
		void locateNode(lain::flow::NodeId id); // (touches gui -> defined in the .cpp)

		// Issues: load issues persist until the graph is edited; a rejected connect is a transient row
		// that fades after a few seconds (frame countdown). Live validation isn't stored — it's
		// recomputed from the graph each frame.
		std::vector<Issue> loadIssues;
		std::optional<Issue> recentIssue;
		int recentIssueFrames = 0;

		// Inner pins the groups on the active path could not mirror onto their faces. Rewritten whole
		// every frame from the sync pass, so a pin that gets renamed clears its own row and a stale one
		// cannot outlive a frame.
		//
		// Not in loadIssues, though it is the same panel: an EDIT clears those, and the edit that
		// creates a colliding pin is precisely the edit whose refusal has to survive it. Kept as the
		// sync's own record rather than as Issues — the wording belongs to the pane that shows them.
		std::vector<PinRefusal> syncRefusals;

		// A transient row, worded by the caller. Every gesture that can REFUSE reports through here:
		// an action that silently does nothing reads as a bug, and the reason is usually specific
		// enough ("a value leaves this selection and comes back") that a fixed message could not say it.
		void noteMessage(Issue::Severity severity, std::string message)
		{
			recentIssue = Issue::note(severity, std::move(message));
			recentIssueFrames = 240; // ~4 s at 60fps
		}

		void noteRejectedConnect()
		{
			noteMessage(Issue::Severity::Warning, "Rejected connection: incompatible types or a cycle");
		}

		// An edit gesture inside a linked group. Fired when the user actually TRIES something, because
		// a refusal that just does nothing reads as a bug — the passive marker on the canvas says the
		// state, this says why the thing you just did had no effect.
		void noteReadOnlyEdit()
		{
			noteMessage(Issue::Severity::Info, "This group is linked - edit its template to change it");
		}

		// Documents to come back to, innermost last — pushed by Edit Template…, popped by the return.
		// A stack rather than a single slot because a template may itself link one.
		std::vector<std::filesystem::path> returnStack;
		// The breadcrumb's document crumbs, consumed by the menu bar (which owns document swaps) later
		// in the same frame. `returnRequest` is the index in returnStack to go back to.
		std::optional<std::size_t> returnRequest;
		bool editTemplateRequested = false;

		// --- Document + pending load ---
		// The file the graph was last saved-to / opened-from — plain Save writes here (no dialog); empty
		// until a Save As / Open sets it, and cleared by New.
		std::filesystem::path currentPath;
		// What carries over to the next run: the document to reopen, the Open Recent list, and where the
		// file dialogs should start. Loaded by MainWindow at startup, updated by the menu bar on every
		// Open / Save, and written back on shutdown.
		Session session;
		// What the open document says about itself — its run trigger (Live / On commit / Manual). The
		// one live owner: MainWindow hands the trigger to the run pump each frame, Save writes these,
		// and only New and Open replace them (pendingOptions below). Changing one marks the document
		// dirty but is NOT an undo step, so an undo or a template reload leaves them alone.
		DocumentOptions options;
		bool dirty = false; // unsaved changes since the last save / load / new (drives the discard guard)
		// Every New, Open and Quit goes through this. With unsaved changes the swap waits here until the
		// unsaved-changes modal answers it (Save / Discard / Cancel); a Save that does not go through
		// cancels the swap (lain::editor's rule, shared with every editor).
		lain::editor::DocumentGuard<PendingSwap> guard;

		// Mark that the graph document changed this frame (any topology / param / name edit). Sets the
		// unsaved-changes flag AND asks for an undo snapshot; the snapshot is deferred to end of frame
		// and only taken once no widget is active (so a param drag coalesces into one history entry).
		void markChanged()
		{
			dirty = true;
			pendingSnapshot = true;
		}

		// --- Undo / redo ---
		// The graph-document history (snapshot per committed edit). MainWindow drives it: it pushes a
		// snapshot at end of frame when pendingSnapshot is set and no widget is active, and restores a
		// state through the pending-load path below on Undo/Redo.
		lain::editor::UndoStack undo;
		bool pendingSnapshot = false; // an edit is awaiting its end-of-frame snapshot (coalesces drags)

		// Pending Load: applied at the END of onRender (after every panel drew with the current graph),
		// so replacing the app's graph never dangles the in-flight `graph` reference. The loaded canvas
		// layout is re-applied on the next frame's position-seed pass. An Undo/Redo restore reuses this
		// same path (loadedGraph + pendingLayout + loadRequested).
		bool loadRequested = false;
		std::unique_ptr<lain::flow::Graph> loadedGraph;
		// The whole tree's layout, since a loaded document carries positions for every level. Applying
		// it also resets the active path to the root: a swap remaps every NodeId, so any path into the
		// old graph is meaningless.
		lain::flow::serialize::EditorTree pendingLayout;
		// Set alongside a New/Open swap, never a restore: the options of the document coming in (New's
		// are the defaults; Open's were read from the file by takeDocumentOptions). Applied with the
		// swap, so the trigger changes in the same frame as the document it belongs to — and before the
		// run pump, so a Manual document swapped in does not run.
		std::optional<DocumentOptions> pendingOptions;
		// Set alongside a New/Open swap (not an Undo/Redo restore): the freshly-established document to
		// re-baseline the undo history with once the swap is applied. Its presence is what tells the
		// swap handler "this is a new document → reset history" vs "this is a restore → keep history".
		std::optional<lain::data::Value> pendingBaseline;
		// Nodes to re-select after an Undo/Redo swap. Plain ids: a restore rebuilds the graph from a
		// document, and a document RESTORES identity (ADR-0011), so the ids on the far side are the
		// same ones. Captured before the restore, applied after the swap re-seeds; without it a param
		// undo would drop the canvas selection (and so the selection-driven Inspector). Empty on
		// New/Open, which clear the selection instead.
		std::vector<lain::flow::NodeId> pendingReselect;
		// The active path to restore after an Undo/Redo swap — also plain ids, for the same reason.
		// Absent on New/Open, which go back to the root because the document itself changed. Without
		// this, undoing an edit made INSIDE a group threw the user back out to the root, away from
		// what they just undid.
		std::optional<lain::flow::EvalPath> pendingPath;
	};
} // namespace flowview
