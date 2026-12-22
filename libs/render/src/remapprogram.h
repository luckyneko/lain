#pragma once

// How a picture is drawn through a ray table (ADR-0028): the compute pipelines that clear its sums and
// remap its intermediate image into them, the graphics pipelines that resolve them into a target, and the
// descriptor layouts they read. Built once per renderer. Private to lain::render.

#include "lain/render/target.h"

#include <archimedes/acmComputePipeline.h>
#include <archimedes/acmDescriptorSetLayout.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>

#include <array>
#include <cstddef>

namespace lain::render::detail
{
	class RemapProgram
	{
	public:
		explicit RemapProgram(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		// A band's sums, on their own, for clear() (clear.comp), which is pushed a ClearPush, and for
		// resolve() (resolve.frag), which is pushed a ResolvePush.
		const acm::DescriptorSetLayout& sumsLayout() const { return m_sumsLayout; }
		const acm::ComputePipeline& clear() const { return m_clear; }
		// Into a Light or a Display target: no distances are drawn through a ray table, and that pipeline is
		// invalid.
		const acm::Pipeline& resolve(Target::Kind kind) const { return m_resolve[std::size_t(kind)]; }

		// A band's remap set (remap.comp): the table's tiles, the band's constants, the intermediate image,
		// the band's corners and its sums. A dispatch pushes a RemapPush naming its tile.
		const acm::DescriptorSetLayout& remapLayout() const { return m_remapLayout; }
		const acm::ComputePipeline& remap() const { return m_remap; }

	private:
		acm::DescriptorSetLayout m_sumsLayout;
		acm::ComputePipeline m_clear;
		std::array<acm::Pipeline, 3> m_resolve;
		acm::DescriptorSetLayout m_remapLayout;
		acm::ComputePipeline m_remap;
		acm::Error m_error;
	};
} // namespace lain::render::detail
