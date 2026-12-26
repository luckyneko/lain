#pragma once

#include <lain/image/color.h>
#include <lain/image/image.h>
#include <lain/math/types.h>
#include <lain/mesh/mesh.h>

#include <memory>
#include <vector>

namespace lain::render
{
	// How a surface reflects light: Lambert's diffuse plus Blinn-Phong's highlight, lit from either side.
	struct Material
	{
		image::ColorRGBf diffuse{0.8f, 0.8f, 0.8f};
		// Multiplies the diffuse colour, at the mesh's texture coordinates (v up), repeated outside [0, 1].
		// It must say its colour space. One in 8-bit sRGB RGBA is copied to the device as it is; any other is
		// converted first, on the thread that renders it.
		std::shared_ptr<const image::Image> texture = nullptr;
		image::ColorRGBf specular{0.0f, 0.0f, 0.0f};
		float shininess = 0; // the highlight's exponent: larger is smaller and sharper, 0 is none
	};

	// One mesh placed in the world.
	struct Instance
	{
		std::shared_ptr<const mesh::Mesh> mesh = nullptr;
		math::Mat4d worldFromMesh{1.0}; // need not be rigid
		// materials[i] is what the mesh's material i is drawn with, in place of what its file says. One the
		// list does not reach is drawn as Material{}.
		std::vector<Material> materials = {};
	};

	// A light at a point, falling with the square of the distance: a surface facing it 1 m away receives
	// colour x intensity. It shines at full strength within innerDegrees of its direction and falls smoothly
	// to nothing at outerDegrees, so the default shines every way and anything narrower is a spot.
	struct Light
	{
		math::Vec3d position{0.0};
		image::ColorRGBf colour{1.0f, 1.0f, 1.0f};
		double intensity = 1;
		math::Vec3d direction{0.0, 0.0, 1.0}; // any length but zero
		double innerDegrees = 180;			  // 0 <= inner <= outer <= 180
		double outerDegrees = 180;
	};

	// What a renderer draws: meshes with their materials, and the lights on them. Metres, in whatever axes
	// the camera's pose is in too; colours are linear RGB.
	//
	// What a render costs is said by the types. A mesh or a texture is held by shared_ptr<const>: it is
	// checked and copied to the device the first time it is drawn, and that copy is kept for as long as
	// anything holds the pointer. Everything else is a plain value, written to the device on every render,
	// whether or not it changed: a few hundred bytes an instance.
	struct Scene
	{
		std::vector<Instance> instances = {};
		std::vector<Light> lights = {};
		image::ColorRGBf ambient{0.0f, 0.0f, 0.0f};	   // reflected by every surface, whatever lights it
		image::ColorRGBf background{0.0f, 0.0f, 0.0f}; // where no surface is
	};
} // namespace lain::render
