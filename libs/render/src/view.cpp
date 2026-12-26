#include "view.h"

namespace lain::render::detail
{
	math::Mat4d View::clipFromView() const
	{
		// Pixel u spans framebuffer [u, u + 1), so lain's u (a pixel's centre) is framebuffer u + 0.5
		// and NDC x = 2 (u + 0.5) / width - 1, where u = fx X / Z + cx. Multiplying through by Z, the
		// clip-space w, makes it linear in the view's point; y the same. Depth is Vulkan's [0, 1].
		const camera::Intrinsics& k = intrinsics;
		const double w = image.width;
		const double h = image.height;
		const double n = nearPlane;
		const double f = farPlane;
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

	FrameConstants frameConstants(const View& view, const image::ColorRGBf& ambient, std::size_t lights, bool encode)
	{
		FrameConstants frame{};
		const math::Mat4d clip = view.clipFromView();
		copyMatrix(clip * view.worldFromView.inverse().matrix(), frame.clipFromWorld);
		for (math::length_t r = 0; r < 4; ++r)
			frame.cameraAxis[r] = float(clip[2][r]);
		copyVector(view.worldFromView.translation(), 1.0, frame.eye);
		copyVector(math::Vec3d{ambient.r, ambient.g, ambient.b}, 0.0, frame.ambient);
		frame.lightCount = std::uint32_t(lights);
		frame.encode = encode ? 1u : 0u;
		frame.extent[0] = float(view.image.width);
		frame.extent[1] = float(view.image.height);
		return frame;
	}
} // namespace lain::render::detail
