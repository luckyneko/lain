#pragma once

// One pinhole view of a scene, as it is rasterised: an undistorted camera's own, or one of a ray table's
// tiles. Private to lain::render.

#include "blocks.h"

#include <lain/camera/cameramodel.h>
#include <lain/image/color.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>

#include <cstddef>
#include <cstdint>

namespace lain::render::detail
{
	struct View
	{
		math::RigidTransformd worldFromView; // from lain's camera frame: X right, Y down, Z forward
		camera::ImageGeometry image;
		camera::Intrinsics intrinsics;
		double nearPlane = 0;
		double farPlane = 0;

		// Its view-frame points in Vulkan's clip space: a point that projects to pixel (u, v) lands at the
		// centre of framebuffer pixel (u, v), at depth 0 on the near plane and 1 on the far one.
		math::Mat4d clipFromView() const;
	};

	// `view`'s constants, under `ambient` light and `lights` lights, encoded for a display when `encode`.
	FrameConstants frameConstants(const View& view, const image::ColorRGBf& ambient, std::size_t lights, bool encode);
} // namespace lain::render::detail
