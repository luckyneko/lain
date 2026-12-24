#pragma once

// How a scene's surfaces are drawn: their shaders, the descriptor layout they read, the sampler their
// textures are read through, and a pipeline for each kind of target. Built once per renderer. Private to
// lain::render.

#include "lain/render/target.h"

#include <archimedes/acmDescriptorSetLayout.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmPipeline.h>
#include <archimedes/acmSampler.h>

#include <array>
#include <cstddef>

namespace lain::render::detail
{
	// A surface's descriptor set: the views (one FrameConstants each), the instances, the materials, its
	// own material's texture, and the lights. A drawing pushes a ScenePush naming its view, its instance and
	// its material.
	class SceneProgram
	{
	public:
		explicit SceneProgram(acm::Device& device);

		// The device's first refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		const acm::DescriptorSetLayout& layout() const { return m_layout; }
		const acm::Sampler& sampler() const { return m_sampler; }

		// What a target of `kind` is drawn through: lit for Light and Display (scene.frag), the distance
		// along each pixel's ray for Distance (distance.frag), depth tested either way.
		const acm::Pipeline& pipeline(Target::Kind kind) const { return m_pipelines[std::size_t(kind)]; }

	private:
		acm::DescriptorSetLayout m_layout;
		acm::Sampler m_sampler;
		std::array<acm::Pipeline, 3> m_pipelines;
		acm::Error m_error;
	};
} // namespace lain::render::detail
