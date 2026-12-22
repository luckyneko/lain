#include "lain/render/renderer.h"

#include "assets.h"
#include "blocks.h"
#include "buffers.h"
#include "checks.h"
#include "markdrawing.h"
#include "markprogram.h"
#include "modelrays.h"
#include "remapdrawing.h"
#include "remapprogram.h"
#include "scenedrawing.h"
#include "sceneprogram.h"
#include "view.h"

#include <lain/image/transfercurve.h>

#include <archimedes/acmCommandPool.h>
#include <archimedes/acmError.h>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace lain::render
{
	struct Renderer::State
	{
		explicit State(acm::Device& device);

		// Records a render into `cmd`, waiting for the camera's ray table when `wait`.
		Result record(acm::CommandBuffer& cmd, Target& target, const Scene& scene, const Camera& camera, const Draw& draw, bool wait);

		acm::Device* device;
		detail::SceneProgram surfaces;
		detail::MarkProgram marks;
		detail::RemapProgram remap;
		detail::Assets assets;
		detail::ModelRays rays;

		// Scratch, each used again by the next render that wants it the same size.
		detail::RemapScratch tiles;
		Target distances; // how far the scene is, which hides a Draw's marks

		acm::CommandPool pool; // what a render that submits itself records into
		acm::Error error;	   // why it can draw nothing, or nothing
	};

	static Result refused(std::string reason)
	{
		return {Result::Status::Refused, std::move(reason)};
	}

	static Result deviceRefused(const std::string& what, const acm::Error& error)
	{
		return refused("the device refused " + what + ": " + error.message());
	}

	Renderer::State::State(acm::Device& of)
		: device(&of)
		, surfaces(of)
		, marks(of)
		, remap(of)
		, assets(of)
		, rays(of)
		, distances(of, Target::Kind::Distance)
		, pool(of.createCommandPool())
	{
		detail::keepFirst(error, {surfaces.error(), marks.error(), remap.error(), assets.error(), pool.error()});
		if (error)
			error = acm::Error("the device refused the renderer: " + error.message());
		if (!of.valid()) // what an invalid device makes is invalid too, and says no more than that
			error = acm::Error("the renderer was made on no device");
	}

	Renderer::Renderer(acm::Device& device)
		: m(std::make_unique<State>(device))
	{
	}

	Renderer::~Renderer() = default;

	// What a `kind` target is cleared to before a scene is drawn into it: the background, with alpha 0 so
	// coverage reads back; or no surface, for distances; or, for a display, the background as the shaders
	// encode it, opaque.
	static std::array<float, 4> clearOf(Target::Kind kind, const image::ColorRGBf& background)
	{
		switch (kind)
		{
			case Target::Kind::Distance:
				return {kNoSurface, 0.0f, 0.0f, 0.0f};
			case Target::Kind::Display:
			{
				const image::TransferCurve srgb = image::transferCurve(image::ColorSpace::sRGB);
				const auto encoded = [&](float c)
				{ return srgb.fromLinear(std::clamp(c, 0.0f, 1.0f)); };
				return {encoded(background.r), encoded(background.g), encoded(background.b), 1.0f};
			}
			case Target::Kind::Light:
				break;
		}
		return {background.r, background.g, background.b, 0.0f};
	}

	// Opens a rendering scope over the whole of `target`.
	static void beginDrawing(acm::CommandBuffer& cmd, const Target& target, const image::ColorRGBf& background)
	{
		const std::array<float, 4> clear = clearOf(target.kind(), background);
		cmd.beginRendering(target.picture(), clear[0], clear[1], clear[2], clear[3]);
		cmd.setViewportAndScissor(target.picture().extent());
	}

	Result Renderer::State::record(acm::CommandBuffer& cmd, Target& target, const Scene& scene, const Camera& camera, const Draw& draw, bool wait)
	{
		// Everything that can be refused comes before a command is recorded or the target is touched.
		if (error)
			return refused(error.message());
		if (const acm::Error failed = cmd.error())
			return refused("the command buffer has already failed: " + failed.message());
		if (std::string problem = detail::renderProblem(target, scene, camera, draw); !problem.empty())
			return refused(std::move(problem));
		assets.prune();
		const Target::Kind kind = target.kind();
		const camera::ImageGeometry image = camera.model.image();

		// The views the scene is seen from: a ray table's tiles, or the camera's own.
		std::optional<detail::RemapDrawing> remapped;
		std::vector<detail::FrameConstants> views;
		if (detail::distorted(camera) || (kind == Target::Kind::Light && target.samples() > 1))
		{
			if (!rays.ready(camera.model, wait))
				return {Result::Status::Building};
			if (rays.error())
				return refused("the camera cannot be drawn through: " + rays.error().message());
			const std::shared_ptr<const detail::DeviceRayTable>& table = rays.table();
			for (const detail::RayTable::Tile& tile : table->tiles)
			{
				const detail::View view = table->faces[tile.face].view(camera.worldFromCamera, camera.nearPlane, camera.farPlane, tile.first, tile.last);
				views.push_back(detail::frameConstants(view, scene.ambient, scene.lights.size(), false));
			}
			if (const acm::Error refusal = tiles.fit(*device, *table))
				return deviceRefused("the drawing", refusal);
			remapped.emplace(*device, remap, tiles, table);
			if (remapped->error())
				return deviceRefused("the drawing", remapped->error());
		}
		const detail::View own{camera.worldFromCamera, image, camera.model.intrinsics(), camera.nearPlane, camera.farPlane};
		const std::uint32_t ownView = std::uint32_t(views.size()); // after the tiles'
		views.push_back(detail::frameConstants(own, scene.ambient, scene.lights.size(), kind == Target::Kind::Display));

		const detail::SceneDrawing surfacesDrawn(*device, surfaces, assets, scene, views);
		if (surfacesDrawn.error())
			return refused(surfacesDrawn.error().message());

		std::optional<detail::MarkDrawing> marksDrawn;
		if (!draw.marks().empty())
		{
			if (const acm::Error refusal = distances.resize(image))
				return deviceRefused("the scene's distances", refusal);
			marksDrawn.emplace(*device, marks, draw, surfacesDrawn.views(), ownView, distances.picture().texture());
			if (marksDrawn->error())
				return refused(marksDrawn->error().message());
		}
		if (const acm::Error refusal = target.resize(image))
			return deviceRefused("the target's picture", refusal);

		// Recorded without checking each call: the command buffer keeps the first error.
		if (marksDrawn)
		{
			beginDrawing(cmd, distances, scene.background);
			surfacesDrawn.record(cmd, surfaces.pipeline(Target::Kind::Distance), ownView);
			cmd.endRendering();
		}
		if (remapped)
			remapped->record(cmd, remap, surfacesDrawn, surfaces.pipeline(Target::Kind::Light), scene.background, target.samples());
		beginDrawing(cmd, target, scene.background);
		if (remapped)
			remapped->resolve(cmd, remap, kind, target.samples());
		else
			surfacesDrawn.record(cmd, surfaces.pipeline(kind), ownView);
		if (marksDrawn)
			marksDrawn->record(cmd, marks, kind);
		cmd.endRendering();
		if (const acm::Error failed = cmd.error())
			return deviceRefused("the drawing", failed);
		return {Result::Status::Drawn};
	}

	Result Renderer::render(acm::CommandBuffer& cmd, Target& target, const Scene& scene, const Camera& camera, const Draw& draw)
	{
		return m->record(cmd, target, scene, camera, draw, false);
	}

	Result Renderer::render(Target& target, const Scene& scene, const Camera& camera, const Draw& draw)
	{
		if (m->error)
			return refused(m->error.message());
		acm::CommandBuffer cmd = m->pool.allocate();
		if (const acm::Error error = cmd.valid() ? cmd.begin() : cmd.error())
			return deviceRefused("a command buffer", error);
		Result result = m->record(cmd, target, scene, camera, draw, true);
		const acm::Error ended = cmd.end();
		if (!result.drawn())
			return result;
		if (ended)
			return deviceRefused("the drawing", ended);
		if (const acm::Error error = m->device->submitSync(cmd))
			return refused("the device failed the drawing: " + error.message());
		return result;
	}
} // namespace lain::render
