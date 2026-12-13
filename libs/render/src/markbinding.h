#pragma once

// What one target needs to draw an overlay over a scene: the scene's distance at each pixel, drawn first,
// which hides a mark (overlay.glsl), and each kind of mark's records with the descriptor set that reads
// them. A renderer keeps one for each target it draws an overlay into. Private to lain::render.

#include "lain/render/overlay.h"
#include "lain/render/target.h"
#include "markprogram.h"

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmRenderTarget.h>
#include <archimedes/acmTexture.h>

#include <cstddef>
#include <string>
#include <vector>

namespace lain::render::detail
{
	class MarkBinding
	{
	public:
		// Ready to draw `overlay` over a target of `extent`, from the first of `views`: the distances'
		// target that size, the marks written, and the sets made again when what they read was. Returns
		// why not, or empty.
		std::vector<std::string> bind(acm::Device& device, const MarkProgram& program, const Overlay& overlay, const acm::Buffer& views,
									  const acm::Extent2D& extent);

		// Where the scene's distances are drawn first: one float a pixel, one sample, finished for the
		// marks' fragment shaders to read.
		const acm::RenderTarget& distances() const { return m_distanceTarget; }

		// Records `overlay`, the one it was last bound to, through `program`'s pipelines for a `kind`
		// target into its open rendering scope: grids under strokes. Returns the first refusal, or nothing.
		acm::Error record(acm::CommandBuffer& cmd, const MarkProgram& program, Target::Kind kind, const Overlay& overlay) const;

	private:
		// One kind of mark: its records in a storage buffer, and the set that reads them.
		struct Marks
		{
			acm::Buffer buffer;
			std::size_t capacity = 0; // in records
			acm::DescriptorSet set;
		};

		template <typename Record>
		acm::Error write(acm::Device& device, const MarkProgram& program, Marks& marks, const std::vector<Record>& records);

		acm::Texture m_distances;
		acm::RenderTarget m_distanceTarget;
		acm::Buffer m_views; // what the sets read the views from, held so another buffer is told from it
		Marks m_strokes;
		Marks m_grids;
	};
} // namespace lain::render::detail
