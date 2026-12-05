#pragma once

#include "appcontext.h"
#include "panes/graphpane.h"
#include "panes/inspectorpane.h"
#include "panes/interfacepane.h"
#include "panes/issuespane.h"
#include "panes/menubar.h"
#include "panes/previewpane.h"
#include "panes/statusbar.h"
#include "parameditors.h"
#include "previewcache.h"
#include "valueviews.h"

#include <lain/app/windowdelegate.h>
#include <lain/gui/context.h>

#include <memory>
#include <string>

namespace flowview
{
	// FlowviewApp, Issue, and the AppContext shared model live in appcontext.h.

	// The app's main window: it drives every pane (Graph canvas, Inspector, Interface, Preview,
	// Issues, menu bar) inside one docking layout. Owns its GUI resources (the lain::gui Context +
	// the per-port preview cache); it holds no app/graph state. Each hook reaches what it needs
	// from its Window argument — window.app() for the Application, and
	// window.app().getDelegate<FlowviewApp>().graph() for the scene it draws. The Inspector pane
	// shows each node's ports as text and a lain::image::Image output as a live thumbnail. The
	// Vulkan/ImGui plumbing of that thumbnail lives in lain::gui — this adapter only holds
	// gui::Texture handles keyed by pin. ImGui is single-threaded — every call here is on the
	// main/render thread.
	class MainWindow : public lain::app::WindowDelegate
	{
	public:
		bool onInit(lain::app::Window& window) override;
		void onRender(lain::app::Window& window, const lain::app::TimeState& time) override;
		// The close button goes through the document's guard, as Quit does: with unsaved work the window
		// stays open while the question is asked.
		bool onCloseRequested(lain::app::Window& window) override;
		void onShutdown(lain::app::Window& window) override;

	private:
		std::unique_ptr<lain::gui::Context> m_guiCtx;
		ParamEditors m_paramEditors; // type-keyed param editors (registered in onInit)
		ValueViews m_valueViews;	 // type-keyed value views: how a type is SHOWN (registered in onInit)
		PreviewCache m_previews;	 // one uploaded thumbnail per viewable port
		GraphPane m_canvas;			 // the node canvas + Nodes palette (owns the canvas style)
		MenuBarPane m_menuBar;		 // File / Add / View menu + shortcuts (its own pane)
		IssuesPane m_issues;		 // the Issues panel (validation + load issues)
		PreviewPane m_preview;		 // the Preview panel (clicked asset, full-size)
		InspectorPane m_inspector;	 // the per-node Inspector (params + ports)
		InterfacePane m_interface;	 // the Interface panel (graph I/O boundary)
		StatusBarPane m_statusBar;	 // the run status across the bottom of the window

		// Docking: seed the default dock layout on the next frame (first run / --reset-layout), and the
		// View ▸ Reset Layout request. Both re-stamp the default (gui::dock*); a saved ~/.flowview/imgui.ini wins.
		bool m_seedLayout = false;
		bool m_resetLayout = false;

		// A document swap happened at the end of last frame: drop its thumbnails at the top of this
		// one, never in the swap itself, which runs after the panes have drawn them (see onRender).
		bool m_dropPreviews = false;

		// Why the last frame was not drawn, so it is logged only when it changes.
		std::string m_renderError;

		// The shared model the panes read/write: graph-adjacent metadata, cross-pane signals, and the
		// document / pending-load state. The window owns it and hands panes a reference.
		AppContext m_ctx;
	};
} // namespace flowview
