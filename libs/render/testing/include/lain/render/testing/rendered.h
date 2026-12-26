#pragma once

#include <lain/image/image.h>
#include <lain/render/renderer.h>
#include <lain/render/testing/gpu.h>

#include <archimedes/acmDevice.h>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>

// The device this run of a [gpu] case draws on (testing::device(), asked once at the top of the case), as
// the pointer `device`, and the renderer under test, `name`, on it.
#define DEVICE_AND_RENDERER(name)                             \
	acm::Device* device = &::lain::render::testing::device(); \
	::lain::render::Renderer name(*device)

namespace lain::render::testing
{
	// `scene` as `camera` sees it, drawn by `renderer` into a new target on `device` and read back, or the
	// case fails saying why. One sample a pixel unless asked: its centre's ray alone.
	inline image::Image rendered(acm::Device& device, Renderer& renderer, const Scene& scene, const Camera& camera, Target::Kind kind = Target::Kind::Light,
								 std::uint32_t samples = 1, const Draw& draw = {})
	{
		Target target(device, kind, samples);
		const Result result = renderer.render(target, scene, camera, draw);
		INFO(result.reason);
		REQUIRE(result.drawn());
		image::Image picture = target.read();
		REQUIRE(picture.valid());
		return picture;
	}
} // namespace lain::render::testing
