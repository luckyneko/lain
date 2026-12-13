#pragma once

#include "lain/render/types.h"

#include <lain/camera/cameramodel.h>
#include <lain/math/ray.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace lain::render
{
	// A lens a camera draws through directly: lain's intrinsics over an image of `image`'s size, with
	// pixel (0, 0) at the centre of the top-left pixel. Never distorted, and one ray a pixel: what a
	// person looks at, or a distance is read from. A capture draws through a ModelLens instead.
	struct Pinhole
	{
		camera::ImageGeometry image;
		camera::Intrinsics intrinsics;

		// The camera frame into Vulkan's clip space, seeing `depth`: x right and y down, as the camera's,
		// a pixel's centre where lain's projection puts it, and depth 0 at the near plane and 1 at the far
		// one. So a point at pixel (u, v) of lain's projection lands at framebuffer coordinate
		// (u + 0.5, v + 0.5), where the rasteriser samples that pixel.
		math::Mat4d clipFromCamera(const DepthRange& depth) const;
	};

	// A lens a capture render draws through (ADR-0028): a camera model, distortion and all, and how
	// finely its capture is drawn. The renderer builds the model's ray table the first time it draws
	// through it, on the task pool, and keeps it while the model is held, for every camera that names the
	// same model with the same settings; Renderer::ready and prepare say when it is built.
	//
	// The model is held shared and immutable, as a scene's meshes are, so its address names it: a host
	// keeps one model while it is unchanged rather than making an equal one, which would be built again.
	struct ModelLens
	{
		std::shared_ptr<const camera::CameraModel> model;
		CaptureSettings settings;

		// A constructor, since clang's -Wmissing-field-initializers trips on {model} under -Wextra.
		explicit ModelLens(std::shared_ptr<const camera::CameraModel> model, const CaptureSettings& settings = {})
			: model(std::move(model))
			, settings(settings)
		{
		}
	};

	// A camera looking at a scene (CONTEXT.md, "Render camera"): lain's camera frame (X right, Y down,
	// Z forward) placed in the world, the depth it draws, and the lens its pixels see through: a pinhole
	// drawn directly, or a camera model, through which the renderer draws a capture render (ADR-0028).
	// What Renderer::record draws a scene from, whichever the lens.
	//
	// A cheap value, made again whenever its pose moves: a model is held shared, so copies share it, and
	// a renderer builds its ray table once however many cameras name it.
	class Camera
	{
	public:
		using Lens = std::variant<Pinhole, ModelLens>;

		// A camera seeing nothing: an empty pinhole, which problems() reports.
		Camera() = default;
		Camera(const math::RigidTransformd& worldFromCamera, Lens lens, const DepthRange& depth = {});

		const math::RigidTransformd& worldFromCamera() const { return m_worldFromCamera; }
		const Lens& lens() const { return m_lens; }
		const DepthRange& depth() const { return m_depth; }

		// The camera's centre, in the world.
		const math::Vec3d& eye() const { return m_worldFromCamera.translation(); }

		// The pixels it draws: its pinhole's image, or its model's. Empty for a model that is missing.
		camera::ImageGeometry image() const;

		// The ray from the camera's centre through `pixel`, in lain's pixel coordinates, in the world, its
		// direction unit length: what a click there points at. Through a model, lain's own unprojection
		// (camera::unproject), which a capture's ray table interpolates; a pixel the model gives no ray
		// (outside its distortion's domain) points along the camera's axis.
		math::Ray3d ray(const math::Vec2d& pixel) const;

		// Why it cannot be drawn: a pose that is not finite; a depth range that is not 0 < near < far, both
		// finite; a pinhole whose image is empty, whose focal length is not positive and finite, or whose
		// principal point is not finite; or a model that is missing, or settings a capture cannot be drawn
		// to (CaptureSettings). Empty when it can be. A model whose ray table cannot be built is said by
		// Renderer::prepare and record, which build it.
		std::vector<std::string> problems() const;

	private:
		math::RigidTransformd m_worldFromCamera;
		Lens m_lens;
		DepthRange m_depth;
	};
} // namespace lain::render
