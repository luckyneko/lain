#pragma once

#include <lain/camera/cameramodel.h>
#include <lain/image/image.h>

#include <archimedes/acmDevice.h>
#include <archimedes/acmRenderTarget.h>
#include <archimedes/acmTexture.h>

#include <memory>
#include <string>
#include <vector>

namespace lain::render
{
	// A picture on the device that a Renderer draws into (CONTEXT.md, "Render target"): what each of its
	// pixels holds and how it is stored, chosen once by its kind, and the texture that holds it. It owns
	// its picture; a renderer owns only what it needs to draw into it, and lets go of that once the target
	// is gone. So it is held by shared_ptr<const>, as Renderer::record takes it, and a pane that shows
	// one keeps one per frame in flight.
	//
	// Each drawing finishes it ready to sample in a fragment shader (texture(), in shader-read layout).
	// Its texture holds nothing before the first drawing recorded into it has run. A target is drawn into
	// from one thread at a time, and once a command buffer: what a drawing reads (the camera's constants,
	// a capture's sums) is written when it is recorded, so a second recording into the same target, in
	// the same command buffer or while a submission that drew into it is still running, would change what
	// the first reads. Its device must outlive it.
	class Target
	{
	public:
		enum class Kind
		{
			// The light each pixel receives from the surface it sees, or the scene's background: RGBA32F,
			// linear light, unquantised, with alpha as coverage, 1 where a surface was drawn and 0 where
			// none was. Read back as RGBA32F, ColorSpace::Linear, AlphaMode::Straight: a measurement.
			Light,
			// How far the camera sees (ADR-0028), for the visibility map: the metres from its centre to the
			// nearest surface the ray through each pixel's centre meets, along that ray, or kNoSurface.
			// Read back as Gray32F: a distance is not light, so it states no colour space, and no op that
			// averages light (a resize, a blur) will take it, since two surfaces' distances averaged is a
			// distance to neither. One sample a pixel, so a pixel at a silhouette is one surface's distance
			// and never a blend of the two either side of it.
			Distance,
			// The light, for someone to look at: lain's sRGB curve into 8-bit UNORM, as ImGui composes,
			// multisampled where the device allows (up to 4 samples), and opaque. Read back as RGBA8,
			// ColorSpace::sRGB.
			Display,
		};

		// A `kind` picture of `size` on `device`: check valid().
		Target(acm::Device& device, Kind kind, const camera::ImageGeometry& size);
		Target(Target&&) noexcept;
		Target& operator=(Target&&) noexcept;
		~Target();

		// Whether it can be drawn into, and why not: an empty size, or the device's refusal.
		bool valid() const;
		const std::vector<std::string>& problems() const;

		Kind kind() const;
		camera::ImageGeometry size() const;

		// The picture, for a pane or a later pass to sample: resolved, where the target is multisampled.
		const acm::Texture& texture() const;

		// What a renderer begins rendering on to draw into it.
		const acm::RenderTarget& renderTarget() const;

		// The picture read back, as its kind says, waiting for the device: invalid when the device refuses,
		// and meaningless before a drawing into it has run.
		image::Image read() const;

	private:
		struct State;
		std::unique_ptr<State> m;
	};
} // namespace lain::render
