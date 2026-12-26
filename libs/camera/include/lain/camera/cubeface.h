#pragma once

#include <lain/math/types.h>

#include <array>

namespace lain::camera
{
	// A face of the cube about a camera's optical centre: a pinhole looking along an axis of lain's camera
	// frame (X right, Y down, Z forward). Every ray a camera model gives falls on one, however wide its
	// lens, so whatever is drawn along a camera's rays through pinholes is drawn on them: a capture
	// render's intermediate image (lain::render, ADR-0028), a visibility map's distances. There is no back
	// face: every camera model sees only what is in front of it (Z > 0).
	enum class CubeFace
	{
		Front, // +Z
		Right, // +X
		Left,  // -X
		Down,  // +Y
		Up,	   // -Y
	};

	// Every face, in order: a face's place in it is its value.
	inline constexpr std::array<CubeFace, 5> kCubeFaces = {CubeFace::Front, CubeFace::Right, CubeFace::Left, CubeFace::Down, CubeFace::Up};

	// A face's frame in the camera frame: a signed permutation, a proper rotation, whose columns are the
	// face's X (right), Y (down) and Z (forward). So a face is a pinhole of lain's own camera convention,
	// turned to look along its axis.
	math::Mat3d cameraFromFace(CubeFace face);

	// The face camera-frame direction `d` falls on: the one along whose axis `d` is largest, ties going to
	// the earlier face in CubeFace's order. A capture's remap applies the same rule.
	CubeFace cubeFaceOf(const math::Vec3d& d);

	// `d` in `face`'s frame: transpose(cameraFromFace(face)) * d, which for a signed permutation is only
	// choosing and negating components. A capture's remap does the same.
	math::Vec3d inFace(CubeFace face, const math::Vec3d& d);
} // namespace lain::camera
