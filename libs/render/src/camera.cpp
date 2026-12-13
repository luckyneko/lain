#include "lain/render/camera.h"

#include "checks.h"

#include <lain/camera/projection.h>
#include <lain/math/finite.h>

#include <cmath>
#include <utility>

namespace lain::render
{
	math::Mat4d Pinhole::clipFromCamera(const DepthRange& depth) const
	{
		// Pixel u spans framebuffer [u, u + 1), so lain's u (a pixel's centre) is framebuffer u + 0.5
		// and NDC x = 2 (u + 0.5) / width - 1, where u = fx X / Z + cx. Multiplying through by Z, the
		// clip-space w, makes it linear in the camera point; y the same. Depth is Vulkan's [0, 1].
		const camera::Intrinsics& k = intrinsics;
		const double w = image.width;
		const double h = image.height;
		const double n = depth.nearPlane;
		const double f = depth.farPlane;
		math::Mat4d m{0.0}; // GLM is column-major: m[column][row]
		m[0][0] = 2 * k.fx / w;
		m[2][0] = 2 * (k.cx + 0.5) / w - 1;
		m[1][1] = 2 * k.fy / h;
		m[2][1] = 2 * (k.cy + 0.5) / h - 1;
		m[2][2] = f / (f - n);
		m[3][2] = -f * n / (f - n);
		m[2][3] = 1;
		return m;
	}

	Camera::Camera(const math::RigidTransformd& worldFromCamera, Lens lens, const DepthRange& depth)
		: m_worldFromCamera(worldFromCamera)
		, m_lens(std::move(lens))
		, m_depth(depth)
	{
	}

	camera::ImageGeometry Camera::image() const
	{
		if (const Pinhole* pinhole = std::get_if<Pinhole>(&m_lens))
			return pinhole->image;
		const ModelLens& lens = std::get<ModelLens>(m_lens);
		return lens.model ? lens.model->image() : camera::ImageGeometry{};
	}

	math::Ray3d Camera::ray(const math::Vec2d& pixel) const
	{
		math::Vec3d inCamera{0.0, 0.0, 1.0};
		if (const Pinhole* pinhole = std::get_if<Pinhole>(&m_lens))
		{
			const camera::Intrinsics& k = pinhole->intrinsics;
			inCamera = math::Vec3d{(pixel.x - k.cx) / k.fx, (pixel.y - k.cy) / k.fy, 1.0};
		}
		else if (const ModelLens& lens = std::get<ModelLens>(m_lens); lens.model)
		{
			const camera::Unprojection<double> ray = camera::unproject(*lens.model, pixel.x, pixel.y);
			if (ray.ok())
				inCamera = math::Vec3d{ray.x, ray.y, ray.z};
		}
		return {m_worldFromCamera.translation(), math::normalize(m_worldFromCamera.rotate(inCamera))};
	}

	std::vector<std::string> Camera::problems() const
	{
		std::vector<std::string> problems;
		if (!math::isFinite(m_worldFromCamera))
			problems.push_back("the camera's pose is not finite");
		if (!detail::depthProblems(m_depth).empty())
			problems.push_back("the camera's depth range is not 0 < near < far");
		if (const Pinhole* pinhole = std::get_if<Pinhole>(&m_lens))
		{
			if (pinhole->image.width == 0 || pinhole->image.height == 0)
				problems.push_back("the pinhole's image is empty");
			const camera::Intrinsics& k = pinhole->intrinsics;
			if (!(std::isfinite(k.fx) && std::isfinite(k.fy) && k.fx > 0 && k.fy > 0))
				problems.push_back("the pinhole's focal length is not positive and finite");
			if (!(std::isfinite(k.cx) && std::isfinite(k.cy)))
				problems.push_back("the pinhole's principal point is not finite");
		}
		else
		{
			const ModelLens& lens = std::get<ModelLens>(m_lens);
			if (!lens.model)
				problems.push_back("the camera's model is missing");
			for (const std::string& problem : detail::captureProblems(lens.settings))
				problems.push_back(problem);
		}
		return problems;
	}
} // namespace lain::render
