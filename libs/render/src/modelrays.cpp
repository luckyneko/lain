#include "modelrays.h"

#include "blocks.h"

#include <archimedes/acmError.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <utility>

namespace lain::render::detail
{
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

	template <typename Record>
	static acm::Buffer bufferOf(acm::Device& device, const std::vector<Record>& records, acm::BufferUsage usage, acm::Error& error)
	{
		const std::size_t bytes = records.size() * sizeof(Record);
		acm::Buffer buffer = device.createBuffer(bytes, usage);
		const acm::Error refused = buffer.valid() ? buffer.write(records.data(), bytes) : buffer.error();
		if (!error)
			error = refused;
		return buffer;
	}

	// The corners of `table`'s camera rows [first, end), and of the row that ends them.
	static DeviceRayTable::Band bandOf(acm::Device& device, const RayTable& table, std::uint32_t first, std::uint32_t end, acm::Error& error)
	{
		const std::uint32_t width = table.model().image().width;
		const std::size_t row = std::size_t(width) + 1;
		std::vector<math::Vec4f> corners;
		corners.reserve((std::size_t(end - first) + 1) * row);
		for (std::size_t c = first * row; c < (std::size_t(end) + 1) * row; ++c)
			corners.push_back(math::Vec4f{table.corners()[c], 1.0f});
		const std::vector<BandConstants> constants{{{std::int32_t(first), std::int32_t(end), std::int32_t(width), 0}}};
		return {first, end, bufferOf(device, corners, acm::BufferUsage::Storage, error), bufferOf(device, constants, acm::BufferUsage::Uniform, error)};
	}

	static std::shared_ptr<const DeviceRayTable> copyOf(acm::Device& device, const RayTable& table, acm::Error& error)
	{
		auto copy = std::make_shared<DeviceRayTable>();
		copy->faces = table.faces();
		copy->tiles = table.tiles();
		copy->image = table.model().image();
		std::vector<TileConstants> constants;
		for (const RayTable::Tile& tile : table.tiles())
		{
			copy->largest.width = std::max(copy->largest.width, std::uint32_t(tile.last.x - tile.first.x + 1));
			copy->largest.height = std::max(copy->largest.height, std::uint32_t(tile.last.y - tile.first.y + 1));
			constants.push_back(constantsOf(table, tile));
		}
		copy->tileConstants = bufferOf(device, constants, acm::BufferUsage::Storage, error);
		const std::uint32_t rows = RayTable::bandRowsFor(copy->image.width);
		for (std::uint32_t first = 0; first < copy->image.height && !error; first += rows)
			copy->bands.push_back(bandOf(device, table, first, std::min(first + rows, copy->image.height), error));
		return copy;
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

	void ModelRays::letGo(bool wait)
	{
		m_table.reset();
		// The device frees what was dropped only when it next collects: here, the command buffer that drew
		// through the table, its sets, and with them the table. One wait does it, unless another thread
		// submits meanwhile, when what is left goes at a later one.
		if (wait)
			m_device->waitIdle();
	}

	bool ModelRays::collect(bool wait)
	{
		if (!m_building)
			return true;
		if (wait)
			task::waitAll(*m_building);
		else if (!m_building->complete())
			return false;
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
		m_problem = std::move(built.problem);
		if (built.table)
		{
			acm::Error error;
			m_table = copyOf(*m_device, *built.table, error);
			if (error)
			{
				m_table.reset();
				m_problem = "the device refused the camera's ray table: " + error.message();
			}
		}
		return true;
	}

	std::shared_ptr<const DeviceRayTable> ModelRays::of(const camera::CameraModel& model, bool wait, std::string& problem)
	{
		if (!m_model || *m_model != model)
		{
			// Nobody wants what was being built any more, so once it has finished it goes unread.
			if (m_building && wait)
				task::waitAll(*m_building);
			else if (m_building && !m_building->complete())
				return nullptr;
			m_building.reset();
			m_model.reset();
			m_problem.clear();
			if (m_table)
				letGo(wait);
			m_building.emplace(task::async([model]()
										   { return RayTable::build(model); }));
			m_model = model; // once it has started, so that a build that could not start is asked for again
		}
		if (!collect(wait))
			return nullptr;
		problem = m_problem;
		return m_table;
	}
} // namespace lain::render::detail
