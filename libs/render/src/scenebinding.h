#pragma once

// What one target needs to draw a scene: the views it is drawn from (a camera's constants, or one a tile
// of a capture), and a descriptor set per material that reads them with the scene's buffers. A renderer
// keeps one for each target it draws into. Private to lain::render.

#include "assets.h"
#include "blocks.h"
#include "lain/render/camera.h"
#include "sceneprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lain::render::detail
{
	class SceneBinding
	{
	public:
		// Ready to draw `scene` from each of `views`: the views written, and the sets made again when they
		// were made for another scene, or the views outgrew their buffer. It holds the scene until it is
		// bound to another, so what a recording of it reads stays on the device. Returns why not, or
		// empty.
		std::vector<std::string> bind(acm::Device& device, const SceneProgram& program, std::shared_ptr<const DeviceScene> scene,
									  const std::vector<FrameConstants>& views);

		// The views last bound, which an overlay's marks read too.
		const acm::Buffer& views() const { return m_views; }

		// Records every draw of the scene last bound, from view `view`, through `pipeline` into an open
		// rendering scope. Returns the first refusal, or nothing.
		acm::Error record(acm::CommandBuffer& cmd, const acm::Pipeline& pipeline, std::uint32_t view) const;

	private:
		acm::Buffer m_views;
		std::size_t m_capacity = 0; // in views
		std::shared_ptr<const DeviceScene> m_scene;
		std::vector<acm::DescriptorSet> m_sets; // one per material of m_scene
	};

	// `camera`'s constants for `scene`, seen through `pinhole`, encoded for a display when `encode` is set.
	FrameConstants frameConstants(const DeviceScene& scene, const Camera& camera, const Pinhole& pinhole, bool encode);
} // namespace lain::render::detail
