#pragma once

// How a capture render remaps its intermediate image and resolves its sums into a target (ADR-0028):
// the remap's compute pipeline and the resolve's graphics pipelines, and the descriptor layouts they
// read. Built once per renderer. Private to lain::render.

#include "lain/render/target.h"

#include <archimedes/acmComputePipeline.h>
#include <archimedes/acmDescriptorSetLayout.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <array>

namespace lain::render::detail
{
	class CaptureProgram
	{
	public:
		explicit CaptureProgram(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		// A band's remap set (capture.comp): the table's tiles, the band's constants, the intermediate
		// image, the band's corners and its sums. A dispatch pushes a RemapPush naming its tile.
		const acm::DescriptorSetLayout& remapLayout() const { return m_remapLayout; }
		const acm::ComputePipeline& remap() const { return m_remap; }

		// A band's resolve set (resolve.frag): its sums. A drawing pushes a ResolvePush naming the band's
		// rows. Into a Light or a Display target: a capture records no distances, and that pipeline is
		// invalid.
		const acm::DescriptorSetLayout& resolveLayout() const { return m_resolveLayout; }
		const acm::Pipeline& resolve(Target::Kind kind) const { return m_resolve[std::size_t(kind)]; }

	private:
		acm::DescriptorSetLayout m_remapLayout;
		acm::ComputePipeline m_remap;
		acm::DescriptorSetLayout m_resolveLayout;
		std::array<acm::Pipeline, 3> m_resolve;
		acm::Error m_error;
	};
} // namespace lain::render::detail
