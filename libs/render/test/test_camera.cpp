// Unit: an undistorted view's clip space and a camera's rays against lain's own projection, and what makes
// a camera undrawable. No device. It looks inside at the view the renderer rasterises.

#include "checks.h"
#include "view.h"

#include <lain/camera/projection.h>
#include <lain/render/camera.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

using namespace lain;
using namespace lain::render;

TEST_CASE("an undistorted view's clip space puts a point where lain's projection does", "[render][camera]")
{
	const detail::View view{{}, {640, 480}, {500.0, 520.0, 319.2, 241.7}, 0.1, 50};
	const camera::CameraModel model = *camera::CameraModel::create({view.image, view.intrinsics, camera::NoDistortion{}}).model;
	const math::Mat4d clip = view.clipFromView();

	for (const math::Vec3d& point : {math::Vec3d{0.3, -0.2, 2.0}, math::Vec3d{-1.1, 0.7, 3.5}, math::Vec3d{0.0, 0.0, 0.1},
									 math::Vec3d{2.0, 1.5, 49.0}, math::Vec3d{-0.04, 0.03, 0.2}})
	{
		const math::Vec4d c = clip * math::Vec4d{point, 1.0};
		// Framebuffer x runs over [0, width); a pixel's centre is half a pixel in.
		const double framebufferX = (c.x / c.w + 1) / 2 * view.image.width;
		const double framebufferY = (c.y / c.w + 1) / 2 * view.image.height;
		const camera::Projection<double> projected = camera::project(model, point.x, point.y, point.z);
		REQUIRE(projected.ok());
		CHECK(framebufferX - 0.5 == Catch::Approx(projected.u).margin(1e-9));
		CHECK(framebufferY - 0.5 == Catch::Approx(projected.v).margin(1e-9));
	}
}

TEST_CASE("an undistorted view's depth runs from 0 at near to 1 at far", "[render][camera]")
{
	const math::Mat4d clip = detail::View{{}, {64, 48}, {40, 40, 31.5, 23.5}, 0.25, 12}.clipFromView();
	auto depth = [&](double z)
	{
		const math::Vec4d c = clip * math::Vec4d{0.0, 0.0, z, 1.0};
		return c.z / c.w;
	};
	CHECK(depth(0.25) == Catch::Approx(0.0).margin(1e-12));
	CHECK(depth(12) == Catch::Approx(1.0).margin(1e-12));
	CHECK(depth(1) < depth(2)); // nearer is smaller, so a Less test keeps the nearer
}

TEST_CASE("a camera's ray through a pixel is its model's own, turned into the world", "[render][camera]")
{
	const math::RigidTransformd worldFromCamera{math::angleAxis(-0.7, math::normalize(math::Vec3d{1.0, 0.3, 0.2})), {1.0, 2.0, -3.0}};
	for (int i = 0; i < testing::kStrongModelCount; ++i)
	{
		const Camera camera{*camera::CameraModel::create(testing::strongCamera(i, 0.25)).model, worldFromCamera};
		const camera::ImageGeometry image = camera.model.image();
		INFO(camera::displayName(camera.model.distortion()));
		for (const math::Vec2d& pixel : {math::Vec2d{0.0, 0.0}, math::Vec2d{image.width / 2.0, image.height / 2.0}, math::Vec2d{image.width - 1.0, 3.25}})
		{
			const math::Ray3d ray = camera.ray(pixel);
			CHECK(math::length(ray.origin - worldFromCamera.translation()) < 1e-12);
			CHECK(std::abs(math::length(ray.direction) - 1) < 1e-12);
			// Back through the model, it lands on the pixel it was cast through.
			const math::Vec3d inCamera = worldFromCamera.inverse().rotate(ray.direction);
			const camera::Projection<double> projected = camera::project(camera.model, inCamera.x, inCamera.y, inCamera.z);
			REQUIRE(projected.ok());
			CHECK(projected.u == Catch::Approx(pixel.x).margin(1e-6));
			CHECK(projected.v == Catch::Approx(pixel.y).margin(1e-6));
		}
	}
}

TEST_CASE("a camera that cannot be drawn says why", "[render][camera]")
{
	Camera camera = testing::pinhole(64, 48, 40, 31.5, 23.5);
	CHECK(detail::cameraProblem(camera).empty());
	camera.nearPlane = 0;
	CHECK(detail::cameraProblem(camera).find("near") != std::string::npos);
	camera.nearPlane = camera.farPlane;
	CHECK(detail::cameraProblem(camera).find("near") != std::string::npos);
	camera.nearPlane = 0.1;
	camera.farPlane = std::numeric_limits<double>::infinity();
	CHECK(detail::cameraProblem(camera).find("near") != std::string::npos);
	camera.farPlane = 20;
	camera.worldFromCamera = math::RigidTransformd{math::Quatd{1.0, 0.0, 0.0, 0.0}, {std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0}};
	CHECK(detail::cameraProblem(camera).find("pose") != std::string::npos);
}
