#pragma once

// A Draw's marks on the device for one render. Private to lain::render.

#include "lain/render/draw.h"
#include "lain/render/target.h"
#include "markprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmTexture.h>

#include <cstdint>
#include <vector>

namespace lain::render::detail
{
	// Everything one render's marks are drawn from. A value made for one render, as SceneDrawing is, with a
	// program that must outlive it.
	class MarkDrawing
	{
	public:
		// `draw`'s marks, already found drawable (drawProblem), seen from view `view` of `views` (a
		// FrameConstants each) and hidden by `distances`, how far that view sees the scene.
		MarkDrawing(acm::Device& device, const MarkProgram& program, const Draw& draw, const acm::Buffer& views, std::uint32_t view,
					const acm::Texture& distances);

		// The device's refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		// Draws every mark, in order, into the rendering scope that is open, over a target of `kind`.
		void record(acm::CommandBuffer& cmd, Target::Kind kind) const;

	private:
		// Marks of one shape that follow one another, drawn at once.
		struct Run
		{
			Draw::Mark::Shape shape = Draw::Mark::Shape::Line;
			std::uint32_t first = 0;
			std::uint32_t count = 0;
		};

		const MarkProgram* m_program;
		std::uint32_t m_view = 0;
		std::vector<Run> m_runs;
		acm::DescriptorSet m_set;
		acm::Error m_error;
	};
} // namespace lain::render::detail
