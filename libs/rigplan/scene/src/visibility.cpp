#include "lain/rigplan/visibility.h"

#include <lain/camera/projection.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <variant>

namespace lain::rigplan
{
	static constexpr double kPi = 3.14159265358979323846;
	// A distance read back is a float: what it holds of the distance, beside the texel's angle.
	static constexpr double kFloatTolerance = 1e-5;

	// The XY rectangle `plan` places things in, without a room: its mounts, planes, boxes, props and
	// the keys of its paths. Empty when it places nothing.
	struct Bounds
	{
		math::Vec2d least{std::numeric_limits<double>::infinity()};
		math::Vec2d most{-std::numeric_limits<double>::infinity()};

		void add(const math::Vec2d& p, double reach = 0)
		{
			least = math::min(least, p - math::Vec2d{reach});
			most = math::max(most, p + math::Vec2d{reach});
		}
		bool empty() const { return !(least.x <= most.x && least.y <= most.y); }
	};

	static Bounds placed(const RigPlan& plan)
	{
		Bounds bounds;
		auto addPath = [&](const Path& path)
		{
			for (const PathKey& key : path.keys)
				bounds.add({key.position.x, key.position.y});
		};
		for (const Mount& mount : plan.mounts)
		{
			if (const auto* pole = std::get_if<Pole>(&mount.kind))
				bounds.add(pole->floor);
			else
				bounds.add({std::get<FixedPoint>(mount.kind).position.x, std::get<FixedPoint>(mount.kind).position.y});
		}
		// A plane or box may be turned, so it reaches as far as its largest half-extent either way.
		for (const Plane& plane : plan.planes)
			bounds.add({plane.centre.x, plane.centre.y}, std::max(plane.size.x, plane.size.y) / 2);
		for (const Box& box : plan.boxes)
			bounds.add({box.centre.x, box.centre.y}, std::hypot(box.size.x, box.size.y) / 2);
		for (const Prop& prop : plan.props)
		{
			bounds.add({prop.position.x, prop.position.y});
			if (prop.path)
				addPath(*prop.path);
		}
		for (const BoardMover& board : plan.boards)
			addPath(board.path);
		return bounds;
	}

	VisibilityGrid visibilityGrid(const RigPlan& plan, double height, double cell)
	{
		VisibilityGrid grid;
		grid.cell = cell;
		grid.height = height;
		Bounds bounds;
		if (plan.room)
		{
			const math::Vec2d half{plan.room->size.x / 2, plan.room->size.y / 2};
			bounds.add(plan.room->centre - half);
			bounds.add(plan.room->centre + half);
		}
		else
		{
			bounds = placed(plan);
		}
		if (bounds.empty() || !(cell > 0))
			return grid;
		const math::Vec2d extent = bounds.most - bounds.least;
		// A side a whole number of cells long is that many, not one more by rounding.
		grid.columns = std::max(1, int(std::ceil(extent.x / cell - 1e-9)));
		grid.rows = std::max(1, int(std::ceil(extent.y / cell - 1e-9)));
		const math::Vec2d middle = (bounds.least + bounds.most) / 2.0;
		grid.origin = middle - math::Vec2d{grid.columns * cell, grid.rows * cell} / 2.0;
		return grid;
	}

	std::vector<VisibilityCamera> visibilityCameras(const NominalLayout& layout)
	{
		std::vector<VisibilityCamera> cameras;
		for (const NominalLayout::Camera& camera : layout.cameras)
		{
			if (camera.planFromCamera && camera.model)
				cameras.push_back({camera.id, camera.name, *camera.model, *camera.planFromCamera});
		}
		return cameras;
	}

	std::vector<bool> seenBy(const VisibilityGrid& grid, const VisibilityCamera& camera, const DistanceCube& distances)
	{
		std::vector<bool> seen(grid.cells(), false);
		const render::DepthRange range;
		const double grazing = std::cos(kGrazingDegrees * kPi / 180);
		const math::RigidTransformd cameraFromPlan = camera.planFromCamera.inverse();
		const math::Vec3d eye = camera.planFromCamera.translation();
		for (int row = 0; row < grid.rows; ++row)
		{
			for (int column = 0; column < grid.columns; ++column)
			{
				const math::Vec3d toCell = grid.centre(column, row) - eye;
				const double r = math::length(toCell);
				if (!(r >= range.nearPlane && r <= range.farPlane))
					continue;
				const double cosine = std::abs(toCell.z) / r; // the plane's normal is the plan's +Z
				if (cosine < grazing)
					continue;
				const math::Vec3d d = cameraFromPlan.rotate(toCell) / r;
				const camera::Projection<double> pixel = camera::project(camera.model, d.x, d.y, d.z);
				if (!pixel.ok() || !camera::contains(camera.model, pixel.u, pixel.v))
					continue;
				const std::optional<DistanceCube::Sample> sample = distances.distance(d);
				if (!sample)
					continue;

				// Along the plane at slope s to the ray, a distance moves by the sample's angle times s.
				const double slope = std::sqrt(std::max(1 - cosine * cosine, 0.0)) / cosine;
				const double tolerance = r * (slope * sample->angle + kFloatTolerance);
				if (double(sample->distance) >= r - tolerance)
					seen[std::size_t(row) * std::size_t(grid.columns) + std::size_t(column)] = true;
			}
		}
		return seen;
	}

	VisibilityMap::VisibilityMap(VisibilityGrid grid)
		: m_grid(std::move(grid))
		, m_counts(m_grid.cells(), 0)
	{
	}

	void VisibilityMap::add(const core::Uuid& camera, std::vector<bool> seen)
	{
		assert(seen.size() == m_grid.cells() && "a camera's cells are seenBy's, for this map's grid");
		const auto at = std::find(m_cameras.begin(), m_cameras.end(), camera);
		const std::size_t which = std::size_t(at - m_cameras.begin());
		if (at == m_cameras.end())
		{
			m_cameras.push_back(camera);
			m_seen.emplace_back(m_grid.cells(), false);
		}
		std::vector<bool>& held = m_seen[which];
		for (std::size_t c = 0; c < m_counts.size(); ++c)
		{
			m_counts[c] = m_counts[c] - (held[c] ? 1u : 0u) + (seen[c] ? 1u : 0u);
		}
		held = std::move(seen);
	}

	std::vector<core::Uuid> VisibilityMap::camerasAt(int column, int row) const
	{
		std::vector<core::Uuid> cameras;
		const std::size_t c = index(column, row);
		for (std::size_t k = 0; k < m_cameras.size(); ++k)
		{
			if (m_seen[k][c])
				cameras.push_back(m_cameras[k]);
		}
		return cameras;
	}
} // namespace lain::rigplan
