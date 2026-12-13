#include "capturebinding.h"

#include "blocks.h"
#include "kinds.h"

#include <lain/string/format.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace lain::render::detail
{
	std::vector<std::string> CaptureBinding::bind(acm::Device& device, const CaptureProgram& program, std::shared_ptr<const DeviceRayTable> table)
	{
		// m_table holds its table, so another is never at its address.
		if (m_table != table)
		{
			m_table.reset();
			m_bands.clear();
			m_intermediateTarget.reset();
			// Drawn into tile by tile, so as large as the largest, and as a Light target is: float, one
			// sample. Finished for the remap, which samples it, so the remap's reads wait for a tile's
			// drawing directly, and the next tile's drawing waits for those reads.
			m_intermediate = device.createTexture(formatOf(Target::Kind::Light), table->largest);
			if (!m_intermediate.valid())
				return {"the device refused the capture's intermediate image: " + m_intermediate.error().message()};
			acm::RenderTargetConfig config = configOf(device, Target::Kind::Light);
			config.sampledBy = acm::ShaderStage::Compute;
			m_intermediateTarget = device.createRenderTarget(m_intermediate, config);
			if (!m_intermediateTarget.valid())
			{
				m_intermediate.reset();
				return {"the device refused the capture's intermediate image: " + m_intermediateTarget.error().message()};
			}

			for (std::size_t b = 0; b < table->bands.size(); ++b)
			{
				const DeviceRayTable::Band& source = table->bands[b];
				const std::string name = string::format("band {} of the capture", b);
				Band band;
				band.sums = device.createBuffer(std::size_t(source.end - source.first) * table->width * 4 * sizeof(float), acm::BufferUsage::Storage);
				if (!band.sums.valid())
				{
					m_bands.clear();
					return {string::format("the device refused {}'s sums: {}", name, band.sums.error().message())};
				}
				band.remap = device.createDescriptorSet(program.remapLayout());
				band.resolve = device.createDescriptorSet(program.resolveLayout());
				for (const acm::Error& error : {band.remap.error(), band.resolve.error()})
				{
					if (error)
					{
						m_bands.clear();
						return {string::format("the device refused {}'s descriptors: {}", name, error.message())};
					}
				}
				for (const acm::Error& error : {band.remap.setBuffer(0, table->tiles), band.remap.setBuffer(1, source.constants),
												band.remap.setSampledImage(2, m_intermediate), band.remap.setBuffer(3, source.corners),
												band.remap.setBuffer(4, band.sums), band.resolve.setBuffer(0, band.sums)})
				{
					if (error)
					{
						m_bands.clear();
						return {string::format("the device refused {}'s descriptors: {}", name, error.message())};
					}
				}
				m_bands.push_back(std::move(band));
			}
			m_table = std::move(table);
		}

		// Every pixel's sum starts at nothing; each tile adds the rays it takes. Written from here, which
		// the submission makes visible to the device.
		for (std::size_t b = 0; b < m_bands.size(); ++b)
		{
			Band& band = m_bands[b];
			void* sums = band.sums.map();
			if (!sums)
				return {string::format("the sums of band {} of the capture could not be cleared", b)};
			std::memset(sums, 0, band.sums.size());
			band.sums.unmap();
		}
		return {};
	}

	acm::Error CaptureBinding::record(acm::CommandBuffer& cmd, const CaptureProgram& program, const acm::Pipeline& surfaces,
									  const SceneBinding& scene, const RayTable& table, const image::ColorRGBf& background, const Target& target) const
	{
		const DeviceRayTable& rays = *m_table;
		const acm::ComputePipeline& remap = program.remap();
		const std::vector<RayTable::Tile>& tiles = table.tiles();
		for (std::size_t t = 0; t < tiles.size(); ++t)
		{
			const RayTable::Tile& tile = tiles[t];
			if (tile.pixelFirst.x >= tile.pixelEnd.x || tile.pixelFirst.y >= tile.pixelEnd.y)
				continue; // no ray of the image reaches it

			// Alpha 0 where nothing is drawn, so coverage is summed.
			if (acm::Error error = cmd.beginRendering(m_intermediateTarget, background.r, background.g, background.b, 0.0f))
				return error;
			const acm::Extent2D extent{std::uint32_t(tile.last.x - tile.first.x + 1), std::uint32_t(tile.last.y - tile.first.y + 1)};
			acm::Error drawn = cmd.setViewportAndScissor(extent);
			if (!drawn)
				drawn = scene.record(cmd, surfaces, std::uint32_t(t));
			// Closed whatever happened, so a refusal leaves no scope open.
			const acm::Error ended = cmd.endRendering();
			if (drawn)
				return drawn;
			if (ended)
				return ended;

			// The previous tile's additions, made visible to this one's.
			for (const Band& band : m_bands)
			{
				if (acm::Error error = cmd.bufferBarrier(band.sums, acm::ShaderStage::Compute, acm::ShaderStage::Compute))
					return error;
			}
			if (acm::Error error = cmd.bindComputePipeline(remap))
				return error;
			const RemapPush push{std::uint32_t(t)};
			for (std::size_t b = 0; b < m_bands.size(); ++b)
			{
				const int first = std::max(tile.pixelFirst.y, int(rays.bands[b].first));
				const int end = std::min(tile.pixelEnd.y, int(rays.bands[b].end));
				if (first >= end)
					continue;
				if (acm::Error error = cmd.bindComputeDescriptorSet(remap, m_bands[b].remap))
					return error;
				if (acm::Error error = cmd.pushConstants(remap, &push, sizeof(push)))
					return error;
				if (acm::Error error = cmd.dispatch(std::uint32_t(tile.pixelEnd.x - tile.pixelFirst.x + 7) / 8, std::uint32_t(end - first + 7) / 8))
					return error;
			}
		}

		// Every tile's additions, made visible to the resolve.
		for (const Band& band : m_bands)
		{
			if (acm::Error error = cmd.bufferBarrier(band.sums, acm::ShaderStage::Compute, acm::ShaderStage::Fragment))
				return error;
		}
		// Every pixel is written by its band, so what it is cleared to is never seen.
		if (acm::Error error = cmd.beginRendering(target.renderTarget(), 0.0f, 0.0f, 0.0f, 0.0f))
			return error;
		const acm::Pipeline& resolve = program.resolve(target.kind());
		acm::Error resolved = cmd.setViewportAndScissor(acm::Extent2D{rays.width, rays.height});
		if (!resolved)
			resolved = cmd.bindPipeline(resolve);
		for (std::size_t b = 0; b < m_bands.size() && !resolved; ++b)
		{
			const ResolvePush push{rays.bands[b].first, rays.bands[b].end, rays.width, rays.height, rays.samples,
								   target.kind() == Target::Kind::Display ? 1u : 0u};
			resolved = cmd.bindDescriptorSet(resolve, m_bands[b].resolve);
			if (!resolved)
				resolved = cmd.pushConstants(resolve, &push, sizeof(push));
			if (!resolved)
				resolved = cmd.draw(6);
		}
		const acm::Error ended = cmd.endRendering();
		return resolved ? resolved : ended;
	}
} // namespace lain::render::detail
