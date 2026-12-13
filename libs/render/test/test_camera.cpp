// Unit: a pinhole's clip space and a camera's rays against lain's own projection, and what makes a
// camera undrawable. No device.

#include <lain/render/camera.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <memory>

using namespace lain;
using namespace lain::render;

TEST_CASE("a pinhole's clip space puts a point where lain's projection does", "[render][camera]")
{
	const Camera v(math::RigidTransformd{}, Pinhole{{640, 480}, {500.0, 520.0, 319.2, 241.7}}, DepthRange{0.1, 50});
	const camera::CameraModel model = testing::modelOf(v);
	const math::Mat4d clip = testing::pinholeOf(v).clipFromCamera(v.depth());

	for (const math::Vec3d& point : {math::Vec3d{0.3, -0.2, 2.0}, math::Vec3d{-1.1, 0.7, 3.5}, math::Vec3d{0.0, 0.0, 0.1},
									 math::Vec3d{2.0, 1.5, 49.0}, math::Vec3d{-0.04, 0.03, 0.2}})
	{
		const math::Vec4d c = clip * math::Vec4d{point, 1.0};
		// Framebuffer x runs over [0, width); a pixel's centre is half a pixel in.
		const double framebufferX = (c.x / c.w + 1) / 2 * v.image().width;
		const double framebufferY = (c.y / c.w + 1) / 2 * v.image().height;
		const camera::Projection<double> projected = camera::project(model, point.x, point.y, point.z);
		REQUIRE(projected.ok());
		CHECK(framebufferX - 0.5 == Catch::Approx(projected.u).margin(1e-9));
		CHECK(framebufferY - 0.5 == Catch::Approx(projected.v).margin(1e-9));
	}
}

TEST_CASE("a pinhole's depth runs from 0 at near to 1 at far", "[render][camera]")
{
	const Pinhole pinhole{{64, 48}, {40, 40, 31.5, 23.5}};
	const math::Mat4d clip = pinhole.clipFromCamera(DepthRange{0.25, 12});
	auto depth = [&](double z)
	{
		const math::Vec4d c = clip * math::Vec4d{0.0, 0.0, z, 1.0};
		return c.z / c.w;
	};
	CHECK(depth(0.25) == Catch::Approx(0.0).margin(1e-12));
	CHECK(depth(12) == Catch::Approx(1.0).margin(1e-12));
	CHECK(depth(1) < depth(2)); // nearer is smaller, so a Less test keeps the nearer
}

TEST_CASE("a pinhole camera's ray through a pixel passes through where lain's projection puts that pixel", "[render][camera]")
{
	const math::RigidTransformd worldFromCamera{math::angleAxis(0.3, math::normalize(math::Vec3d{0.2, 1.0, -0.4})), {0.5, -1.0, 2.0}};
	const Camera v(worldFromCamera, Pinhole{{640, 480}, {500.0, 520.0, 319.2, 241.7}});
	const camera::CameraModel model = testing::modelOf(v);
	for (const math::Vec2d& pixel : {math::Vec2d{0.0, 0.0}, math::Vec2d{319.2, 241.7}, math::Vec2d{611.5, 17.25}})
	{
		const math::Ray3d ray = v.ray(pixel);
		CHECK(math::length(ray.origin - worldFromCamera.translation()) < 1e-12);
		CHECK(std::abs(math::length(ray.direction) - 1) < 1e-12);
		const math::Vec3d inCamera = worldFromCamera.inverse().rotate(ray.direction);
		const camera::Projection<double> projected = camera::project(model, inCamera.x, inCamera.y, inCamera.z);
		REQUIRE(projected.ok());
		CHECK(projected.u == Catch::Approx(pixel.x).margin(1e-9));
		CHECK(projected.v == Catch::Approx(pixel.y).margin(1e-9));
	}
}

TEST_CASE("a model camera's ray through a pixel is the model's own, turned into the world", "[render][camera]")
{
	const auto model = std::make_shared<const camera::CameraModel>(*camera::CameraModel::create(testing::strongCamera(5, 0.25)).model); // the fisheye
	const math::RigidTransformd worldFromCamera{math::angleAxis(-0.7, math::normalize(math::Vec3d{1.0, 0.3, 0.2})), {1.0, 2.0, -3.0}};
	const Camera v(worldFromCamera, ModelLens(model), DepthRange{0.05, 30});
	CHECK(v.problems().empty());
	CHECK(v.image() == model->image());
	for (const math::Vec2d& pixel : {math::Vec2d{0.0, 0.0}, math::Vec2d{model->image().width / 2.0, model->image().height / 2.0},
									 math::Vec2d{model->image().width - 1.0, 3.25}})
	{
		const math::Ray3d ray = v.ray(pixel);
		CHECK(math::length(ray.origin - worldFromCamera.translation()) < 1e-12);
		CHECK(std::abs(math::length(ray.direction) - 1) < 1e-12);
		// Back through the model, it lands on the pixel it was cast through.
		const math::Vec3d inCamera = worldFromCamera.inverse().rotate(ray.direction);
		const camera::Projection<double> projected = camera::project(*model, inCamera.x, inCamera.y, inCamera.z);
		REQUIRE(projected.ok());
		CHECK(projected.u == Catch::Approx(pixel.x).margin(1e-6));
		CHECK(projected.v == Catch::Approx(pixel.y).margin(1e-6));
	}
}

TEST_CASE("a camera that cannot be drawn says why", "[render][camera]")
{
	const Camera good = testing::pinhole(64, 48, 40, 31.5, 23.5);
	CHECK(good.problems().empty());
	CHECK(Camera{}.problems().size() == 2); // an empty image, and no focal length

	const Pinhole& lens = testing::pinholeOf(good);
	const auto with = [&](const camera::ImageGeometry& image, const camera::Intrinsics& k, const DepthRange& depth)
	{ return Camera(good.worldFromCamera(), Pinhole{image, k}, depth); };
	const camera::Intrinsics k = lens.intrinsics;
	CHECK(with({64, 0}, k, good.depth()).problems().size() == 1);
	CHECK(with(lens.image, {k.fx, 0, k.cx, k.cy}, good.depth()).problems().size() == 1);
	CHECK(with(lens.image, {k.fx, k.fy, std::numeric_limits<double>::quiet_NaN(), k.cy}, good.depth()).problems().size() == 1);
	CHECK(with(lens.image, k, DepthRange{5, 1}).problems().size() == 1);
	CHECK(with(lens.image, k, DepthRange{0, 1}).problems().size() == 1);

	const double nan = std::numeric_limits<double>::quiet_NaN();
	CHECK(Camera(math::RigidTransformd{math::Quatd{1.0, 0.0, 0.0, 0.0}, {nan, 0.0, 0.0}}, lens, good.depth()).problems().size() == 1);
	CHECK(Camera(good.worldFromCamera(), ModelLens(nullptr), good.depth()).problems().size() == 1); // no model

	// Settings a capture cannot be drawn to, each said once.
	const auto model = std::make_shared<const camera::CameraModel>(testing::modelOf(good));
	CHECK(Camera(good.worldFromCamera(), ModelLens(model), good.depth()).problems().empty());
	const auto settingsWith = [&](const std::function<void(CaptureSettings&)>& change)
	{
		CaptureSettings settings;
		change(settings);
		return Camera(good.worldFromCamera(), ModelLens(model, settings), good.depth()).problems().size();
	};
	CHECK(settingsWith([](CaptureSettings& s)
					   { s.samples = 0; }) == 1);
	CHECK(settingsWith([](CaptureSettings& s)
					   { s.oversampling = 0.5; }) == 1);
	CHECK(settingsWith([](CaptureSettings& s)
					   { s.interpolationTolerance = 0; }) == 1);
	CHECK(settingsWith([](CaptureSettings& s)
					   { s.maxTileSide = 4; }) == 1);
}
