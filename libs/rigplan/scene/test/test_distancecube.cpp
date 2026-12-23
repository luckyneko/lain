// The distance cube, on the CPU: which faces a camera's image reaches, how a face is checked as it is
// set, and that a direction reads the one texel nearest it. Its faces are filled by hand here; what a
// renderer draws into them is render's test_distance.cpp's, and what a visibility map makes of them
// test_visibility.cpp's.

#include <lain/camera/projection.h>
#include <lain/render/testing/testcameras.h>
#include <lain/rigplan/scene/distancecube.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

using namespace lain;
using lain::rigplan::DistanceCube;

static camera::CameraModel modelOf(int strong)
{
	const camera::ModelResult result = camera::CameraModel::create(render::testing::strongCamera(strong));
	REQUIRE(result.model.has_value());
	return *result.model;
}

// A face `size` texels a side, every texel `distance`.
static image::Image filled(std::uint32_t size, float distance)
{
	image::Image face(int(size), int(size), image::PixelFormat::Gray32F);
	float* texels = reinterpret_cast<float*>(face.data());
	for (std::size_t i = 0; i < std::size_t(size) * size; ++i)
		texels[i] = distance;
	return face;
}

TEST_CASE("a camera's cube has the faces its image reaches", "[rigplan][distancecube]")
{
	// A pinhole sees through its front face alone, drawn as a 90-degree pinhole on its axis.
	const DistanceCube narrow(modelOf(0), math::RigidTransformd{}, 64);
	REQUIRE(narrow.faces() == 1);
	const std::optional<render::Camera> front = narrow.camera(0);
	REQUIRE(front);
	CHECK(front->model.image() == camera::ImageGeometry{64, 64});
	CHECK(front->model.intrinsics().fx == Catch::Approx(32).epsilon(1e-12));
	CHECK(front->model.intrinsics().cx == 31.5);
	CHECK(front->worldFromCamera.rotation() == math::Quatd{1.0, 0.0, 0.0, 0.0});
	CHECK_FALSE(narrow.camera(1)); // it has the one face
	CHECK(DistanceCube(modelOf(5), math::RigidTransformd{}, 64).faces() == 5);

	// Every ray of every strong camera's image falls on a face its cube has.
	for (int m = 0; m < render::testing::kStrongModelCount; ++m)
	{
		const camera::CameraModel model = modelOf(m);
		DistanceCube cube(model, math::RigidTransformd{}, 64);
		for (std::size_t f = 0; f < cube.faces(); ++f)
			REQUIRE(cube.set(f, filled(64, 1.0f)).empty());
		REQUIRE(cube.complete());
		int missing = 0;
		for (int v = 0; v < int(model.image().height); v += 7)
		{
			for (int u = 0; u < int(model.image().width); u += 7)
			{
				const camera::Unprojection<double> ray = camera::unproject(model, double(u), double(v));
				REQUIRE(ray.ok());
				missing += cube.distance({ray.x, ray.y, ray.z}) ? 0 : 1;
			}
		}
		INFO("model " << m);
		CHECK(missing == 0);
	}
}

TEST_CASE("each face of a cube is seen from its camera's optical centre, turned with its camera", "[rigplan][distancecube]")
{
	// A fisheye off the origin and turned about an axis of no symmetry.
	const camera::CameraModel model = modelOf(5);
	const math::RigidTransformd pose{math::angleAxis(0.7, math::normalize(math::Vec3d{1.0, 2.0, -0.5})), {3.0, -2.0, 1.5}};
	const DistanceCube cube(model, pose, 64);
	CHECK(cube.model() == model);
	CHECK(cube.worldFromCamera().rotation() == pose.rotation());
	CHECK(cube.worldFromCamera().translation() == pose.translation());

	REQUIRE(cube.faces() == 5);
	// camera::kCubeFaces' order, in which a cube holds the faces it has: a fisheye's are all of them.
	for (std::size_t f = 0; f < cube.faces(); ++f)
	{
		INFO("face " << f);
		const std::optional<render::Camera> face = cube.camera(f);
		REQUIRE(face);
		CHECK(face->worldFromCamera.translation() == pose.translation());
		const math::Vec3d ahead = pose.rotate(camera::cameraFromFace(camera::kCubeFaces[f])[2]);
		CHECK(math::distance(face->worldFromCamera.rotate({0.0, 0.0, 1.0}), ahead) < 1e-12);
	}
}

TEST_CASE("a cube takes a face only as a distance render draws it, and reads nothing until it has", "[rigplan][distancecube]")
{
	DistanceCube cube(modelOf(5), math::RigidTransformd{}, 32);
	REQUIRE(cube.faces() == 5);
	const math::Vec3d ahead{0.0, 0.0, 1.0};
	CHECK_FALSE(cube.distance(ahead).has_value());
	CHECK_FALSE(cube.complete());

	CHECK(cube.set(5, filled(32, 1.0f)).size() == 1);		// no such face
	CHECK(cube.set(0, filled(16, 1.0f)).size() == 1);		// not the face's size
	CHECK(cube.set(0, image::Image{}).size() == 1);			// nothing drawn
	image::Image colour(32, 32, image::PixelFormat::RGBA8); // not distances
	CHECK(cube.set(0, std::move(colour)).size() == 1);
	CHECK_FALSE(cube.distance(ahead).has_value());

	for (std::size_t f = 0; f < cube.faces(); ++f)
	{
		REQUIRE(cube.set(f, filled(32, float(f + 1))).empty());
		CHECK(cube.complete() == (f + 1 == cube.faces()));
	}
	// Ahead is the front face's, and straight up (the camera frame's -Y) another's.
	REQUIRE(cube.distance(ahead).has_value());
	CHECK(cube.distance(ahead)->distance == 1.0f);
	REQUIRE(cube.distance({0.0, -1.0, 0.1}).has_value());
	CHECK(cube.distance({0.0, -1.0, 0.1})->distance != 1.0f);
}

TEST_CASE("a cube's distance is its nearest texel's, never a blend of its neighbours", "[rigplan][distancecube]")
{
	DistanceCube cube(modelOf(0), math::RigidTransformd{}, 64);
	REQUIRE(cube.faces() == 1);
	const camera::Intrinsics k = cube.camera(0)->model.intrinsics();

	// A direction off the axis, and the texel the face's pinhole puts it nearest.
	const math::Vec3d d = math::normalize(math::Vec3d{0.3, -0.2, 1.0});
	const int ni = int(std::floor(k.fx * d.x / d.z + k.cx + 0.5));
	const int nj = int(std::floor(k.fy * d.y / d.z + k.cy + 0.5));

	// Something a centimetre away at every texel round the nearest, but not on it.
	image::Image ring = filled(64, 5.0f);
	float* texels = reinterpret_cast<float*>(ring.data());
	for (int j = nj - 1; j <= nj + 1; ++j)
	{
		for (int i = ni - 1; i <= ni + 1; ++i)
			texels[j * 64 + i] = (i == ni && j == nj) ? 5.0f : 0.01f;
	}
	REQUIRE(cube.set(0, std::move(ring)).empty());
	REQUIRE(cube.distance(d).has_value());
	CHECK(cube.distance(d)->distance == 5.0f);

	// And on it alone.
	image::Image dot = filled(64, 5.0f);
	reinterpret_cast<float*>(dot.data())[nj * 64 + ni] = 0.01f;
	REQUIRE(cube.set(0, std::move(dot)).empty());
	CHECK(cube.distance(d)->distance == 0.01f);

	// Within a texel's angle at the face's centre: 1 / focal.
	CHECK(cube.distance(d)->angle == 1.0 / 32);
}
