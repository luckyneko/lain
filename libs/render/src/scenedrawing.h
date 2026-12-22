#pragma once

// A scene on the device for one render. Private to lain::render.

#include "assets.h"
#include "blocks.h"
#include "lain/render/scene.h"
#include "sceneprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lain::render::detail
{
	// Everything one render's surfaces are drawn from: the copies of its meshes and textures, which outlive
	// it (Assets), and its instances, materials, lights and views, written afresh. A value made for one
	// render; what it recorded, the command buffer keeps.
	class SceneDrawing
	{
	public:
		// `scene`, already found drawable (sceneProblem), seen from each of `views`.
		SceneDrawing(acm::Device& device, const SceneProgram& program, Assets& assets, const Scene& scene, const std::vector<FrameConstants>& views);

		// Why it cannot be drawn: a mesh that is not usable, or the device's refusal. Or nothing.
		const acm::Error& error() const { return m_error; }
		const acm::Buffer& views() const { return m_views; }

		// Draws every surface through `pipeline`, one of the program's, seen from view `view`, into the
		// rendering scope that is open.
		void record(acm::CommandBuffer& cmd, const acm::Pipeline& pipeline, std::uint32_t view) const;

	private:
		// One part of one instance. Its material is the one at the part's own place in m_parts.
		struct Part
		{
			std::uint32_t object = 0; // its instance, and so its mesh in m_meshes
			std::size_t set = 0;	  // in m_sets
			std::uint32_t firstIndex = 0;
			std::uint32_t indexCount = 0;
		};

		std::vector<MeshBuffers> m_meshes; // each instance's
		std::vector<Part> m_parts;
		std::vector<acm::DescriptorSet> m_sets; // one a texture
		acm::Buffer m_views;
		acm::Error m_error;
	};
} // namespace lain::render::detail
