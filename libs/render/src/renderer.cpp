#include "lain/render/renderer.h"

#include "assets.h"
#include "blocks.h"
#include "capturebinding.h"
#include "captureprogram.h"
#include "markbinding.h"
#include "markprogram.h"
#include "raytable.h"
#include "scenebinding.h"
#include "sceneprogram.h"

#include <lain/image/transfercurve.h>
#include <lain/string/format.h>

#include <archimedes/acmCommandPool.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <utility>
#include <variant>

namespace lain::render
{
	struct Renderer::State
	{
		// What the renderer holds to draw into one target, and lets go of once the target is gone.
		struct Drawing
		{
			std::weak_ptr<const Target> target; // tells the target from another made where it stood
			detail::SceneBinding scene;
			detail::MarkBinding marks;
			detail::CaptureBinding capture;
		};

		acm::Device* device = nullptr;
		std::vector<std::string> problems;
		std::optional<detail::SceneProgram> surfaces;
		std::optional<detail::MarkProgram> marks;
		std::optional<detail::CaptureProgram> capture;
		std::optional<detail::AssetCache> assets;
		std::map<const Target*, Drawing> drawings;

		// What render() records into, and the target it drew into last, used again while the next is the
		// same kind and size, so a run of measurements makes no picture and no drawing state anew.
		acm::CommandPool pool;
		std::shared_ptr<Target> rendered;
	};

	Renderer::Renderer(acm::Device& device)
		: m(std::make_unique<State>())
	{
		m->device = &device;
		if (!device.valid())
		{
			m->problems.push_back("the device is not usable");
			return;
		}
		m->surfaces.emplace(device);
		m->marks.emplace(device);
		m->capture.emplace(device);
		m->assets.emplace(device);
		m->pool = device.createCommandPool();
		for (const acm::Error& error : {m->surfaces->error(), m->marks->error(), m->capture->error(), m->pool.error()})
		{
			if (error)
			{
				m->problems.push_back("the device refused the renderer: " + error.message());
				return;
			}
		}
	}

	Renderer::Renderer(Renderer&&) noexcept = default;
	Renderer& Renderer::operator=(Renderer&&) noexcept = default;
	Renderer::~Renderer() = default;

	bool Renderer::valid() const
	{
		return m && m->problems.empty(); // false once moved from
	}

	const std::vector<std::string>& Renderer::problems() const
	{
		return m->problems;
	}

	bool Renderer::ready(const Camera& camera)
	{
		const ModelLens* lens = std::get_if<ModelLens>(&camera.lens());
		if (!valid() || !lens || !camera.problems().empty())
			return true;
		return m->assets->ready(*lens);
	}

	std::vector<std::string> Renderer::prepare(const Camera& camera)
	{
		if (!valid())
			return m ? m->problems : std::vector<std::string>{"the renderer was moved from"};
		std::vector<std::string> problems = camera.problems();
		const ModelLens* lens = std::get_if<ModelLens>(&camera.lens());
		if (!problems.empty() || !lens)
			return problems;
		return m->assets->prepare(*lens);
	}

	Renderer::DeviceCopies Renderer::uploaded() const
	{
		return m->assets ? m->assets->uploaded() : DeviceCopies{};
	}

	Renderer::DeviceCopies Renderer::held() const
	{
		return m->assets ? m->assets->held() : DeviceCopies{};
	}

	// Why `target` cannot take `camera`'s picture with `overlay`, or empty.
	static std::vector<std::string> pairingProblems(const Target& target, const Camera& camera, const Overlay& overlay)
	{
		std::vector<std::string> problems;
		const camera::ImageGeometry size = target.size();
		const camera::ImageGeometry image = camera.image();
		if (!(size == image))
			problems.push_back(string::format("the target is {} x {}, and the camera's image {} x {}", size.width, size.height, image.width, image.height));
		const bool model = std::holds_alternative<ModelLens>(camera.lens());
		const bool distances = target.kind() == Target::Kind::Distance;
		if (model && distances)
			problems.push_back("a capture through a camera model records light, not distances");
		if (model && !overlay.empty())
			problems.push_back("a capture through a camera model takes no overlay");
		if (distances && !overlay.empty())
			problems.push_back("a target of distances takes no overlay");
		return problems;
	}

	// What a `kind` target is cleared to before `scene` is drawn into it: the background, with alpha 0 so
	// coverage reads back; or no surface, for distances; or, for a display, the background as the shaders
	// encode, opaque.
	static std::array<float, 4> clearOf(Target::Kind kind, const detail::DeviceScene& scene)
	{
		const image::ColorRGBf& b = scene.background;
		switch (kind)
		{
			case Target::Kind::Distance:
				return {kNoSurface, 0.0f, 0.0f, 0.0f};
			case Target::Kind::Display:
			{
				const image::TransferCurve srgb = image::transferCurve(image::ColorSpace::sRGB);
				const auto encoded = [&](float c)
				{ return srgb.fromLinear(std::clamp(c, 0.0f, 1.0f)); };
				return {encoded(b.r), encoded(b.g), encoded(b.b), 1.0f};
			}
			case Target::Kind::Light:
				break;
		}
		return {b.r, b.g, b.b, 0.0f};
	}

	// Records what `bound` and `overlaid` were bound to, seen through a pinhole, into `target`: the scene's
	// distances first when there is an overlay, which hide its marks, then the scene and the overlay over
	// it.
	static acm::Error recordPinhole(acm::CommandBuffer& cmd, const detail::SceneProgram& surfaces, const detail::MarkProgram& marks,
									const detail::SceneBinding& bound, const detail::MarkBinding& overlaid, const detail::DeviceScene& scene,
									const Overlay& overlay, const Target& target)
	{
		const camera::ImageGeometry size = target.size();
		const acm::Extent2D extent{size.width, size.height};
		const Target::Kind kind = target.kind();
		if (!overlay.empty())
		{
			if (acm::Error error = cmd.beginRendering(overlaid.distances(), kNoSurface, 0.0f, 0.0f, 0.0f))
				return error;
			acm::Error drawn = cmd.setViewportAndScissor(extent);
			if (!drawn)
				drawn = bound.record(cmd, surfaces.pipeline(Target::Kind::Distance), 0);
			// Closed whatever happened, so a refusal leaves no scope open.
			const acm::Error ended = cmd.endRendering();
			if (drawn || ended)
				return drawn ? drawn : ended;
		}

		const std::array<float, 4> clear = clearOf(kind, scene);
		if (acm::Error error = cmd.beginRendering(target.renderTarget(), clear[0], clear[1], clear[2], clear[3]))
			return error;
		acm::Error drawn = cmd.setViewportAndScissor(extent);
		if (!drawn)
			drawn = bound.record(cmd, surfaces.pipeline(kind), 0);
		if (!drawn && !overlay.empty())
			drawn = overlaid.record(cmd, marks, kind, overlay);
		const acm::Error ended = cmd.endRendering();
		return drawn ? drawn : ended;
	}

	std::vector<std::string> Renderer::record(acm::CommandBuffer& cmd, const std::shared_ptr<const Target>& target, const Scene& scene,
											  const Camera& camera, const Overlay& overlay)
	{
		if (!valid())
			return m ? m->problems : std::vector<std::string>{"the renderer was moved from"};
		if (!target)
			return {"the target is missing"};
		std::vector<std::string> problems;
		for (const std::string& problem : target->problems())
			problems.push_back("the target: " + problem);
		for (const std::string& problem : camera.problems())
			problems.push_back(problem);
		for (const std::string& problem : overlay.problems())
			problems.push_back("the overlay's " + problem);
		if (!problems.empty())
			return problems;
		problems = pairingProblems(*target, camera, overlay);
		if (!problems.empty())
			return problems;

		acm::Device& device = *m->device;
		detail::AssetCache::SceneResult uploaded = m->assets->upload(scene);
		if (!uploaded.scene)
			return std::move(uploaded.problems);
		const detail::DeviceScene& gpu = *uploaded.scene;

		// The drawing state of targets that are gone goes with them; the target's own is made the first
		// time it is drawn into.
		for (auto at = m->drawings.begin(); at != m->drawings.end();)
		{
			if (at->second.target.expired())
				at = m->drawings.erase(at);
			else
				++at;
		}
		State::Drawing& drawing = m->drawings[target.get()];
		drawing.target = target;

		// Everything that can be refused before a command is recorded, so a refusal records nothing.
		if (const Pinhole* pinhole = std::get_if<Pinhole>(&camera.lens()))
		{
			const bool display = target->kind() == Target::Kind::Display;
			problems = drawing.scene.bind(device, *m->surfaces, uploaded.scene, {detail::frameConstants(gpu, camera, *pinhole, display)});
			if (!problems.empty())
				return problems;
			if (!overlay.empty())
			{
				const camera::ImageGeometry size = target->size();
				problems = drawing.marks.bind(device, *m->marks, overlay, drawing.scene.views(), acm::Extent2D{size.width, size.height});
				if (!problems.empty())
					return problems;
			}
			if (const acm::Error error = recordPinhole(cmd, *m->surfaces, *m->marks, drawing.scene, drawing.marks, gpu, overlay, *target))
				return {"the device refused the drawing: " + error.message()};
			return {};
		}

		detail::AssetCache::DeviceRayTableResult rays = m->assets->upload(std::get<ModelLens>(camera.lens()));
		if (!rays.table)
			return std::move(rays.problems);
		const detail::RayTable& table = *rays.table->source;
		// One view a tile, each the pinhole of its face that sees it.
		std::vector<detail::FrameConstants> views;
		views.reserve(table.tiles().size());
		for (const detail::RayTable::Tile& tile : table.tiles())
		{
			const Camera tileCamera = table.faces()[tile.face].camera(camera.worldFromCamera(), camera.depth(), tile.first, tile.last);
			views.push_back(detail::frameConstants(gpu, tileCamera, std::get<Pinhole>(tileCamera.lens()), false));
		}
		problems = drawing.scene.bind(device, *m->surfaces, uploaded.scene, views);
		if (!problems.empty())
			return problems;
		problems = drawing.capture.bind(device, *m->capture, std::move(rays.table));
		if (!problems.empty())
			return problems;
		if (const acm::Error error = drawing.capture.record(cmd, *m->capture, m->surfaces->pipeline(Target::Kind::Light), drawing.scene, table,
															gpu.background, *target))
			return {"the device refused the capture: " + error.message()};
		return {};
	}

	RenderResult Renderer::render(const Scene& scene, const Camera& camera, Target::Kind kind)
	{
		if (!valid())
			return {{}, m ? m->problems : std::vector<std::string>{"the renderer was moved from"}};
		// Its ray table first, if it has one, so a refused one allocates no target.
		std::vector<std::string> problems = prepare(camera);
		if (!problems.empty())
			return {{}, std::move(problems)};

		acm::Device& device = *m->device;
		const camera::ImageGeometry size = camera.image();
		if (!m->rendered || m->rendered->kind() != kind || !(m->rendered->size() == size))
		{
			m->rendered.reset();
			auto target = std::make_shared<Target>(device, kind, size);
			if (!target->valid())
				return {{}, target->problems()};
			m->rendered = std::move(target);
		}

		acm::CommandBuffer cmd = m->pool.allocate();
		if (!cmd.valid())
			return {{}, {"the device refused a command buffer: " + cmd.error().message()}};
		if (const acm::Error error = cmd.begin())
			return {{}, {"the device refused a command buffer: " + error.message()}};
		problems = record(cmd, m->rendered, scene, camera);
		const acm::Error ended = cmd.end();
		if (!problems.empty())
			return {{}, std::move(problems)};
		if (ended)
			return {{}, {"the device refused the drawing: " + ended.message()}};
		if (const acm::Error error = device.submitSync(cmd))
			return {{}, {"the device failed the drawing: " + error.message()}};

		image::Image picture = m->rendered->read();
		if (!picture.valid())
			return {{}, {"the picture could not be read back"}};
		return {std::move(picture), {}};
	}
} // namespace lain::render
