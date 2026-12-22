#include "raytable.h"

#include <lain/camera/projection.h>
#include <lain/string/format.h>
#include <lain/task/task.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace lain::render::detail
{
	// Texels drawn beyond the sub-samples a face serves, on every side. A remap's float arithmetic may
	// land a sub-sample a little off where the CPU's double put it, and it must still find all four
	// texels of its bilinear blend drawn.
	static constexpr int kGuard = 2;
	// How far past the edge of a face's region a ray may still be given to it. The cells' own extent
	// covers every ray inside them; this covers the remap's float arithmetic on top. Like the guard
	// band, the open edge tiles and the texel either side of a tile's pixel rectangle, it is there for
	// the shader, whose float choices no CPU case can make: no ray of the test cameras reaches a face
	// none of its cell's corners belongs to, and for a pinhole none can.
	static constexpr double kWiden = 1e-5;
	// The front face alone serves no ray more than 80 degrees off its axis: past that, its plane is so
	// stretched that the cube's faces are always smaller.
	static const double kFrontOnlyCosine = std::cos(math::radians(80.0));
	// A storage buffer's least guaranteed range (maxStorageBufferRange), and what one corner or one
	// pixel's result takes of it.
	static constexpr std::size_t kBufferBytes = std::size_t{1} << 27;
	static constexpr std::size_t kEntryBytes = 16;

	static constexpr std::array<camera::CubeFace, 5> kAxes = {camera::CubeFace::Front, camera::CubeFace::Right, camera::CubeFace::Left, camera::CubeFace::Down, camera::CubeFace::Up};

	// How far `d` is inside the region of the face along `axis`: its component along that axis less
	// the largest along any other. Positive inside, negative outside.
	static double margin(camera::CubeFace axis, const math::Vec3d& d)
	{
		const double own = camera::inFace(axis, d).z;
		double other = -std::numeric_limits<double>::infinity();
		for (camera::CubeFace a : kAxes)
		{
			if (a != axis)
				other = std::max(other, camera::inFace(a, d).z);
		}
		return own - other;
	}

	bool RayTable::Tile::accepts(const math::Vec2d& texel) const
	{
		const double u = std::floor(texel.x);
		const double v = std::floor(texel.y);
		return (openLeft || u >= first.x) && (openRight || u < last.x) && (openTop || v >= first.y) && (openBottom || v < last.y);
	}

	RayTable::RayTable(camera::CameraModel model)
		: m_model(std::move(model))
	{
	}

	math::Vec3d RayTable::direction(double u, double v) const
	{
		const int w = int(m_model.image().width);
		const int h = int(m_model.image().height);
		const double a = u + 0.5;
		const double b = v + 0.5;
		const int i = std::clamp(int(std::floor(a)), 0, w - 1);
		const int j = std::clamp(int(std::floor(b)), 0, h - 1);
		const double t = a - i;
		const double s = b - j;
		const std::size_t row = std::size_t(w) + 1;
		const math::Vec3d c00{m_corners[std::size_t(j) * row + std::size_t(i)]};
		const math::Vec3d c10{m_corners[std::size_t(j) * row + std::size_t(i) + 1]};
		const math::Vec3d c01{m_corners[std::size_t(j + 1) * row + std::size_t(i)]};
		const math::Vec3d c11{m_corners[std::size_t(j + 1) * row + std::size_t(i) + 1]};
		const math::Vec3d top = c00 + t * (c10 - c00);
		const math::Vec3d bottom = c01 + t * (c11 - c01);
		return math::normalize(top + s * (bottom - top));
	}

	std::optional<std::size_t> RayTable::faceOf(const math::Vec3d& d) const
	{
		if (!m_cube)
			return std::size_t{0};
		const camera::CubeFace axis = camera::cubeFaceOf(d);
		for (std::size_t f = 0; f < m_faces.size(); ++f)
		{
			if (m_faces[f].axis() == axis)
				return f;
		}
		return std::nullopt;
	}

	std::uint32_t RayTable::bandRowsFor(std::uint32_t width)
	{
		const std::size_t perRow = (std::size_t(width) + 1) * kEntryBytes;
		const std::size_t rows = kBufferBytes / perRow;
		return std::uint32_t(rows > 1 ? rows - 1 : 1);
	}

	// The four corners of pixel (x, y), and how far its rays spread.
	struct Cell
	{
		std::array<math::Vec3d, 4> corners; // (x, y), (x + 1, y), (x, y + 1), (x + 1, y + 1)
		double spread = 0;					// the largest distance between two of them
	};

	static Cell cellAt(const std::vector<math::Vec3f>& corners, std::size_t row, std::size_t x, std::size_t y)
	{
		Cell cell;
		cell.corners = {math::Vec3d{corners[y * row + x]}, math::Vec3d{corners[y * row + x + 1]},
						math::Vec3d{corners[(y + 1) * row + x]}, math::Vec3d{corners[(y + 1) * row + x + 1]}};
		for (std::size_t a = 0; a < 4; ++a)
		{
			for (std::size_t b = a + 1; b < 4; ++b)
				cell.spread = std::max(cell.spread, math::length(cell.corners[a] - cell.corners[b]));
		}
		return cell;
	}

	// Whether any ray in `cell` may be given to the face along `axis`. A ray inside the cell is within
	// `spread` of some corner, and a margin moves by at most twice the distance a direction does, so a
	// cell none of whose corners is within twice its spread (and kWiden) of the face holds no ray of it.
	static bool member(camera::CubeFace axis, const Cell& cell)
	{
		const double reach = -(2 * cell.spread + kWiden);
		for (const math::Vec3d& c : cell.corners)
		{
			if (margin(axis, c) >= reach)
				return true;
		}
		return false;
	}

	// What one face candidate needs of the cells it serves: the extent of their corners on its plane at
	// unit focal, the least stretch a pixel step takes there, and the widest angle off its axis.
	struct FaceStats
	{
		bool any = false;
		bool tooWide = false; // a corner too near the face's plane to project onto it
		math::Vec2d min{std::numeric_limits<double>::infinity()};
		math::Vec2d max{-std::numeric_limits<double>::infinity()};
		double stretch = std::numeric_limits<double>::infinity(); // the least singular value of a cell's Jacobian
		double cosine = 1;

		void merge(const FaceStats& other)
		{
			any = any || other.any;
			tooWide = tooWide || other.tooWide;
			min = math::min(min, other.min);
			max = math::max(max, other.max);
			stretch = std::min(stretch, other.stretch);
			cosine = std::min(cosine, other.cosine);
		}
	};

	// The least singular value of the 2x2 matrix with columns `a` and `b`: how little a unit step of
	// the camera's pixels can move on a face's plane.
	static double leastSingularValue(const math::Vec2d& a, const math::Vec2d& b)
	{
		const double sum = math::dot(a, a) + math::dot(b, b);
		const double det = a.x * b.y - a.y * b.x;
		const double largest = std::sqrt(0.5 * (sum + std::sqrt(std::max(sum * sum - 4 * det * det, 0.0))));
		return largest > 0 ? std::abs(det) / largest : 0;
	}

	// Adds `cell`, seen from the face along `axis`, to `stats`. `minCosine` is the narrowest a corner's
	// angle to the axis may be before the face cannot serve it.
	static void addCell(FaceStats& stats, camera::CubeFace axis, const Cell& cell, double minCosine)
	{
		std::array<math::Vec2d, 4> p;
		for (std::size_t k = 0; k < 4; ++k)
		{
			const math::Vec3d f = camera::inFace(axis, cell.corners[k]);
			const double cosine = f.z / math::length(f);
			if (!(cosine > minCosine))
			{
				stats.tooWide = true;
				return;
			}
			p[k] = math::Vec2d{f.x / f.z, f.y / f.z};
			stats.min = math::min(stats.min, p[k]);
			stats.max = math::max(stats.max, p[k]);
			stats.cosine = std::min(stats.cosine, cosine);
		}
		const math::Vec2d du = 0.5 * ((p[1] - p[0]) + (p[3] - p[2]));
		const math::Vec2d dv = 0.5 * ((p[2] - p[0]) + (p[3] - p[1]));
		stats.stretch = std::min(stats.stretch, leastSingularValue(du, dv));
		stats.any = true;
	}

	// A face's texels at focal length `focal`: centred on its cells, so the shader's float coordinates
	// stay small, and wide enough that every ray's bilinear footprint, plus the guard, is drawn.
	static RayTable::Face faceOver(camera::CubeFace axis, const FaceStats& stats, double focal)
	{
		const math::Vec2d principalPoint = -focal * 0.5 * (stats.min + stats.max);
		const math::Vec2d low = focal * stats.min + principalPoint;
		const math::Vec2d high = focal * stats.max + principalPoint;
		return RayTable::Face(axis, focal, principalPoint, math::Vec2i{int(std::floor(low.x)) - kGuard, int(std::floor(low.y)) - kGuard},
							  math::Vec2i{int(std::floor(high.x)) + 1 + kGuard, int(std::floor(high.y)) + 1 + kGuard}, stats.cosine);
	}

	static double texelCount(const RayTable::Face& face)
	{
		return double(face.size().width) * double(face.size().height);
	}

	// [first, last] cut into pieces at most `side` drawn texels across, each drawing one texel past its
	// interior: the boundaries, first to last.
	static std::vector<int> cuts(int first, int last, std::uint32_t side)
	{
		const int span = last - first;
		const int interior = int(side) - 1;
		const int pieces = std::max(1, (span + interior - 1) / interior);
		const int step = (span + pieces - 1) / pieces;
		std::vector<int> at;
		for (int k = 0; k < pieces; ++k)
			at.push_back(first + k * step);
		at.push_back(last);
		return at;
	}

	static std::string statusName(camera::ProjectionStatus status)
	{
		switch (status)
		{
			case camera::ProjectionStatus::Ok:
				return "ok";
			case camera::ProjectionStatus::BehindCamera:
				return "behind the camera";
			case camera::ProjectionStatus::OutsideDomain:
				return "outside the distortion's domain";
			case camera::ProjectionStatus::NotConverged:
				return "its inverse did not converge";
		}
		return "unknown";
	}

	std::string RayTable::castCorners()
	{
		const std::size_t row = cornerRow();
		const std::size_t rows = std::size_t(m_model.image().height) + 1;
		m_corners.assign(row * rows, math::Vec3f{0.0f});
		// A row records its first corner without a ray, and how many it has.
		struct Missing
		{
			std::size_t count = 0;
			std::size_t first = 0;
			camera::ProjectionStatus why = camera::ProjectionStatus::Ok;
		};
		std::vector<Missing> missing(rows);
		task::range(std::ptrdiff_t{0}, std::ptrdiff_t(rows),
					[&](std::ptrdiff_t y)
					{
						for (std::size_t x = 0; x < row; ++x)
						{
							const camera::Unprojection<double> ray = camera::unproject(m_model, double(x) - 0.5, double(y) - 0.5);
							if (ray.ok())
							{
								m_corners[std::size_t(y) * row + x] = math::Vec3f{float(ray.x), float(ray.y), float(ray.z)};
								continue;
							}
							Missing& of = missing[std::size_t(y)];
							if (of.count++ == 0)
							{
								of.first = x;
								of.why = ray.status;
							}
						}
					});
		std::string problem;
		std::size_t others = 0;
		for (std::size_t y = 0; y < rows; ++y)
		{
			if (missing[y].count == 0)
				continue;
			others += missing[y].count;
			if (problem.empty())
			{
				problem = string::format("pixel corner ({}, {}) has no ray: {}", double(missing[y].first) - 0.5, double(y) - 0.5, statusName(missing[y].why));
				--others;
			}
		}
		if (others > 0)
			problem += string::format(", and {} other corners have none", others);
		return problem;
	}

	std::string RayTable::checkInterpolation(double tolerance)
	{
		const std::uint32_t width = m_model.image().width;
		const std::uint32_t height = m_model.image().height;
		// Each pixel centre's interpolated ray, projected back.
		struct Worst
		{
			double error = 0;
			std::uint32_t x = 0;
		};
		std::vector<Worst> worst(height);
		task::range(std::ptrdiff_t{0}, std::ptrdiff_t(height),
					[&](std::ptrdiff_t y)
					{
						Worst& of = worst[std::size_t(y)];
						for (std::uint32_t x = 0; x < width; ++x)
						{
							const math::Vec3d d = direction(double(x), double(y));
							const camera::Projection<double> p = camera::project(m_model, d.x, d.y, d.z);
							const double error = p.ok() ? std::hypot(p.u - double(x), p.v - double(y)) : std::numeric_limits<double>::infinity();
							if (!(error <= of.error))
								of = {error, x};
						}
					});
		std::size_t row = 0;
		for (std::size_t y = 0; y < height; ++y)
		{
			if (!(worst[y].error <= worst[row].error))
				row = y;
		}
		m_interpolationError = worst[row].error;
		const double allowed = tolerance * std::max(1.0, kToleranceWidth / double(width));
		if (m_interpolationError <= allowed)
			return {};
		return string::format("its lens is too strongly distorted for its resolution: the pixel-corner rays interpolate it {:.3g} px from where "
							  "they should be, at pixel ({}, {}), above the tolerance of {:.3g} px",
							  m_interpolationError, worst[row].x, row, allowed);
	}

	// What each candidate face needs of the cells it serves: the cube's faces (indices 0 to 4, in kAxes'
	// order), each serving the cells whose rays may be given to it, and the front face alone (kFrontOnly)
	// serving every cell.
	static constexpr std::size_t kFrontOnly = kAxes.size();
	using CandidateStats = std::array<FaceStats, kAxes.size() + 1>;

	static CandidateStats candidateStats(const std::vector<math::Vec3f>& corners, const camera::ImageGeometry& image)
	{
		const std::size_t row = std::size_t(image.width) + 1;
		std::vector<CandidateStats> rowStats(image.height);
		task::range(std::ptrdiff_t{0}, std::ptrdiff_t(image.height),
					[&](std::ptrdiff_t y)
					{
						CandidateStats& stats = rowStats[std::size_t(y)];
						for (std::size_t x = 0; x < image.width; ++x)
						{
							const Cell cell = cellAt(corners, row, x, std::size_t(y));
							for (std::size_t a = 0; a < kAxes.size(); ++a)
							{
								if (member(kAxes[a], cell))
									addCell(stats[a], kAxes[a], cell, 0.0);
							}
							addCell(stats[kFrontOnly], camera::CubeFace::Front, cell, kFrontOnlyCosine);
						}
					});
		CandidateStats stats;
		for (const CandidateStats& r : rowStats)
		{
			for (std::size_t a = 0; a < stats.size(); ++a)
				stats[a].merge(r[a]);
		}
		return stats;
	}

	std::string RayTable::chooseFaces(double oversampling)
	{
		const CandidateStats stats = candidateStats(m_corners, m_model.image());
		double cubeStretch = std::numeric_limits<double>::infinity();
		for (std::size_t a = 0; a < kAxes.size(); ++a)
		{
			if (stats[a].tooWide)
				return "a pixel spans too wide an angle for the intermediate image's faces";
			if (stats[a].any)
				cubeStretch = std::min(cubeStretch, stats[a].stretch);
		}
		if (!(cubeStretch > 0 && std::isfinite(cubeStretch)))
			return "the camera's pixels do not span an area on the intermediate image's faces";

		// One focal length for every face, so the texel density and the mip level a texture is sampled
		// at do not step where two faces meet.
		std::vector<Face> cubeFaces;
		double cubeTexels = 0;
		for (std::size_t a = 0; a < kAxes.size(); ++a)
		{
			if (!stats[a].any)
				continue;
			cubeFaces.push_back(faceOver(kAxes[a], stats[a], oversampling / cubeStretch));
			cubeTexels += texelCount(cubeFaces.back());
		}
		// The front face alone, when it can serve every ray in fewer texels.
		const FaceStats& front = stats[kFrontOnly];
		const bool frontUsable = front.any && !front.tooWide && front.stretch > 0 && std::isfinite(front.stretch);
		const Face frontFace = frontUsable ? faceOver(camera::CubeFace::Front, front, oversampling / front.stretch) : Face{};
		m_cube = !(frontUsable && texelCount(frontFace) <= cubeTexels);
		m_faces = m_cube ? std::move(cubeFaces) : std::vector<Face>{frontFace};

		const auto inRange = [](const math::Vec2i& texel)
		{ return std::abs(double(texel.x)) < double(1 << 30) && std::abs(double(texel.y)) < double(1 << 30); };
		for (const Face& face : m_faces)
		{
			if (!inRange(face.first()) || !inRange(face.last()))
				return "the intermediate image would be too large";
		}
		return {};
	}

	void RayTable::cutTiles(std::uint32_t maxSide)
	{
		// In rows of tiles, a face after another.
		for (std::size_t f = 0; f < m_faces.size(); ++f)
		{
			const std::vector<int> across = cuts(m_faces[f].first().x, m_faces[f].last().x, maxSide);
			const std::vector<int> down = cuts(m_faces[f].first().y, m_faces[f].last().y, maxSide);
			for (std::size_t j = 0; j + 1 < down.size(); ++j)
			{
				for (std::size_t i = 0; i + 1 < across.size(); ++i)
				{
					Tile tile;
					tile.face = f;
					tile.first = math::Vec2i{across[i], down[j]};
					tile.last = math::Vec2i{across[i + 1], down[j + 1]};
					tile.openLeft = i == 0;
					tile.openRight = i + 2 == across.size();
					tile.openTop = j == 0;
					tile.openBottom = j + 2 == down.size();
					m_tiles.push_back(tile);
				}
			}
		}
	}

	// A growing rectangle of camera pixels, [first, end).
	struct PixelRect
	{
		math::Vec2i first{std::numeric_limits<int>::max()};
		math::Vec2i end{std::numeric_limits<int>::min()};

		void merge(const math::Vec2i& otherFirst, const math::Vec2i& otherEnd)
		{
			first = math::min(first, otherFirst);
			end = math::max(end, otherEnd);
		}
	};

	// Whether `tile` may take a ray of a cell whose corners land on its face between `low` and `high`: a
	// texel either side of what it accepts.
	static bool mayServe(const RayTable::Tile& tile, const math::Vec2d& low, const math::Vec2d& high)
	{
		const bool across = (tile.openLeft || high.x + 1 >= tile.first.x) && (tile.openRight || low.x - 1 < tile.last.x);
		const bool down = (tile.openTop || high.y + 1 >= tile.first.y) && (tile.openBottom || low.y - 1 < tile.last.y);
		return across && down;
	}

	void RayTable::findServedPixels()
	{
		const std::uint32_t width = m_model.image().width;
		const std::uint32_t height = m_model.image().height;
		std::vector<std::vector<PixelRect>> rowRects(height, std::vector<PixelRect>(m_tiles.size()));
		task::range(std::ptrdiff_t{0}, std::ptrdiff_t(height),
					[&](std::ptrdiff_t y)
					{
						std::vector<PixelRect>& rects = rowRects[std::size_t(y)];
						for (std::size_t x = 0; x < width; ++x)
						{
							const Cell cell = cellAt(m_corners, cornerRow(), x, std::size_t(y));
							const math::Vec2i pixel{int(x), int(y)};
							for (std::size_t f = 0; f < m_faces.size(); ++f)
							{
								if (m_cube && !member(m_faces[f].axis(), cell))
									continue;
								math::Vec2d low{std::numeric_limits<double>::infinity()};
								math::Vec2d high{-std::numeric_limits<double>::infinity()};
								for (const math::Vec3d& c : cell.corners)
								{
									const math::Vec2d at = m_faces[f].texel(c);
									low = math::min(low, at);
									high = math::max(high, at);
								}
								for (std::size_t t = 0; t < m_tiles.size(); ++t)
								{
									if (m_tiles[t].face == f && mayServe(m_tiles[t], low, high))
										rects[t].merge(pixel, pixel + 1);
								}
							}
						}
					});
		for (std::size_t t = 0; t < m_tiles.size(); ++t)
		{
			PixelRect rect;
			for (const std::vector<PixelRect>& rects : rowRects)
				rect.merge(rects[t].first, rects[t].end);
			if (rect.first.x < rect.end.x && rect.first.y < rect.end.y)
			{
				m_tiles[t].pixelFirst = rect.first;
				m_tiles[t].pixelEnd = rect.end;
			}
		}
	}

	RayTableResult RayTable::build(const camera::CameraModel& model, const RayTableSettings& settings)
	{
		const std::uint32_t width = model.image().width;
		if (2 * (std::size_t(width) + 1) * kEntryBytes > kBufferBytes)
			return {nullptr, string::format("an image {} pixels wide cannot be remapped: two rows exceed a storage buffer", width)};

		// Not make_shared: the constructor is private, and only build fills a table in.
		std::shared_ptr<RayTable> table(new RayTable(model));
		std::string problem = table->castCorners();
		if (problem.empty())
			problem = table->checkInterpolation(settings.tolerance);
		if (problem.empty())
			problem = table->chooseFaces(settings.oversampling);
		if (!problem.empty())
			return {nullptr, std::move(problem)};
		table->cutTiles(settings.maxTileSide);
		table->findServedPixels();
		return {std::move(table), {}};
	}

	math::Vec2d RayTable::Face::texel(const math::Vec3d& d) const
	{
		const math::Vec3d p = camera::inFace(m_axis, d);
		return m_focal * math::Vec2d{p.x / p.z, p.y / p.z} + m_principalPoint;
	}

	View RayTable::Face::view(const math::RigidTransformd& worldFromCamera, double nearPlane, double farPlane, const math::Vec2i& first,
							  const math::Vec2i& last) const
	{
		View view;
		view.worldFromView = worldFromCamera * math::RigidTransformd{math::quat_cast(camera::cameraFromFace(m_axis)), math::Vec3d{0.0}};
		view.image = {std::uint32_t(last.x - first.x + 1), std::uint32_t(last.y - first.y + 1)};
		view.intrinsics = {m_focal, m_focal, m_principalPoint.x - first.x, m_principalPoint.y - first.y};
		view.nearPlane = nearPlane * m_nearScale;
		view.farPlane = farPlane;
		return view;
	}
} // namespace lain::render::detail
