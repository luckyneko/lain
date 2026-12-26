#include "lain/camera/cubeface.h"

namespace lain::camera
{
	math::Mat3d cameraFromFace(CubeFace face)
	{
		// GLM's constructor takes the columns in order: the face's X, then Y, then Z.
		switch (face)
		{
			case CubeFace::Front:
				return math::Mat3d{1, 0, 0, 0, 1, 0, 0, 0, 1};
			case CubeFace::Right: // right is the camera's back, down is down
				return math::Mat3d{0, 0, -1, 0, 1, 0, 1, 0, 0};
			case CubeFace::Left: // right is the camera's forward, down is down
				return math::Mat3d{0, 0, 1, 0, 1, 0, -1, 0, 0};
			case CubeFace::Down: // right is right, down is the camera's back
				return math::Mat3d{1, 0, 0, 0, 0, -1, 0, 1, 0};
			case CubeFace::Up: // right is right, down is the camera's forward
				return math::Mat3d{1, 0, 0, 0, 0, 1, 0, -1, 0};
		}
		return math::Mat3d{1.0};
	}

	CubeFace cubeFaceOf(const math::Vec3d& d)
	{
		CubeFace face = CubeFace::Front;
		double best = d.z;
		if (d.x > best)
		{
			face = CubeFace::Right;
			best = d.x;
		}
		if (-d.x > best)
		{
			face = CubeFace::Left;
			best = -d.x;
		}
		if (d.y > best)
		{
			face = CubeFace::Down;
			best = d.y;
		}
		if (-d.y > best)
			face = CubeFace::Up;
		return face;
	}

	math::Vec3d inFace(CubeFace face, const math::Vec3d& d)
	{
		switch (face)
		{
			case CubeFace::Front:
				return d;
			case CubeFace::Right:
				return {-d.z, d.y, d.x};
			case CubeFace::Left:
				return {d.z, d.y, -d.x};
			case CubeFace::Down:
				return {d.x, -d.z, d.y};
			case CubeFace::Up:
				return {d.x, d.z, -d.y};
		}
		return d;
	}
} // namespace lain::camera
