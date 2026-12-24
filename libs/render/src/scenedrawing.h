#pragma once

// A scene on the device for one render. Private to lain::render.

#include "assets.h"
#include "blocks.h"
#include "lain/render/scene.h"
#include "lain/render/target.h"
#include "sceneprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lain::render::detail
{
	// Everything one render's surfaces are drawn from: the copies of its meshes and textures, which outlive
	// it (Assets), and its instances, materials, lights and views, written afresh. A value made for one
	// render; what it recorded, the command buffer keeps. The program it is made with must outlive it.
	class SceneDrawing
	{
	public:
		// `scene`, already found drawable (sceneProblem), seen from each of `views`.
		SceneDrawing(acm::Device& device, const SceneProgram& program, Assets& assets, const Scene& scene, const std::vector<FrameConstants>& views);

		// Why it cannot be drawn: a mesh that is not usable, or the device's refusal. Or nothing.
		const acm::Error& error() const { return m_error; }
		const acm::Buffer& views() const { return m_views; }

		// Draws every surface, seen from view `view`, into the rendering scope that is open, over a target of
		// `kind`.
		void record(acm::CommandBuffer& cmd, Target::Kind kind, std::uint32_t view) const;

	private:
		// One part of one instance. Its material is the one at the part's own place in m_parts.
		struct Part
		{
			std::uint32_t object = 0; // its instance, and so its mesh in m_meshes
			std::size_t set = 0;	  // in m_sets
			std::uint32_t firstIndex = 0;
			std::uint32_t indexCount = 0;
		};

		const SceneProgram* m_program;
		std::vector<MeshBuffers> m_meshes; // each instance's
		std::vector<Part> m_parts;
		std::vector<acm::DescriptorSet> m_sets; // one a texture
		acm::Buffer m_views;
		acm::Error m_error;
	};
} // namespace lain::render::detail
