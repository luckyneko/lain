#pragma once

#include "lain/render/camera.h"
#include "lain/render/overlay.h"
#include "lain/render/scene.h"
#include "lain/render/target.h"
#include "lain/render/types.h"

#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDevice.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lain::render
{
	// The raster renderer (ADR-0028) on one device: its pipelines built once, then any number of scenes
	// drawn, each seen by a Camera into a Target. One verb does every drawing, whatever the camera's lens
	// and whatever the target holds: record. A pinhole draws the scene directly; a camera model draws its
	// ray table's intermediate image tile by tile and remaps it, a capture render, all in the one command
	// buffer.
	//
	// It brings what it draws to the device itself. A mesh or a texture is copied there the first time
	// it is drawn, and held while anything still holds what it was copied from, which it knows by
	// pointer: an asset is immutable while a shared_ptr<const> names it. So is a camera model, whose ray
	// table it builds on the task pool the first time a camera through it is asked about (ready, prepare,
	// record), and holds, with its device copy, while the model is held. A texture is kept as
	// 8-bit sRGB RGBA, which the device decodes to linear light before it filters; one already so goes up
	// as it is, and any other is converted on the thread that draws, which is nearly all its first drawing
	// costs (an 8192 x 8192 linear texture took 0.75 s on Metal, 0.03 s once converted). So a host on a
	// frame loop converts its textures elsewhere first (image::convert to RGBA8 and sRGB). The rest of a
	// scene (its placements, materials and lights) is written when the scene differs from those drawn
	// lately, so a scene drawn again unchanged costs nothing, and one changed by a frame costs only what
	// changed.
	//
	// What it needs to draw into a target (the camera's constants, the descriptor sets that read them,
	// an overlay's marks, a capture's intermediate image and sums) it holds for that target, and lets go
	// of once the target is gone. So any number of panes may share one renderer, each with targets of
	// its own.
	//
	// A renderer is used from one thread at a time. The device must outlive it.
	class Renderer
	{
	public:
		explicit Renderer(acm::Device& device);
		Renderer(Renderer&&) noexcept;
		Renderer& operator=(Renderer&&) noexcept;
		~Renderer();

		// Whether it can draw, and why not: the device is not usable, or refused a pipeline.
		bool valid() const;
		const std::vector<std::string>& problems() const;

		// Whether `camera` can be drawn without waiting: a pinhole always can, and a camera model once its
		// ray table is built, or refused. Until then this starts building it on the task pool, if it had
		// not started, and answers false. So a host on a frame loop asks each frame and draws once it is
		// true, never waiting on the pool there, where a wait can take up other work queued on it. A
		// camera that cannot be drawn at all answers true, and record says why.
		bool ready(const Camera& camera);

		// Makes ready what `camera` needs, waiting for it: a camera model's ray table, built on the task
		// pool, with tiles no larger than the device draws. Returns why the camera cannot be drawn, or
		// empty: Camera::problems, or the table refused, when a pixel corner has no ray or the corners
		// interpolate the model worse than the settings' tolerance. record and render prepare their camera
		// themselves; this is for a host that wants a refusal before it draws anything.
		std::vector<std::string> prepare(const Camera& camera);

		// Records `scene` seen by `camera`, with `overlay` over it, into `target`, in `cmd` outside any
		// rendering scope: depth tested, each pixel what the target's kind holds. The target is then ready
		// to sample later in `cmd`. What `scene` and `camera` name that the renderer holds no copy of is
		// copied to the device first, and that waits for the device; a scene drawn lately costs nothing.
		//
		// Returns why nothing was recorded, or empty: the renderer, the target, the scene, the camera or
		// the overlay cannot be drawn (Target::problems, Scene::problems, Camera::problems,
		// Overlay::problems, prepare); the target is not the camera's image size; the camera's lens is a
		// model and the target holds distances or there is an overlay, which a capture never records; the
		// target holds distances and there is an overlay; or the device refused. The target then keeps
		// what it last held. A camera model whose ray table is still being built is waited for (ready).
		//
		// What the drawing reads stays held until the target is recorded into again or is gone, and the
		// target must outlive the submission of `cmd`.
		std::vector<std::string> record(acm::CommandBuffer& cmd, const std::shared_ptr<const Target>& target, const Scene& scene,
										const Camera& camera, const Overlay& overlay = {});

		// `scene` seen by `camera` into a new target of `kind` the camera's image size, submitted, waited
		// for and read back (Target::read): what a measurement wants. Refused as record() refuses.
		RenderResult render(const Scene& scene, const Camera& camera, Target::Kind kind = Target::Kind::Light);

		// How many meshes, textures and ray tables it has on the device.
		struct DeviceCopies
		{
			std::size_t meshes = 0;
			std::size_t textures = 0;
			std::size_t rayTables = 0;
		};

		// What it has copied to the device since it was made.
		DeviceCopies uploaded() const;

		// What it holds there now. It lets go of a copy when it next brings something new to the device
		// after the last thing holding the copy's source (for a ray table, its camera model) has let go
		// of it; each of the few scenes it drew last holds its own assets.
		DeviceCopies held() const;

	private:
		struct State;
		std::unique_ptr<State> m;
	};
} // namespace lain::render
