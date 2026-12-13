#pragma once

// Why a value cannot be drawn: each of lain::render's plain values (types.h) is checked here, by
// whichever class takes it, rather than by itself. Private to lain::render.

#include "lain/render/overlay.h"
#include "lain/render/types.h"

#include <lain/image/color.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lain::render::detail
{
	// Whether a surface, a light or a mark can have colour `c`: finite and not negative.
	inline bool usableColour(const image::ColorRGBf& c)
	{
		return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && c.r >= 0 && c.g >= 0 && c.b >= 0;
	}

	// A colour or shininess that is negative or not finite, or a texture that is empty or does not say
	// what colour space its values are in.
	std::vector<std::string> materialProblems(const Material& material);

	// A position that is not finite, a colour or intensity that is negative or not finite, or a cone with
	// no direction or that is not 0 <= inner < outer <= 180 degrees.
	std::vector<std::string> lightProblems(const Light& light);

	// A mesh that is missing or not usable (mesh::validate, only when `checkMesh` is set: a scene checks
	// each mesh once, however many instances share it), not one material for each of the mesh's, a
	// transform that is not finite, or a material that cannot be drawn.
	std::vector<std::string> instanceProblems(const Instance& instance, bool checkMesh);

	// A range that is not 0 < near < far, both finite.
	std::vector<std::string> depthProblems(const DepthRange& depth);

	// An end that is not finite, a colour that is negative or not finite, or a width that is not
	// positive and finite.
	std::vector<std::string> strokeProblems(const Stroke& stroke);

	// Axes that are not unit length and at right angles, a spacing or an extent that is not positive and
	// finite, an origin that is not finite, or a colour that is negative or not finite.
	std::vector<std::string> gridProblems(const Grid& grid);

	// The least a capture's tile may be a side, so it holds a face's guard bands and something between.
	constexpr std::uint32_t kMinTileSide = 8;

	// No ray a pixel, an intermediate image coarser than the camera (oversampling under 1), a tolerance
	// that is not positive and finite, or tiles smaller than kMinTileSide.
	std::vector<std::string> captureProblems(const CaptureSettings& settings);
} // namespace lain::render::detail
