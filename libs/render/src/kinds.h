#pragma once

// How each Target::Kind is stored on a device: its texel format, its samples, and how its render target
// is made. A Target is made so, and each program builds its pipelines against a 1 x 1 probe made so,
// since a pipeline is built for a target's formats and samples, not its size. Private to lain::render.

#include "lain/render/target.h"

#include <archimedes/acmDevice.h>
#include <archimedes/acmRenderTarget.h>
#include <archimedes/acmTexture.h>
#include <archimedes/acmTypes.h>

#include <algorithm>

namespace lain::render::detail
{
	// Light is float, so a picture read back is the light the shaders computed, unquantised; a
	// capture's intermediate image is stored so too. Distance is one float, the distance itself. Display
	// is what ImGui composes: sRGB-encoded values in UNORM, so the shaders write lain's curve themselves.
	inline acm::Format formatOf(Target::Kind kind)
	{
		switch (kind)
		{
			case Target::Kind::Distance:
				return acm::Format::R32_Sfloat;
			case Target::Kind::Display:
				return acm::Format::R8G8B8A8_Unorm;
			case Target::Kind::Light:
				break;
		}
		return acm::Format::R32G32B32A32_Sfloat;
	}

	// A display is multisampled where the device allows, up to 4; a measurement is one sample a pixel,
	// so a distance is never resolved from two surfaces'.
	inline acm::SampleCount samplesOf(const acm::Device& device, Target::Kind kind)
	{
		if (kind != Target::Kind::Display)
			return acm::SampleCount::One;
		return std::min(device.maxSampleCount(), acm::SampleCount::Four, [](acm::SampleCount a, acm::SampleCount b)
						{ return int(a) < int(b); });
	}

	// With depth, since surfaces are depth tested, and finished for a fragment shader to sample.
	inline acm::RenderTargetConfig configOf(const acm::Device& device, Target::Kind kind)
	{
		acm::RenderTargetConfig config;
		config.finish = acm::RenderTargetFinish::Sampled;
		config.depth = true;
		config.samples = samplesOf(device, kind);
		return config;
	}

	// A 1 x 1 target of `kind`, for a pipeline to be built against. It holds its texture.
	inline acm::RenderTarget probeOf(acm::Device& device, Target::Kind kind)
	{
		return device.createRenderTarget(device.createTexture(formatOf(kind), acm::Extent2D{1, 1}), configOf(device, kind));
	}
} // namespace lain::render::detail
