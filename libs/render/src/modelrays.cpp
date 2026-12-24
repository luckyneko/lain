#include "modelrays.h"

#include "blocks.h"
#include "buffers.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <string>
#include <utility>

namespace lain::render::detail
{
	// A tile names its face by camera::CubeFace's value, and remap.comp reads it as one of these.
	static_assert(int(camera::CubeFace::Front) == kFront && int(camera::CubeFace::Right) == kRight && int(camera::CubeFace::Left) == kLeft &&
					  int(camera::CubeFace::Down) == kDown && int(camera::CubeFace::Up) == kUp,
				  "remap.comp's faces are camera::CubeFace's");

	static TileConstants constantsOf(const RayTable& table, const RayTable::Tile& tile)
	{
		const RayTable::Face& face = table.faces()[tile.face];
		return TileConstants{
			{float(face.focal()), float(face.principalPoint().x), float(face.principalPoint().y), 0.0f},
			{tile.first.x, tile.first.y, tile.last.x, tile.last.y},
			{tile.openLeft ? 1 : 0, tile.openTop ? 1 : 0, tile.openRight ? 1 : 0, tile.openBottom ? 1 : 0},
			{tile.pixelFirst.x, tile.pixelFirst.y, tile.pixelEnd.x, tile.pixelEnd.y},
			{std::int32_t(face.axis()), table.cube() ? 1 : 0, 0, 0},
		};
	}

	// Makes `band` the corners of `table`'s camera rows from its first to its end, and of the row that ends
	// them. Returns the device's refusal, or nothing.
	static acm::Error copyCorners(acm::Device& device, const RayTable& table, DeviceRayTable::Band& band)
	{
		const std::size_t row = table.cornerRow();
		std::vector<math::Vec4f> corners;
		corners.reserve((std::size_t(band.end - band.first) + 1) * row);
		for (std::size_t c = band.first * row; c < (std::size_t(band.end) + 1) * row; ++c)
			corners.push_back(math::Vec4f{table.corners()[c], 1.0f});
		return makeBuffer(device, acm::BufferUsage::Storage, corners, band.corners);
	}

	// Makes `copy` the ray table `table` on the device. Returns its refusal, or nothing.
	static acm::Error copyTable(acm::Device& device, const RayTable& table, DeviceRayTable& copy)
	{
		copy.faces = table.faces();
		copy.tiles = table.tiles();
		copy.image = table.model().image();
		std::vector<TileConstants> constants;
		for (const RayTable::Tile& tile : table.tiles())
		{
			copy.largest.width = std::max(copy.largest.width, std::uint32_t(tile.last.x - tile.first.x + 1));
			copy.largest.height = std::max(copy.largest.height, std::uint32_t(tile.last.y - tile.first.y + 1));
			constants.push_back(constantsOf(table, tile));
		}
		acm::Error error = makeBuffer(device, acm::BufferUsage::Storage, constants, copy.tileConstants);
		const std::uint32_t rows = RayTable::bandRowsFor(copy.image.width);
		for (std::uint32_t first = 0; first < copy.image.height && !error; first += rows)
		{
			DeviceRayTable::Band band;
			band.first = first;
			band.end = std::min(first + rows, copy.image.height);
			error = copyCorners(device, table, band);
			copy.bands.push_back(std::move(band));
		}
		return error;
	}

	ModelRays::ModelRays(acm::Device& device)
		: m_device(&device)
	{
	}

	ModelRays::~ModelRays()
	{
		if (m_building)
			task::waitAll(*m_building);
	}

	bool ModelRays::finished(bool wait)
	{
		if (m_building && wait)
			task::waitAll(*m_building);
		return !m_building || m_building->complete();
	}

	void ModelRays::collect()
	{
		RayTableResult built;
		try
		{
			m_building->get(&built);
		}
		catch (const std::exception& e)
		{
			built.problem = std::string("building the camera's ray table failed: ") + e.what();
		}
		m_building.reset();
		m_error = acm::Error(std::move(built.problem));
		if (!built.table)
			return;
		auto table = std::make_shared<DeviceRayTable>();
		if (const acm::Error refused = copyTable(*m_device, *built.table, *table))
			m_error = acm::Error("the device refused the camera's ray table: " + refused.message());
		else
			m_table = std::move(table);
	}

	void ModelRays::letGo(bool wait)
	{
		m_table.reset();
		// The device frees what was dropped only when it next collects: here, the command buffer that drew
		// through the table, its sets, and with them the table. One wait does it, unless another thread
		// submits meanwhile, when what is left goes at a later one.
		if (wait)
			m_device->waitIdle();
	}

	bool ModelRays::ready(const camera::CameraModel& model, bool wait)
	{
		if (!m_model || *m_model != model)
		{
			// Nobody wants what was being built any more, so once it has finished it goes unread.
			if (!finished(wait))
				return false;
			m_building.reset();
			m_model.reset();
			m_error = {};
			if (m_table)
				letGo(wait);
			m_building.emplace(task::async([model]()
										   { return RayTable::build(model); }));
			m_model = model; // once it has started, so that a build that could not start is asked for again
		}
		if (!finished(wait))
			return false;
		if (m_building)
			collect();
		return true;
	}
} // namespace lain::render::detail
