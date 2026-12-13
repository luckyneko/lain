#pragma once

#include "appcontext.h"
#include "gizmo.h"
#include "orbit.h"

#include <lain/gui/context.h>
#include <lain/gui/frametexture.h>
#include <lain/render/camera.h>
#include <lain/render/overlay.h>
#include <lain/render/renderer.h>
#include <lain/render/scene.h>
#include <lain/render/target.h>
#include <lain/rigplan/realisation.h>
#include <lain/rigplan/scene.h>

#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmRenderer.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rigplan
{
	// The Viewport: the designer's own view of the plan as it was meant (CONTEXT.md, "Viewport"), drawn on
	// the device through lain::render and shown through a frame-resolved texture (gui::FrameTexture), with
	// its overlays and the floor grid over it. Navigated Maya style: Alt+LMB orbits, Alt+MMB or
	// Alt+Shift+LMB pans, Alt+RMB or Alt+Ctrl+LMB dollies, and the wheel zooms. A click picks, and
	// ImGuizmo moves what is selected (W moves, E turns, Ctrl snaps): a mover at the frame shown, which
	// keys it there (gizmo.h), and a drag pauses playback.
	//
	// A room is drawn as a dollhouse: each of its surfaces the eye is outside of is left out (cutaway()),
	// so the rig inside is seen from any side. It owns the renderer, which holds the plan's scene on the
	// device, and a display target for each frame in flight, and releases the targets in release(), before
	// the device goes. It reads the
	// plan's assets from the one set every pane shares (PlanAssets, in the AppContext), which never waits
	// on asset work (ADR-0025's rule, carried to rigplan): until a bake, a board drawn or a mesh read
	// lands, the Viewport draws what it had, or a surface a flat mid grey.
	class ViewportPane
	{
	public:
		ViewportPane(acm::Device& device, lain::gui::Context& gui);
		ViewportPane(const ViewportPane&) = delete;
		ViewportPane& operator=(const ViewportPane&) = delete;
		~ViewportPane();

		// The pane: the picture, and what the mouse and the keys do to the view and the plan.
		void draw(AppContext& ctx);

		// After every pane has drawn and the plan's assets are brought up to date: when the plan's or the
		// assets' revision, the frame shown or Preview Light changed, the scene is built again and brought
		// to the device; then the overlays for this frame.
		void update(AppContext& ctx);

		// The frame's pre-pass: the view recorded into its texture, before the frame's draw pass shows it.
		void record(acm::CommandBuffer& cmd, std::uint32_t frame);

		// Lets go of the GPU state, before the device goes.
		void release();

	private:
		void frameView(const AppContext& ctx, bool selected); // Frame All, or Frame Selected
		void navigate(const lain::math::Vec2d& sizePixels);

		acm::Device& m_device;
		lain::render::Renderer m_renderer;
		// A display for each frame in flight, by acm::Renderer's frame index, since a frame may still be
		// showing its picture while the next is drawn. A frame's is replaced only by one recorded into, so
		// a frame shows the last picture it drew until it draws another.
		std::array<std::shared_ptr<const lain::render::Target>, acm::Renderer::MaxFramesInFlight> m_targets;
		lain::gui::FrameTexture m_texture;
		std::vector<std::string> m_problems; // why the Viewport cannot draw at all

		// The revisions of the plan and its assets the scene was built from, the frame it shows, and what it
		// drew. ~0 is no build yet: a revision starts at 0 before any plan is seen.
		std::uint64_t m_builtPlan = ~std::uint64_t(0);
		std::uint64_t m_builtAssets = ~std::uint64_t(0);
		std::size_t m_builtFrame = 0;
		bool m_builtPreviewLight = false;
		lain::rigplan::NominalLayout m_layout;
		// The plan's whole scene, which framing and the selection's outline read, and the cutaway of it from
		// the eye, which is picked, and drawn as m_drawn with the Viewport's background and Preview Light:
		// built again only when a wall goes or comes back.
		lain::rigplan::SceneResult m_fullScene;
		lain::rigplan::SceneResult m_scene;
		lain::render::Scene m_drawn;
		std::vector<bool> m_cut;
		// Why the last frame recorded nothing (the scene refused, say), its texture still showing the
		// picture before.
		std::vector<std::string> m_recordProblems;

		// The view, and what it draws over the scene: the overlays and the floor grid.
		lain::render::Overlay m_overlay;
		Orbit m_orbit;
		lain::render::Camera m_view;
		bool m_viewValid = false;
		std::uint64_t m_framedFor = ~std::uint64_t(0); // the AppContext::opened it framed all of

		GizmoMode m_mode = GizmoMode::Translate;
		bool m_local = false;
	};
} // namespace rigplan
