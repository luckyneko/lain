#pragma once

#include <lain/camera/cameramodel.h>
#include <lain/image/image.h>

#include <archimedes/acmDevice.h>
#include <archimedes/acmError.h>
#include <archimedes/acmRenderTarget.h>

#include <cstdint>
#include <limits>
#include <memory>

namespace lain::render
{
	// What a Distance picture holds where a pixel's ray meets nothing between the near and far planes.
	inline constexpr float kNoSurface = std::numeric_limits<float>::infinity();

	// A picture on the device that a renderer draws into, and what its pixels hold. A handle: every copy
	// names the same picture, so a pane that samples it and the renderer that draws it always agree, and one
	// is enough for a pane however many frames are in flight. A move is a copy, so none is ever empty. The
	// device must outlive it.
	class Target
	{
	public:
		enum class Kind
		{
			// The light each pixel receives, unquantised: RGBA32F, linear, its alpha how much of the pixel the
			// scene's surfaces, and a Draw's marks over them, cover. What a measurement or a synthetic capture reads back.
			Light,
			// The metres from the camera to the nearest surface of the scene along each pixel's centre ray, or
			// kNoSurface: Gray32F. Never an average of two surfaces, and never a Draw's marks, which are not
			// surfaces.
			Distance,
			// The light, to be looked at: sRGB in opaque RGBA8. What a pane shows.
			Display,
		};

		// `samples` is the rays a side that a pixel's light is averaged over, as a sensor's pixel gathers
		// light over its whole area: 4 is 16 rays a pixel, and 1 is its centre's ray alone, for a measurement
		// at a point. A Distance is always the centre's ray, and a Display through an undistorted camera is
		// smoothed by the device's own multisampling instead, up to 4 samples.
		Target(acm::Device& device, Kind kind, std::uint32_t samples = 4);
		Target(const Target&) = default;
		Target& operator=(const Target&) = default;
		~Target() = default;

		Kind kind() const;
		std::uint32_t samples() const;

		// The picture, for a host to sample: picture().texture(), ready for a fragment shader once a render
		// into it has run. Invalid until the first render or resize(), and another one after a change of size.
		const acm::RenderTarget& picture() const;

		// Makes the picture `size`, unless it is already, its pixels then nothing until it is rendered into.
		// A render does this itself, with the size of its camera's image. When the device refuses, it returns
		// why and the picture stays as it was.
		[[nodiscard]] acm::Error resize(const camera::ImageGeometry& size);

		// The picture read back, in the format its kind says, waiting for the device: what the last render
		// submitted drew. Invalid when none has drawn into it, or the device refuses.
		image::Image read() const;

	private:
		struct State;
		std::shared_ptr<State> m;
	};
} // namespace lain::render
