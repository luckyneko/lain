#pragma once

// How a Draw's marks are drawn (draw.h): their shaders, the descriptor layout they read, and a pipeline
// for each shape and each kind of target that takes marks. Built once per renderer. Private to
// lain::render.

#include "lain/render/draw.h"
#include "lain/render/target.h"

#include <archimedes/acmDescriptorSetLayout.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <array>
#include <cstddef>

namespace lain::render::detail
{
	// The marks' descriptor set: the views (one FrameConstants each), the marks (one MarkConstants each,
	// whatever their shapes), and the scene's distances, which hide them (hidden.glsl). A drawing pushes a
	// ScenePush naming its view. Blended over what is drawn and not depth tested.
	class MarkProgram
	{
	public:
		explicit MarkProgram(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		const acm::DescriptorSetLayout& layout() const { return m_layout; }

		// What marks of `shape` are drawn through into a Light or a Display target. A Distance target takes no
		// marks, and its pipelines are invalid.
		const acm::Pipeline& pipeline(Draw::Mark::Shape shape, Target::Kind kind) const { return m_pipelines[std::size_t(shape)][std::size_t(kind)]; }

	private:
		acm::DescriptorSetLayout m_layout;
		std::array<std::array<acm::Pipeline, 3>, 3> m_pipelines; // by shape, then by kind
		acm::Error m_error;
	};
} // namespace lain::render::detail
