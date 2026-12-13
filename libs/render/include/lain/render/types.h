#pragma once

// lain::render's vocabulary: the plain values its classes are spoken in, as archimedes' acmTypes.h is
// archimedes'. Each holds data and says what it means; none checks itself, and each is checked where it
// is used (Scene::problems, Camera::problems, Renderer::record). World coordinates are metres, in
// whatever axes a scene's author chose; colours and light are linear RGB.

#include <lain/image/color.h>
#include <lain/image/image.h>
#include <lain/math/types.h>
#include <lain/mesh/mesh.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lain::render
{
	// How a surface reflects light: Lambert's diffuse, its colour multiplied by a texture's, plus
	// Blinn-Phong's specular highlight (MTL's model), none by default. Lit from either side, since a plane
	// is seen from both and a room from inside. Its colours must be finite and not negative.
	struct Material
	{
		Material() = default;
		// A matte `diffuse`, under `texture` where there is one: spelled so, since a struct's braces with
		// fewer values than fields fail clang's -Wmissing-field-initializers.
		Material(const image::ColorRGBf& diffuseColour, std::shared_ptr<const image::Image> diffuseTexture = nullptr)
			: diffuse(diffuseColour)
			, texture(std::move(diffuseTexture))
		{
		}

		image::ColorRGBf diffuse{0.8f, 0.8f, 0.8f}; // a matte light grey, reflecting 0.8 of the light it receives
		// Multiplies the diffuse colour where there is one. Tagged with the colour space its values are
		// encoded in (sRGB for most pictures), sampled at the mesh's texture coordinates (OBJ's: v up, so
		// v = 1 is the picture's top row) and repeated outside [0, 1]. Only its colour channels are read:
		// surfaces are opaque. Held shared, and compared by pointer.
		std::shared_ptr<const image::Image> texture;
		image::ColorRGBf specular{0.0f, 0.0f, 0.0f};
		float shininess = 0; // Blinn-Phong's exponent: larger is a smaller, sharper highlight, and 0 is none

		bool operator==(const Material& rhs) const
		{
			return diffuse == rhs.diffuse && texture == rhs.texture && specular == rhs.specular && shininess == rhs.shininess;
		}
		bool operator!=(const Material& rhs) const { return !(*this == rhs); }
	};

	// A light at a point, shining every way, or into a cone about an axis: a spot. Its light falls with
	// the square of the distance: a surface facing it 1 m away is lit by its colour times its intensity,
	// in the renderer's own scale until lights gain physical units. Nothing casts a shadow yet (WORK.md
	// M15, *Not in this milestone*).
	struct Light
	{
		// A spot's cone: full intensity within the inner angle of its axis, falling smoothly to none at
		// the outer, 0 <= inner < outer <= 180 degrees.
		struct Cone
		{
			math::Vec3d direction{0.0, 0.0, 1.0}; // its axis, which need not be unit length, but not zero
			double innerDegrees = 0;
			double outerDegrees = 0;

			bool operator==(const Cone& rhs) const
			{
				return direction == rhs.direction && innerDegrees == rhs.innerDegrees && outerDegrees == rhs.outerDegrees;
			}
			bool operator!=(const Cone& rhs) const { return !(*this == rhs); }
		};

		Light() = default;
		// Spelled in full, since a struct's braces with fewer values than fields fail clang's
		// -Wmissing-field-initializers.
		explicit Light(const math::Vec3d& lightPosition, const image::ColorRGBf& lightColour = {1.0f, 1.0f, 1.0f}, double lightIntensity = 1,
					   std::optional<Cone> lightCone = std::nullopt)
			: position(lightPosition)
			, colour(lightColour)
			, intensity(lightIntensity)
			, cone(std::move(lightCone))
		{
		}

		math::Vec3d position{0.0, 0.0, 0.0};
		image::ColorRGBf colour{1.0f, 1.0f, 1.0f};
		double intensity = 1;
		std::optional<Cone> cone; // a spot's; without one it shines every way

		bool operator==(const Light& rhs) const
		{
			return position == rhs.position && colour == rhs.colour && intensity == rhs.intensity && cone == rhs.cone;
		}
		bool operator!=(const Light& rhs) const { return !(*this == rhs); }
	};

	// One mesh placed in the world. A mesh's own materials (what its file states) are replaced, one for
	// one, by the instance's: materials[i] is what the mesh's material i is drawn with.
	struct Instance
	{
		std::shared_ptr<const mesh::Mesh> mesh; // held shared and immutable, and compared by pointer
		// A point (x, y, z, 1) of the mesh into the world, which need not be rigid.
		math::Mat4d worldFromMesh{1.0};
		std::vector<Material> materials; // one for each of the mesh's

		bool operator==(const Instance& rhs) const { return mesh == rhs.mesh && worldFromMesh == rhs.worldFromMesh && materials == rhs.materials; }
		bool operator!=(const Instance& rhs) const { return !(*this == rhs); }
	};

	// How deep a camera draws, in metres in front of it: nothing nearer than the near plane, nothing
	// farther than the far one, 0 < near < far. Not `near` and `far`, which <windows.h> defines
	// as empty macros, so a consumer including it first (CLI11 does) could not compile this header.
	struct DepthRange
	{
		double nearPlane = 0.05;
		double farPlane = 100;
	};

	// What a Target::Kind::Distance picture holds where a texel's ray meets no surface between the
	// camera's near and far planes: nothing there to hide what lies behind, however far.
	inline constexpr float kNoSurface = std::numeric_limits<float>::infinity();

	// A drawing's outcome (Renderer::render): the picture, or why not. The picture is invalid when
	// there are problems.
	struct RenderResult
	{
		image::Image image;
		std::vector<std::string> problems;
	};

	// How a capture render samples one camera through its own model (ADR-0028), which the model's ray
	// table is built to (ModelLens). It rasterises an intermediate image, pinhole faces at the camera's
	// optical centre, then remaps it: each pixel is the mean of s x s rays the ray table gives. A bag of
	// independent knobs, each with its default.
	struct CaptureSettings
	{
		// s: rays a side per pixel, at x + (i + 0.5) / s - 0.5 and likewise in y, where
		// texturedscene.h's CPU renderer puts them, so a pixel integrates its footprint.
		std::uint32_t samples = 4;
		// m: a step of one camera pixel, in any direction, spans at least m texels of the intermediate
		// image, so the remap's own filtering stays below the camera's resolution.
		double oversampling = 2;
		// How far, in pixels, an interpolated ray may project from the point it was meant for before a
		// model's ray table is refused (Renderer::prepare).
		double interpolationTolerance = 0.01;
		// A tile's largest side as drawn, in texels. 4096 is the least maxImageDimension2D every Vulkan
		// device has, so a capture is tiled the same way on every device, and its intermediate image (16
		// bytes a texel) is at most 256 MiB. A host may raise it, and a renderer lowers it to what its
		// device draws. Smaller only to test tiling.
		std::uint32_t maxTileSide = 4096;

		bool operator==(const CaptureSettings& rhs) const
		{
			return samples == rhs.samples && oversampling == rhs.oversampling && interpolationTolerance == rhs.interpolationTolerance &&
				   maxTileSide == rhs.maxTileSide;
		}
		bool operator!=(const CaptureSettings& rhs) const { return !(*this == rhs); }
	};
} // namespace lain::render
