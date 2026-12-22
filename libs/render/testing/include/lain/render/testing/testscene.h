#pragma once

#include <lain/camera/cameramodel.h>
#include <lain/image/color.h>
#include <lain/image/image.h>
#include <lain/image/imageview.h>
#include <lain/image/transfercurve.h>
#include <lain/mesh/mesh.h>
#include <lain/render/camera.h>
#include <lain/render/scene.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>

namespace lain::render::testing
{
	// A square two metres across in its mesh's XY plane, facing -Z (normals included unless asked
	// not to be), with one material. Its texture coordinates are laid out so a camera at rest, which
	// looks along +Z with Y down, sees its picture upright: v = 1 along the square's -Y edge.
	// `uvScale` repeats the picture that many times across.
	inline std::shared_ptr<const mesh::Mesh> square(bool normals = true, float uvScale = 1, math::Vec3f normal = {0.0f, 0.0f, -1.0f})
	{
		mesh::Mesh mesh;
		mesh.positions = {{-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f}};
		if (normals)
			mesh.normals = {normal, normal, normal, normal};
		mesh.uvs = {{0.0f, uvScale}, {uvScale, uvScale}, {uvScale, 0.0f}, {0.0f, 0.0f}};
		mesh.indices = {0, 1, 2, 0, 2, 3};
		mesh.parts = {{0, 0, 6}};
		mesh.materials = {mesh::Material{}};
		return std::make_shared<const mesh::Mesh>(std::move(mesh));
	}

	// An undistorted camera at rest at the world's origin: the world's axes are the camera frame's.
	inline Camera pinhole(std::uint32_t width, std::uint32_t height, double f, double cx, double cy)
	{
		return Camera{*camera::CameraModel::create({{width, height}, {f, f, cx, cy}, camera::NoDistortion{}}).model, {}, 0.1, 20};
	}

	// A grey wall (or one of `colour`) half a metre each side of the axis, 2 m away, in front of a blue
	// background, under ambient light alone, so each is one colour everywhere.
	inline Scene wall(image::ColorRGBf colour = {0.5f, 0.5f, 0.5f})
	{
		Scene scene;
		scene.instances.push_back(Instance{square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), math::Vec3d{0.5}), {Material{colour}}});
		scene.ambient = {1.0f, 1.0f, 1.0f};
		scene.background = {0.05f, 0.1f, 0.8f};
		return scene;
	}

	// A pixel of a target of light.
	inline image::ColorRGBAf pixel(const image::Image& picture, int x, int y)
	{
		return picture.as<image::ColorRGBAf>()(x, y);
	}

	// A pixel of a display: its 8-bit sRGB codes.
	inline std::array<int, 4> codes(const image::Image& picture, int x, int y)
	{
		const image::ColorRGBA8& p = picture.as<image::ColorRGBA8>()(x, y);
		return {p.r, p.g, p.b, p.a};
	}

	// Linear light as an 8-bit sRGB code, through lain's own curve.
	inline int encoded(float linear)
	{
		return int(std::lround(image::transferCurve(image::ColorSpace::sRGB).fromLinear(linear) * 255));
	}

	// Whether two codes are the same but for a device's rounding: at most one apart.
	inline bool sameCode(int actual, int expected)
	{
		return std::abs(actual - expected) <= 1;
	}
} // namespace lain::render::testing
