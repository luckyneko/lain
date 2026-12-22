#include "remapdrawing.h"

#include "blocks.h"
#include "kinds.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace lain::render::detail
{
	static constexpr std::uint32_t kGroupSide = 8; // clear.comp's and remap.comp's local size

	static std::uint32_t groupsOver(int pixels)
	{
		return (std::uint32_t(pixels) + kGroupSide - 1) / kGroupSide;
	}

	acm::Error RemapScratch::fit(acm::Device& device, const DeviceRayTable& table)
	{
		const acm::Extent2D held = m_intermediate.extent();
		if (!m_intermediate.valid() || held.width != table.largest.width || held.height != table.largest.height)
		{
			// As large as the largest tile, and as a Light target is, but finished for the remap to read: so its
			// reads wait for a tile's drawing directly, and the next tile's drawing waits for those reads.
			const acm::Texture texture = device.createTexture(formatOf(Target::Kind::Light), table.largest);
			if (!texture.valid())
				return texture.error();
			acm::RenderTargetConfig config = configOf(device, Target::Kind::Light);
			config.sampledBy = acm::ShaderStage::Compute;
			m_intermediate = device.createRenderTarget(texture, config);
			if (!m_intermediate.valid())
				return m_intermediate.error();
		}
		m_sums.resize(table.bands.size());
		for (std::size_t b = 0; b < m_sums.size(); ++b)
		{
			const std::size_t bytes = std::size_t(table.bands[b].end - table.bands[b].first) * table.image.width * 4 * sizeof(float);
			if (!m_sums[b].valid() || m_sums[b].size() != bytes)
				m_sums[b] = device.createBuffer(bytes, acm::BufferUsage::Storage);
			if (!m_sums[b].valid())
				return m_sums[b].error();
		}
		return {};
	}

	RemapDrawing::RemapDrawing(acm::Device& device, const RemapProgram& program, const RemapScratch& scratch, std::shared_ptr<const DeviceRayTable> table)
		: m_table(std::move(table))
		, m_intermediate(scratch.intermediate())
	{
		for (std::size_t b = 0; b < m_table->bands.size(); ++b)
		{
			const DeviceRayTable::Band& rows = m_table->bands[b];
			Band band{scratch.sums(b), device.createDescriptorSet(program.sumsLayout()), device.createDescriptorSet(program.remapLayout())};
			for (const acm::Error& refused : {band.sumsSet.error(), band.remapSet.error(), band.sumsSet.setBuffer(0, band.sums),
											  band.remapSet.setBuffer(0, m_table->tileConstants), band.remapSet.setBuffer(1, rows.constants),
											  band.remapSet.setSampledImage(2, m_intermediate.texture()), band.remapSet.setBuffer(3, rows.corners),
											  band.remapSet.setBuffer(4, band.sums)})
			{
				if (!m_error)
					m_error = refused;
			}
			m_bands.push_back(std::move(band));
		}
	}

	void RemapDrawing::clearSums(acm::CommandBuffer& cmd, const RemapProgram& program) const
	{
		// The render before may still be adding to them or resolving them.
		for (const Band& band : m_bands)
			cmd.bufferBarrier(band.sums, acm::ShaderStage::Compute | acm::ShaderStage::Fragment, acm::ShaderStage::Compute);
		cmd.bindComputePipeline(program.clear());
		for (std::size_t b = 0; b < m_bands.size(); ++b)
		{
			const std::uint32_t rows = m_table->bands[b].end - m_table->bands[b].first;
			const ClearPush push{m_table->image.width, rows};
			cmd.bindComputeDescriptorSet(program.clear(), m_bands[b].sumsSet);
			cmd.pushConstants(program.clear(), &push, sizeof(push));
			cmd.dispatch(groupsOver(int(m_table->image.width)), groupsOver(int(rows)));
		}
	}

	void RemapDrawing::addTile(acm::CommandBuffer& cmd, const RemapProgram& program, std::size_t t, std::uint32_t samples) const
	{
		// What the clearing or the tile before wrote, made visible to this one's additions.
		for (const Band& band : m_bands)
			cmd.bufferBarrier(band.sums, acm::ShaderStage::Compute, acm::ShaderStage::Compute);
		const RayTable::Tile& tile = m_table->tiles[t];
		const RemapPush push{std::uint32_t(t), samples};
		cmd.bindComputePipeline(program.remap());
		for (std::size_t b = 0; b < m_bands.size(); ++b)
		{
			const int first = std::max(tile.pixelFirst.y, int(m_table->bands[b].first));
			const int end = std::min(tile.pixelEnd.y, int(m_table->bands[b].end));
			if (first >= end)
				continue;
			cmd.bindComputeDescriptorSet(program.remap(), m_bands[b].remapSet);
			cmd.pushConstants(program.remap(), &push, sizeof(push));
			cmd.dispatch(groupsOver(tile.pixelEnd.x - tile.pixelFirst.x), groupsOver(end - first));
		}
	}

	void RemapDrawing::record(acm::CommandBuffer& cmd, const RemapProgram& program, const SceneDrawing& scene,
							  const acm::Pipeline& surfaces, const image::ColorRGBf& background, std::uint32_t samples) const
	{
		clearSums(cmd, program);
		for (std::size_t t = 0; t < m_table->tiles.size(); ++t)
		{
			const RayTable::Tile& tile = m_table->tiles[t];
			if (tile.pixelFirst.x >= tile.pixelEnd.x || tile.pixelFirst.y >= tile.pixelEnd.y)
				continue; // no ray of the image reaches it
			// Alpha 0 where nothing is drawn, so coverage is summed.
			cmd.beginRendering(m_intermediate, background.r, background.g, background.b, 0.0f);
			cmd.setViewportAndScissor(acm::Extent2D{std::uint32_t(tile.last.x - tile.first.x + 1), std::uint32_t(tile.last.y - tile.first.y + 1)});
			scene.record(cmd, surfaces, std::uint32_t(t));
			cmd.endRendering();
			addTile(cmd, program, t, samples);
		}
		// Every tile's additions, made visible to the resolve.
		for (const Band& band : m_bands)
			cmd.bufferBarrier(band.sums, acm::ShaderStage::Compute, acm::ShaderStage::Fragment);
	}

	void RemapDrawing::resolve(acm::CommandBuffer& cmd, const RemapProgram& program, Target::Kind kind, std::uint32_t samples) const
	{
		const acm::Pipeline& pipeline = program.resolve(kind);
		cmd.bindPipeline(pipeline);
		for (std::size_t b = 0; b < m_bands.size(); ++b)
		{
			const ResolvePush push{m_table->bands[b].first, m_table->bands[b].end, m_table->image.width, m_table->image.height, samples, kind == Target::Kind::Display ? 1u : 0u};
			cmd.bindDescriptorSet(pipeline, m_bands[b].sumsSet);
			cmd.pushConstants(pipeline, &push, sizeof(push));
			cmd.draw(6);
		}
	}
} // namespace lain::render::detail
