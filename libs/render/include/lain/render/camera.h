#pragma once

#include <lain/camera/cameramodel.h>
#include <lain/math/ray.h>
#include <lain/math/rigidtransform.h>
#include <lain/math/types.h>

namespace lain::render
{
	// What a scene is seen from: a camera model, where it stands, and how deep it sees. The model may have
	// any distortion or none, and says how large a picture is. It is told apart from another by its
	// parameters, so an equal model made again is the same one to a renderer.
	struct Camera
	{
		camera::CameraModel model;
		math::RigidTransformd worldFromCamera = {}; // from lain's camera frame: X right, Y down, Z forward
		// Metres along the camera's axis, 0 < near < far. Not `near` and `far`, which <windows.h> defines.
		double nearPlane = 0.05;
		double farPlane = 100;

		// The ray from the camera through `pixel`, in the world, its direction unit length: what a click there
		// points at. A pixel outside the model's domain gives the camera's axis.
		math::Ray3d ray(const math::Vec2d& pixel) const;
	};
} // namespace lain::render
