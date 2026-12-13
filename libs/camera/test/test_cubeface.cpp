// Unit: the faces of the cube about a camera's optical centre (cubeface.h).

#include <lain/camera/cubeface.h>

#include <catch2/catch_test_macros.hpp>

#include <array>

using namespace lain;
using camera::CubeFace;

static constexpr std::array<CubeFace, 5> kFaces = {CubeFace::Front, CubeFace::Right, CubeFace::Left, CubeFace::Down, CubeFace::Up};

TEST_CASE("a cube face is a proper rotation looking along its axis", "[camera][cubeface]")
{
	for (const CubeFace face : kFaces)
	{
		const math::Mat3d r = camera::cameraFromFace(face);
		CHECK(math::determinant(r) == 1.0);
		CHECK(math::transpose(r) * r == math::Mat3d{1.0});
		CHECK(camera::cubeFaceOf(r[2]) == face);
		CHECK(r[2].z >= 0.0); // no face looks back
	}
	// Ties go to the earlier face, so a ray on a seam has one face.
	CHECK(camera::cubeFaceOf({1.0, 0.0, 1.0}) == CubeFace::Front);
	CHECK(camera::cubeFaceOf({1.0, 1.0, 0.5}) == CubeFace::Right);
	CHECK(camera::cubeFaceOf({-1.0, -1.0, 0.5}) == CubeFace::Left);
	CHECK(camera::cubeFaceOf({0.0, -1.0, 0.5}) == CubeFace::Up);
}

TEST_CASE("a direction in a cube face's frame is the face's rotation undone", "[camera][cubeface]")
{
	for (const CubeFace face : kFaces)
	{
		for (const math::Vec3d& d : {math::Vec3d{0.1, -0.2, 0.9}, math::Vec3d{-0.7, 0.3, 0.2}, math::Vec3d{0.4, 0.8, -0.3}})
		{
			const math::Vec3d undone = math::transpose(camera::cameraFromFace(face)) * d;
			CHECK(camera::inFace(face, d) == undone);
		}
	}
}
