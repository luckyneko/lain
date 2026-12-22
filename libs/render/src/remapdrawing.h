#pragma once

// Drawing a scene through a ray table (ADR-0028). Private to lain::render.

#include "lain/render/target.h"
#include "modelrays.h"
#include "remapprogram.h"
#include "scenedrawing.h"

#include <lain/image/color.h>

#include <archimedes/acmBuffer.h>
#include <archimedes/acmCommandBuffer.h>
#include <archimedes/acmDescriptorSet.h>
#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmRenderTarget.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace lain::render::detail
{
	// A renderer's scratch for drawing through a ray table: the intermediate image each tile is drawn into in
	// turn, and each band's sums, one RGBA32F a pixel. Large, so kept from one render to the next while the
	// size asked for stays.
	class RemapScratch
	{
	public:
		// Made the size `table` needs. Returns the device's refusal, or nothing.
		acm::Error fit(acm::Device& device, const DeviceRayTable& table);

		const acm::RenderTarget& intermediate() const { return m_intermediate; }
		const acm::Buffer& sums(std::size_t band) const { return m_sums[band]; }

	private:
		acm::RenderTarget m_intermediate;
		std::vector<acm::Buffer> m_sums; // a band each
	};

	// One render through a ray table: the table, the scratch it is drawn with, and the sets that name both. A
	// value made for one render, as SceneDrawing is; what it recorded, the command buffer keeps. It clears and
	// fills the scratch on the device, waiting for the render before to have read it, so renders recorded into
	// one command buffer, or into several in flight, keep apart.
	class RemapDrawing
	{
	public:
		// Draws through `table`, with `scratch` fitted to it.
		RemapDrawing(acm::Device& device, const RemapProgram& program, const RemapScratch& scratch, std::shared_ptr<const DeviceRayTable> table);

		// The device's refusal, or nothing.
		const acm::Error& error() const { return m_error; }

		// Draws `scene`, whose view t sees the table's tile t, tile by tile through `surfaces` (a Light
		// target's pipeline), and adds each to the sums, `samples` rays a side per pixel. Outside any
		// rendering scope, and before resolve().
		void record(acm::CommandBuffer& cmd, const RemapProgram& program, const SceneDrawing& scene, const acm::Pipeline& surfaces,
					const image::ColorRGBf& background, std::uint32_t samples) const;

		// Writes the mean of each pixel's rays into the rendering scope that is open, over a target of `kind`.
		void resolve(acm::CommandBuffer& cmd, const RemapProgram& program, Target::Kind kind, std::uint32_t samples) const;

	private:
		struct Band
		{
			acm::Buffer sums;
			acm::DescriptorSet sumsSet;	 // the sums alone
			acm::DescriptorSet remapSet; // with what they are summed from
		};

		void clearSums(acm::CommandBuffer& cmd, const RemapProgram& program) const;
		void addTile(acm::CommandBuffer& cmd, const RemapProgram& program, std::size_t tile, std::uint32_t samples) const;

		std::shared_ptr<const DeviceRayTable> m_table;
		acm::RenderTarget m_intermediate;
		std::vector<Band> m_bands;
		acm::Error m_error;
	};
} // namespace lain::render::detail
