#pragma once

#include "edits.h"

#include <lain/data/data.h>
#include <lain/data/value.h>
#include <lain/editor/undo.h>
#include <lain/rigplan/rigplan.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rigplan
{
	// The rig plan open in the editor, where it lives, whether it has unsaved changes, and its history.
	//
	// `plan` is edited in place, by anyone, and nobody says that they did: settle(), once a frame, compares
	// the plan with the one it last saw. So what is told of the plan here (its revision, its problems,
	// whether it is dirty, what can be undone) is as of the last settle, and an edit shows in it at the end
	// of the frame it was made in. undo(), redo() and save() look at the plan as it stands first, so none
	// of them loses an edit made since.
	//
	// ADR-0027 is applied where the plan meets a FILE, and nowhere else: readPlan reads a document's
	// paths against its own folder and save writes them relative to it, while an undo snapshot is the plan
	// as it is held, every path absolute, since an undo meets no file. So an undo needs no idea where the
	// document lives, and moving one between folders rebases nothing in its history.
	class Document
	{
	public:
		// `plan` as it was read from `path`, or never saved with none: nothing unsaved, and a history started
		// at it.
		explicit Document(lain::rigplan::RigPlan plan, std::filesystem::path path = {});

		// Moved and never copied: two documents at one revision could each be edited into another plan.
		Document(Document&&) = default;
		Document& operator=(Document&&) = default;

		lain::rigplan::RigPlan plan;

		// Where the document lives: absolute, and empty for a plan never saved.
		const std::filesystem::path& path() const { return m_path; }

		// Once a frame, when everyone who edits the plan has had their say. A plan that changed is dirty and
		// has a new revision; the change becomes a step of history once no `gesture` is under way (a drag, or
		// typing into a field), so a gesture is one step however many frames it changed the plan for, and none
		// when it came back to where it started.
		void settle(bool gesture);

		// Another number exactly when the plan is another: never 0, and never one another Document has had, so
		// whoever built from a revision is up to date while it stands, a New or an Open included.
		std::uint64_t revision() const { return m_revision; }

		// What rigplan::check says of the plan.
		const std::vector<lain::rigplan::PlanDiagnostic>& problems() const { return m_problems; }

		// Changed since it was opened, made or saved: what the unsaved-changes guard asks.
		bool dirty() const { return m_dirty; }

		// Steps the plan back or forward through its history, leaving it with unsaved changes. The selection
		// is the caller's, by identity, so it survives a step; one whose object the step removed no longer
		// exists() in the plan. False, changing nothing, when there is no step to take. An edit not yet a step
		// becomes one first, so an undo takes back that edit, and after it there is nothing to redo.
		bool canUndo() const { return m_unrecorded || m_history.canUndo(); }
		bool canRedo() const { return !m_unrecorded && m_history.canRedo(); }
		bool undo();
		bool redo();

		// Writes the plan to `path` as a rig plan document, its paths relative to the folder `path` is in where
		// they are inside it (ADR-0027), so a plan written where it was read writes the same bytes. On success
		// the document lives at `path` and has nothing unsaved. Returns why it could not be written, or empty;
		// after a failed write it lives where it did, with its changes still unsaved.
		std::vector<std::string> save(const std::filesystem::path& path);

	private:
		// Compares the plan with the one last seen, and when it is another takes it in: a new revision, its
		// problems, unsaved work, and a step of history to record. A plan equals itself whatever it holds.
		void look();
		bool restore(const lain::data::Value& state);

		std::filesystem::path m_path;
		lain::data::Value m_seen; // the plan as last looked at (rigPlanToValue)
		std::uint64_t m_revision = 0;
		std::vector<lain::rigplan::PlanDiagnostic> m_problems;
		bool m_dirty = false;
		bool m_unrecorded = false; // m_seen is still to become a step of history
		lain::editor::UndoStack m_history;
	};

	// What a New plan starts as: the default Room (8 x 6 x 3 m, a flat grey) and one specification of
	// each kind, so a camera can be placed at once: a 1280 x 720 sensor of 2 um pixels, a 4 mm lens, the
	// camera they make, and a spot light. No mounts.
	lain::rigplan::RigPlan newPlan();

	// A new, untitled document holding newPlan().
	Document newDocument();

	// The rig plan document at `path`, its paths read against its own folder (ADR-0027): the ONE way a
	// plan is read from a file, by `rigplan render` and the editor alike. Each problem names the file.
	// Needs the data codecs registered.
	lain::data::StrictRead<lain::rigplan::RigPlan> readPlan(const std::filesystem::path& path);

	// The document at `path`, opened. None, with every reason, when it does not read.
	lain::data::StrictRead<Document> openDocument(const std::filesystem::path& path);

	// The specification catalogue document (CONTEXT.md, "Specification catalogue") at `path`: its
	// specifications, or every reason there are none, each naming the file, one of which is that no file is
	// there. A catalogue holds no paths, so nothing in it is read against a folder. Needs the data codecs
	// registered.
	lain::data::StrictRead<lain::rigplan::Specifications> readCatalogue(const std::filesystem::path& path);

	// Saves the specification `kind` `name` of `specifications` out to the catalogue at `path` (saveOut,
	// edits.h), which is written when it is Saved: a new catalogue where no file is. A file there that does
	// not read as a catalogue is Refused and left as it was, byte for byte, since writing over it would
	// lose whatever it holds; a clash with no answer writes nothing. Saving out is not an edit of the
	// plan, so it is no step of its history.
	SaveOutResult saveCatalogue(const std::filesystem::path& path, const lain::rigplan::Specifications& specifications, SpecificationKind kind,
								const std::string& name, std::optional<ClashAnswer> answer);
} // namespace rigplan
