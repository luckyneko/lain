#include "lain/rigplan/distancecube.h"

#include <lain/camera/projection.h>
#include <lain/string/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace lain::rigplan
{
	static constexpr std::array<camera::CubeFace, 5> kFaces = {camera::CubeFace::Front, camera::CubeFace::Right, camera::CubeFace::Left,
															   camera::CubeFace::Down, camera::CubeFace::Up};
	// How close to a face's region a border ray may come and still reach it, as a difference of unit
	// components. A face entered only between two of the border's rays, a pixel apart, is entered by
	// less than a pixel's angle, which is under this for any camera of more than 70 pixels a radian.
	static constexpr double kFaceSlack = 0.02;

	// `d`'s component along the axis the face `axis` looks along.
	static double along(camera::CubeFace axis, const math::Vec3d& d)
	{
		return math::dot(d, camera::cameraFromFace(axis)[2]);
	}

	DistanceCube::DistanceCube(const camera::CameraModel& model, std::uint32_t size)
		: m_size(size)
	{
		std::array<bool, 5> reached{};
		const camera::Projection<double> axis = camera::project(model, 0.0, 0.0, 1.0);
		reached[std::size_t(camera::CubeFace::Front)] = axis.ok() && camera::contains(model, axis.u, axis.v);

		const auto border = [&](double u, double v)
		{
			const camera::Unprojection<double> ray = camera::unproject(model, u, v);
			if (!ray.ok())
				return;
			const math::Vec3d d = math::normalize(math::Vec3d{ray.x, ray.y, ray.z});
			double largest = -std::numeric_limits<double>::infinity();
			for (const camera::CubeFace a : kFaces)
				largest = std::max(largest, along(a, d));
			for (const camera::CubeFace a : kFaces)
			{
				if (along(a, d) >= largest - kFaceSlack)
					reached[std::size_t(a)] = true;
			}
		};
		// Every pixel along the image's outer edge, its corners included.
		const std::uint32_t w = model.image().width;
		const std::uint32_t h = model.image().height;
		for (std::uint32_t i = 0; i <= w; ++i)
		{
			border(i - 0.5, -0.5);
			border(i - 0.5, h - 0.5);
		}
		for (std::uint32_t j = 0; j <= h; ++j)
		{
			border(-0.5, j - 0.5);
			border(w - 0.5, j - 0.5);
		}

		for (const camera::CubeFace a : kFaces)
		{
			if (reached[std::size_t(a)])
				m_faces.push_back({a, image::Image{}});
		}
	}

	// A face's focal length in texels, 90 degrees across `size` texels: tan 45 is one.
	static double focalOf(std::uint32_t size)
	{
		return size / 2.0;
	}

	render::Camera DistanceCube::camera(std::size_t face, const math::RigidTransformd& worldFromCamera, const render::DepthRange& depth) const
	{
		if (face >= m_faces.size())
			return {};
		const math::RigidTransformd worldFromFace =
			worldFromCamera * math::RigidTransformd{math::quat_cast(camera::cameraFromFace(m_faces[face].axis)), math::Vec3d{0.0}};
		const double centre = (m_size - 1) / 2.0;
		// A face's corner's ray is 54.7 degrees off its axis, whose cosine is 1 / sqrt(3).
		const render::Pinhole lens{{m_size, m_size}, {focalOf(m_size), focalOf(m_size), centre, centre}};
		return render::Camera(worldFromFace, lens, render::DepthRange{depth.nearPlane / std::sqrt(3.0), depth.farPlane});
	}

	std::vector<std::string> DistanceCube::set(std::size_t face, image::Image distances)
	{
		if (face >= m_faces.size())
			return {string::format("the cube has no face {}, only {}", face, m_faces.size())};
		if (!distances.valid() || distances.pixelFormat() != image::PixelFormat::Gray32F || distances.width() != int(m_size) ||
			distances.height() != int(m_size))
			return {string::format("face {}'s distances are not Gray32F of {} x {}", face, m_size, m_size)};
		m_faces[face].distances = std::move(distances);
		return {};
	}

	bool DistanceCube::complete() const
	{
		return std::all_of(m_faces.begin(), m_faces.end(), [](const Face& face)
						   { return face.distances.valid(); });
	}

	std::optional<DistanceCube::Sample> DistanceCube::distance(const math::Vec3d& d) const
	{
		const camera::CubeFace axis = camera::cubeFaceOf(d);
		const auto held = std::find_if(m_faces.begin(), m_faces.end(), [&](const Face& face)
									   { return face.axis == axis; });
		if (held == m_faces.end() || !held->distances.valid())
			return std::nullopt;

		const math::Vec3d f = camera::inFace(axis, d);
		const double centre = (m_size - 1) / 2.0;
		const math::Vec2d texel = focalOf(m_size) * math::Vec2d{f.x / f.z, f.y / f.z} + math::Vec2d{centre};
		const int side = int(m_size);
		const int i = std::clamp(int(std::floor(texel.x + 0.5)), 0, side - 1);
		const int j = std::clamp(int(std::floor(texel.y + 0.5)), 0, side - 1);
		Sample sample;
		sample.distance = reinterpret_cast<const float*>(held->distances.data())[std::size_t(j) * std::size_t(side) + std::size_t(i)];
		// The nearest texel's ray is within half its diagonal of `d`, and what the rasteriser drew within a
		// sixteenth of a texel (Vulkan's least precision): under one texel's angle, which is at most
		// 1 / focal, at the face's centre.
		sample.angle = 1.0 / focalOf(m_size);
		return sample;
	}
} // namespace lain::rigplan
