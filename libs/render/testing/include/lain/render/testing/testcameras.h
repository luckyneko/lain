#pragma once

// Strongly distorted cameras, one per distortion model, for tests of what a camera model's ray table
// draws: the table's own and its pictures' in libs/render/test, and the board claim's in
// plugins/camera/test.
//
// At scale 1 each is 640x480 with every intrinsic distinct (fx != fy, the principal point off the
// centre), so a transposed parameter moves the answer. The coefficients are strong where
// testcamera.h's are mild, since a picture through one has to bend straight lines visibly:
// Brown-Conrady's corner sits at a distorted radius of 1 with a k2 that keeps it from folding, and
// the fisheye sees about 168 degrees across its diagonal. A scale keeps the field of view and changes
// the resolution, through camera::scaled, as looking through a camera at a reduced resolution does.

#include <lain/camera/cameramodel.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

namespace lain::render::testing
{
	// The camera model `parameters` make, or the case fails.
	inline camera::CameraModel modelOf(const camera::CameraModelParameters& parameters)
	{
		const camera::ModelResult result = camera::CameraModel::create(parameters);
		REQUIRE(result.model.has_value());
		return *result.model;
	}

	inline constexpr int kStrongModelCount = 6;

	inline camera::CameraModelParameters strongCamera(int index, double scale = 1)
	{
		const double f = index == 5 ? 260 : 400;
		camera::CameraModelParameters p;
		p.image = {640, 480};
		p.intrinsics = {f, 1.01 * f, 330.25, 236.75};
		switch (index)
		{
			case 0:
				p.distortion = camera::NoDistortion{};
				break;
			case 1:
				p.distortion = camera::BrownConrady5{-0.25, 0.05, 0.001, -0.001, 0.0};
				break;
			case 2:
				p.distortion = camera::InverseBrownConrady5{-0.2, 0.05, 0.001, -0.001, 0.0};
				break;
			case 3:
				p.distortion = camera::ModifiedBrownConrady5{-0.25, 0.05, 0.001, -0.001, 0.0};
				break;
			case 4:
				p.distortion = camera::RationalBrownConrady8{-0.25, 0.05, 0.001, -0.001, 0.0, 0.05, 0.0, 0.0};
				break;
			default:
				p.distortion = camera::KannalaBrandt4{0.02, -0.005, 0.001, 0.0};
				break;
		}
		if (scale == 1)
			return p;
		const camera::ImageGeometry image{std::uint32_t(640 * scale), std::uint32_t(480 * scale)};
		return camera::scaled(*camera::CameraModel::create(p).model, image).model->parameters();
	}
} // namespace lain::render::testing
