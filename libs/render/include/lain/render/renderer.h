#pragma once

#include "lain/render/camera.h"
#include "lain/render/draw.h"
#include "lain/render/scene.h"
#include "lain/render/target.h"

#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDevice.h>

#include <memory>
#include <string>

namespace lain::render
{
	// What became of a render, and the one way to learn why nothing was drawn.
	struct [[nodiscard]] Result
	{
		enum class Status
		{
			Drawn,
			Building, // the camera's ray table is still being built: render again next frame
			Refused,  // it cannot be drawn as it is
		};

		Status status = Status::Refused;
		std::string reason = {}; // for a person, the first thing found wrong; empty unless refused

		bool drawn() const { return status == Status::Drawn; }
	};

	// Draws meshes: a Scene seen by a Camera into a Target, with a Draw over it.
	//
	// An undistorted camera is rasterised directly. A distorted one, or a Light target of several samples a
	// pixel, is drawn through a ray table of the camera's model (ADR-0028), which is slow to build: it is
	// built on the task pool the first time the model is drawn through, and kept until another model needs
	// one, so moving a camera builds nothing. A renderer draws through one such model at a time: two taking
	// turns belong on two renderers, since on one, drawn into a host's frames, neither may ever be ready.
	//
	// Not drawn yet through a distorted camera, and so refused: a Distance target, and a Draw. Refused too are
	// a Draw into a Distance target, since a mark is not a surface, and a model so strongly distorted for its
	// resolution that its ray table would misplace a pixel.
	//
	// Panes may share one renderer, from one thread at a time. They share its scratch too, as large as their
	// pictures, which is made again whenever one asks for another size than the last did. The device must
	// outlive it.
	class Renderer
	{
	public:
		// A device that refuses it is reported by every render.
		explicit Renderer(acm::Device& device);
		Renderer(const Renderer&) = delete;
		Renderer& operator=(const Renderer&) = delete;
		~Renderer();

		// For a host with a frame to draw: records into `cmd`, outside any rendering scope, and `target` holds
		// the picture once `cmd` has run. It does not wait for a ray table on the pool, but answers Building
		// (with no pool running, it builds it there and then); it does wait for the device to take in a
		// texture it has not seen, or a mesh. Refused or Building, the target keeps the picture it had, unless
		// the recording itself failed, which may leave it a new one with nothing in it. Everything it recorded
		// is kept alive by `cmd`, so nothing passed in need outlive the call.
		Result render(acm::CommandBuffer& cmd, Target& target, const Scene& scene, const Camera& camera, const Draw& draw = {});

		// For a host with no frame to keep up with: the same, submitted and waited for, ray table and all, so
		// it is never Building and `target` can be read at once.
		Result render(Target& target, const Scene& scene, const Camera& camera, const Draw& draw = {});

	private:
		struct State;
		std::unique_ptr<State> m;
	};
} // namespace lain::render
