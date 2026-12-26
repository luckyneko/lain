#include "lain/render/camera.h"

#include <lain/camera/projection.h>

namespace lain::render
{
	math::Ray3d Camera::ray(const math::Vec2d& pixel) const
	{
		math::Vec3d inCamera{0.0, 0.0, 1.0};
		const camera::Unprojection<double> seen = camera::unproject(model, pixel.x, pixel.y);
		if (seen.ok())
			inCamera = math::Vec3d{seen.x, seen.y, seen.z};
		return {worldFromCamera.translation(), math::normalize(worldFromCamera.rotate(inCamera))};
	}
} // namespace lain::render
