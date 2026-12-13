#pragma once

// How an overlay's marks are drawn (overlay.h): their shaders, the descriptor layout they read, and a
// pipeline for each kind of target that takes an overlay. Built once per renderer. Private to
// lain::render.

#include "lain/render/target.h"

#include <archimedes/acmDescriptorSetLayout.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <array>

namespace lain::render::detail
{
	// A kind of mark's descriptor set: the views (one FrameConstants each), its records, and the scene's
	// distances, which hide it (overlay.glsl). A drawing pushes a ScenePush naming its view. Blended over
	// what is drawn and not depth tested.
	class MarkProgram
	{
	public:
		explicit MarkProgram(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		const acm::DescriptorSetLayout& layout() const { return m_layout; }

		// What strokes and grids are drawn through, into a Light or a Display target: a Distance target
		// takes no overlay, and its pipelines are invalid.
		const acm::Pipeline& strokes(Target::Kind kind) const { return m_strokes[std::size_t(kind)]; }
		const acm::Pipeline& grids(Target::Kind kind) const { return m_grids[std::size_t(kind)]; }

	private:
		acm::DescriptorSetLayout m_layout;
		std::array<acm::Pipeline, 3> m_strokes;
		std::array<acm::Pipeline, 3> m_grids;
		acm::Error m_error;
	};
} // namespace lain::render::detail
