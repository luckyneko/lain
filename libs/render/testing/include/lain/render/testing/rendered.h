#pragma once

#include <lain/image/image.h>
#include <lain/render/renderer.h>

#include <archimedes/acmDevice.h>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>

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
