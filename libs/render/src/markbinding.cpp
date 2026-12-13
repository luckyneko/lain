#include "markbinding.h"

#include "blocks.h"
#include "kinds.h"

#include <algorithm>
#include <cstdint>

namespace lain::render::detail
{
	static void put(float (&out)[4], const math::Vec3d& xyz, double w)
	{
		out[0] = float(xyz.x);
		out[1] = float(xyz.y);
		out[2] = float(xyz.z);
		out[3] = float(w);
	}

	static void put(float (&out)[4], const image::ColorRGBf& colour, double w)
	{
		put(out, math::Vec3d{colour.r, colour.g, colour.b}, w);
	}

	static bool sized(const acm::Texture& texture, const acm::Extent2D& extent)
	{
		return texture.valid() && texture.extent().width == extent.width && texture.extent().height == extent.height;
	}

	// Makes `marks` hold `records`, its buffer grown when they do not fit, and its set read them with the
	// views and the distances when it has none: bind() drops the sets when what they read changes.
	// Returns the device's refusal, or nothing.
	template <typename Record>
	acm::Error MarkBinding::write(acm::Device& device, const MarkProgram& program, Marks& marks, const std::vector<Record>& records)
	{
		if (records.empty())
			return {};
		if (records.size() > marks.capacity)
		{
			const std::size_t capacity = std::max(records.size(), 2 * marks.capacity);
			marks.capacity = 0;
			marks.set.reset();
			marks.buffer = device.createBuffer(capacity * sizeof(Record), acm::BufferUsage::Storage);
			if (!marks.buffer.valid())
				return marks.buffer.error();
			marks.capacity = capacity;
		}
		if (!marks.set.valid())
		{
			marks.set = device.createDescriptorSet(program.layout());
			if (!marks.set.valid())
				return marks.set.error();
			for (const acm::Error& error : {marks.set.setBuffer(0, m_views), marks.set.setBuffer(1, marks.buffer), marks.set.setSampledImage(2, m_distances)})
			{
				if (error)
				{
					marks.set.reset();
					return error;
				}
			}
		}
		return marks.buffer.write(records.data(), records.size() * sizeof(Record));
	}

	std::vector<std::string> MarkBinding::bind(acm::Device& device, const MarkProgram& program, const Overlay& overlay, const acm::Buffer& views,
											   const acm::Extent2D& extent)
	{
		// m_views holds its buffer, so another buffer is never at its address.
		if (m_views.backend() != views.backend())
		{
			m_views = views;
			m_strokes.set.reset();
			m_grids.set.reset();
		}
		if (!sized(m_distances, extent))
		{
			m_strokes.set.reset();
			m_grids.set.reset();
			m_distanceTarget.reset();
			m_distances = device.createTexture(formatOf(Target::Kind::Distance), extent);
			if (!m_distances.valid())
				return {"the device refused the overlay's distances: " + m_distances.error().message()};
			// Finished for the marks' fragment shaders, which read it.
			m_distanceTarget = device.createRenderTarget(m_distances, configOf(device, Target::Kind::Distance));
			if (!m_distanceTarget.valid())
			{
				m_distances.reset();
				return {"the device refused the overlay's distances: " + m_distanceTarget.error().message()};
			}
		}

		std::vector<StrokeConstants> strokes;
		strokes.reserve(overlay.strokes.size());
		for (const Stroke& stroke : overlay.strokes)
		{
			StrokeConstants packed{};
			put(packed.from, stroke.from, stroke.width);
			put(packed.to, stroke.to, 0.0);
			put(packed.colour, stroke.colour, 1.0);
			strokes.push_back(packed);
		}
		if (const acm::Error error = write(device, program, m_strokes, strokes))
			return {"the device refused the overlay's strokes: " + error.message()};

		std::vector<GridConstants> grids;
		grids.reserve(overlay.grids.size());
		for (const Grid& grid : overlay.grids)
		{
			GridConstants packed{};
			put(packed.origin, grid.origin, grid.spacing);
			put(packed.u, grid.u, grid.extent.x);
			put(packed.v, grid.v, grid.extent.y);
			put(packed.minor, grid.minorColour, double(grid.majorEvery));
			put(packed.major, grid.majorColour, 0.0);
			grids.push_back(packed);
		}
		if (const acm::Error error = write(device, program, m_grids, grids))
			return {"the device refused the overlay's grids: " + error.message()};
		return {};
	}

	acm::Error MarkBinding::record(acm::CommandBuffer& cmd, const MarkProgram& program, Target::Kind kind, const Overlay& overlay) const
	{
		// An overlay is drawn from a camera's one view.
		const ScenePush push{0, 0};
		// Every call the draws depend on is checked before them: a refused one records nothing, and a draw
		// does not check what was bound or pushed before it.
		if (!overlay.grids.empty())
		{
			const acm::Pipeline& grids = program.grids(kind);
			if (acm::Error error = cmd.bindPipeline(grids))
				return error;
			if (acm::Error error = cmd.bindDescriptorSet(grids, m_grids.set))
				return error;
			if (acm::Error error = cmd.pushConstants(grids, &push, sizeof(push)))
				return error;
			if (acm::Error error = cmd.draw(6, std::uint32_t(overlay.grids.size())))
				return error;
		}
		if (!overlay.strokes.empty())
		{
			const acm::Pipeline& strokes = program.strokes(kind);
			if (acm::Error error = cmd.bindPipeline(strokes))
				return error;
			if (acm::Error error = cmd.bindDescriptorSet(strokes, m_strokes.set))
				return error;
			if (acm::Error error = cmd.pushConstants(strokes, &push, sizeof(push)))
				return error;
			if (acm::Error error = cmd.draw(std::uint32_t(6 * overlay.strokes.size())))
				return error;
		}
		return {};
	}
} // namespace lain::render::detail
