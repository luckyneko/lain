#pragma once

#include <lain/camera/cameramodel.h>
#include <lain/camera/cubeface.h>
#include <lain/image/image.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>
#include <lain/render/camera.h>
#include <lain/render/target.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lain::rigplan
{
	// How far a camera sees along its rays (CONTEXT.md, "Visibility map"; ADR-0028): the distance to the
	// nearest surface in each direction its image reaches, held on the faces of the cube at its optical
	// centre (camera::CubeFace), each `size` texels a side and 90 degrees across, as a renderer draws them
	// into a render::Target::Kind::Distance target. Only the faces its image reaches are held:
	// a face is reached when a ray of the image's border falls on it, or, for the front face, when the
	// camera's axis lies inside the image. So a narrow lens needs its front face alone, and a fisheye all
	// five; never the back, since every camera model sees only what is in front of it.
	//
	// A face is drawn by whoever holds a renderer, one at a time (camera, then set), so a host on a frame
	// loop can spread a cube over several frames, and read on any thread once drawn (distance).
	class DistanceCube
	{
	public:
		// The cube of a camera of `model` at `worldFromCamera` (camera-frame coordinates, X right, Y down, Z
		// forward), its faces `size` texels a side and none of them drawn yet.
		DistanceCube(const camera::CameraModel& model, const math::RigidTransformd& worldFromCamera, std::uint32_t size);

		// The camera it is the cube of.
		const camera::CameraModel& model() const { return m_model; }
		const math::RigidTransformd& worldFromCamera() const { return m_worldFromCamera; }

		std::size_t faces() const { return m_faces.size(); }

		// How near and how far a cube sees along a ray, in metres.
		static constexpr double kNearest = 0.05;
		static constexpr double kFarthest = 100;

		// Face `face`, the 90-degree pinhole that sees it from the cube's camera's optical centre: draw it through
		// render::Renderer::render into a Distance target, and set() what it drew. Its near plane is
		// kNearest times the cosine of a face's widest angle, since a camera's near plane is measured along
		// its axis. None for a face the cube has not.
		std::optional<render::Camera> camera(std::size_t face) const;

		// Holds `distances` as face `face`'s: render::Renderer::render of camera(face) into
		// Target::Kind::Distance, so Gray32F at the face's size. Returns why it was refused, or empty.
		std::vector<std::string> set(std::size_t face, image::Image distances);

		// Whether every face is set.
		bool complete() const;

		// What a cube holds along a direction.
		struct Sample
		{
			float distance = render::kNoSurface; // to the nearest surface, in metres, or render::kNoSurface
			// The widest angle, in radians, between the direction asked for and the ray the distance was
			// drawn along: within one texel's at the face's centre, where a texel spans the most.
			double angle = 0;
		};

		// What the cube holds along camera-frame direction `d`: the texel nearest it on the face it falls
		// on, never blended with its neighbours, since at a silhouette two distances averaged reach
		// neither. None when that face is not held or not yet set.
		std::optional<Sample> distance(const math::Vec3d& d) const;

	private:
		struct Face
		{
			camera::CubeFace axis = camera::CubeFace::Front;
			image::Image distances;
		};
		camera::CameraModel m_model;
		math::RigidTransformd m_worldFromCamera;
		std::uint32_t m_size;
		std::vector<Face> m_faces;
	};
} // namespace lain::rigplan
