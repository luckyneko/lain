// Integration: renders recorded into a host's command buffer, as a window's pre-pass records a pane's
// picture, into targets of each kind, then read back as the pane would show
// them. SKIPs where the machine has no device.

#include <lain/image/imageview.h>
#include <lain/render/renderer.h>
#include <lain/render/target.h>
#include <lain/render/testing/rendered.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

using namespace lain;
using namespace lain::render;

// One command buffer recording each (target, camera, marks) of `scene`, as one window frame would,
// then submitted.
struct Recording
{
	Target target; // a handle: the picture is the caller's too
	Camera camera;
	Draw draw = {};
};
static void submit(acm::Device& device, Renderer& renderer, const Scene& scene, std::vector<Recording> recordings)
{
	const acm::Error error = device.submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			for (Recording& r : recordings)
			{
				const Result result = renderer.render(cmd, r.target, scene, r.camera, r.draw);
				INFO(result.reason);
				REQUIRE(result.drawn());
			}
		});
	REQUIRE_FALSE(error);
}

TEST_CASE("a display shows its scene through lain's sRGB curve", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = testing::wall({0.2f, 0.5f, 0.05f});
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	submit(*device, renderer, scene, {{display, view}});
	CHECK(display.picture().texture().valid());
	const image::Image picture = display.read();
	REQUIRE(picture.valid());
	CHECK(picture.colorSpace() == image::ColorSpace::sRGB);

	const std::array<int, 4> centre = testing::codes(picture, 32, 32);
	CHECK(testing::sameCode(centre[0], testing::encoded(0.2f)));
	CHECK(testing::sameCode(centre[1], testing::encoded(0.5f)));
	CHECK(testing::sameCode(centre[2], testing::encoded(0.05f)));
	CHECK(centre[3] == 255);
	const std::array<int, 4> corner = testing::codes(picture, 2, 2);
	CHECK(testing::sameCode(corner[0], testing::encoded(0.05f)));
	CHECK(testing::sameCode(corner[1], testing::encoded(0.1f)));
	CHECK(testing::sameCode(corner[2], testing::encoded(0.8f)));
	CHECK(corner[3] == 255);
}

TEST_CASE("targets recorded in one command buffer each keep their own picture", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = testing::wall();
	const Camera facing = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Camera small = testing::pinhole(32, 32, 32, 15.5, 15.5);
	const math::RigidTransformd away{math::Quatd{1.0, 0.0, 0.0, 0.0}, math::Vec3d{10.0, 0.0, 0.0}};
	Camera aside = small;
	aside.worldFromCamera = away;
	Camera asideFacing = facing;
	asideFacing.worldFromCamera = away;
	// Every one in one command buffer, as a window's two frames in flight would overlap, and as two
	// panes would draw in one frame: two of one size and camera, one of another size, one of another camera.
	const Target first(*device, Target::Kind::Display);
	const Target again(*device, Target::Kind::Display);
	const Target smaller(*device, Target::Kind::Display);
	const Target moved(*device, Target::Kind::Display);
	submit(*device, renderer, scene, {{first, facing}, {again, facing}, {smaller, aside}, {moved, asideFacing}});

	const image::Image a = first.read();
	const image::Image b = again.read();
	const image::Image c = smaller.read();
	const image::Image d = moved.read();
	REQUIRE(a.width() == 64);
	REQUIRE(c.width() == 32);
	CHECK(testing::sameCode(testing::codes(a, 32, 32)[0], testing::encoded(0.5f))); // the wall
	CHECK(testing::codes(b, 32, 32) == testing::codes(a, 32, 32));
	CHECK(testing::sameCode(testing::codes(c, 16, 16)[2], testing::encoded(0.8f))); // the background: the wall is 10 m to the side
	CHECK(testing::sameCode(testing::codes(c, 16, 16)[0], testing::encoded(0.05f)));
	CHECK(testing::sameCode(testing::codes(d, 32, 32)[0], testing::encoded(0.05f)));
}

TEST_CASE("targets with marks recorded in one command buffer are each as drawn alone", "[render][gpu]")
{
	// They share the renderer's picture of how far the scene is, which hides their marks: each from a place
	// of its own, so another's distances would hide other marks, and of two sizes, so it is made again
	// while the command buffer still needs the last.
	DEVICE_AND_RENDERER(renderer);
	const Scene scene = testing::wall();
	Draw draw;
	for (int i = -8; i <= 8; ++i) // through the wall, from in front of it to behind it
		draw.line({0.1 * i, -0.6, 1.5}, {0.1 * i, 0.6, 2.5}, {1.0f, 0.0f, 0.0f, 1.0f}, 2.0f);
	const Camera facing = testing::pinhole(64, 64, 64, 31.5, 31.5);
	Camera beside = facing;
	beside.worldFromCamera = math::RigidTransformd{math::Quatd{1.0, 0.0, 0.0, 0.0}, math::Vec3d{0.3, 0.2, -0.5}};
	const Camera small = testing::pinhole(32, 48, 40, 15.5, 23.5);
	const std::vector<Camera> cameras{facing, beside, small, facing};
	std::vector<Recording> recordings;
	for (const Camera& camera : cameras)
		recordings.push_back({Target(*device, Target::Kind::Display), camera, draw});
	submit(*device, renderer, scene, recordings);
	for (std::size_t i = 0; i < cameras.size(); ++i)
	{
		INFO("target " << i);
		const image::Image together = recordings[i].target.read();
		Renderer fresh(*device); // which shares nothing with the others
		const image::Image alone = testing::rendered(*device, fresh, scene, cameras[i], Target::Kind::Display, 1, draw);
		REQUIRE(together.byteSize() == alone.byteSize());
		CHECK(std::memcmp(together.data(), alone.data(), alone.byteSize()) == 0);
	}
}

TEST_CASE("a target shows the scene it is given, not the one it last showed", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	submit(*device, renderer, testing::wall({1.0f, 0.0f, 0.0f}), {{display, view}});
	CHECK(testing::codes(display.read(), 32, 32)[0] == 255);
	submit(*device, renderer, testing::wall({0.0f, 1.0f, 0.0f}), {{display, view}});
	const std::array<int, 4> now = testing::codes(display.read(), 32, 32);
	CHECK(now[0] == 0);
	CHECK(now[1] == 255);
}

TEST_CASE("a target holds what its kind says, read back as its kind says", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = testing::wall({0.2f, 0.5f, 0.05f});
	const Camera view = testing::pinhole(64, 48, 64, 31.5, 23.5);
	const Target light(*device, Target::Kind::Light, 1);
	const Target distances(*device, Target::Kind::Distance, 1);
	const Target display(*device, Target::Kind::Display, 1);
	submit(*device, renderer, scene, {{light, view}, {distances, view}, {display, view}});

	const image::Image lit = light.read();
	REQUIRE(lit.pixelFormat() == image::PixelFormat::RGBA32F);
	CHECK(lit.colorSpace() == image::ColorSpace::Linear);
	CHECK(lit.alphaMode() == image::AlphaMode::Straight);
	const image::ColorRGBAf centre = testing::pixel(lit, 32, 24);
	CHECK(std::abs(centre.r - 0.2f) < 1e-5f);
	CHECK(std::abs(centre.g - 0.5f) < 1e-5f);
	CHECK(centre.a == 1.0f); // covered
	const image::ColorRGBAf corner = testing::pixel(lit, 1, 1);
	CHECK(std::abs(corner.b - 0.8f) < 1e-6f); // the background, linear
	CHECK(corner.a == 0.0f);				  // and nothing drawn there

	const image::Image far = distances.read();
	REQUIRE(far.pixelFormat() == image::PixelFormat::Gray32F);
	const auto metres = far.as<image::ColorGrayf>();
	CHECK(std::abs(metres(32, 24).x - 2.0f) < 2e-3f); // the wall 2 m ahead, the pixel just off its axis
	CHECK(metres(1, 1).x == kNoSurface);

	const image::Image encodedPicture = display.read();
	REQUIRE(encodedPicture.pixelFormat() == image::PixelFormat::RGBA8);
	CHECK(encodedPicture.colorSpace() == image::ColorSpace::sRGB);
	CHECK(testing::sameCode(testing::codes(encodedPicture, 32, 24)[1], testing::encoded(0.5f)));
	CHECK(testing::codes(encodedPicture, 1, 1)[3] == 255); // opaque
}

TEST_CASE("a target changes its picture only when it is drawn into, and with its camera's size", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	const Target copy = display; // one picture, whoever holds it
	CHECK_FALSE(display.picture().valid());
	submit(*device, renderer, testing::wall({1.0f, 0.0f, 0.0f}), {{display, view}});
	CHECK(copy.picture().backend() == display.picture().backend());
	CHECK(testing::codes(copy.read(), 32, 32)[0] == 255);

	// Each refused, recording nothing, whichever part of it is at fault.
	Camera blind = view;
	blind.nearPlane = 0;
	Camera wide = testing::pinhole(80, 64, 64, 39.5, 31.5);
	Scene broken = testing::wall();
	broken.instances.push_back(Instance{});
	Draw hairless, mark;
	hairless.line({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f, 1.0f}, 0.0f);
	mark.line({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f, 1.0f});
	const Camera distorted{testing::modelOf(testing::strongCamera(5, 0.125))};
	Target into = display;
	std::vector<Result> results;
	const acm::Error error = device->submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			results.push_back(renderer.render(cmd, into, broken, wide));
			results.push_back(renderer.render(cmd, into, testing::wall(), blind));
			results.push_back(renderer.render(cmd, into, testing::wall(), wide, hairless));
			results.push_back(renderer.render(cmd, into, testing::wall(), distorted, mark));
		});
	REQUIRE_FALSE(error);
	const std::array<const char*, 4> said = {"mesh", "near", "width", "distorted"};
	for (std::size_t i = 0; i < results.size(); ++i)
	{
		INFO(results[i].reason);
		CHECK(results[i].status == Result::Status::Refused);
		CHECK(results[i].reason.find(said[i]) != std::string::npos);
	}
	CHECK(display.picture().extent().width == 64);
	CHECK(testing::codes(display.read(), 32, 32)[0] == 255);

	// Drawn into, it takes its camera's size, for every copy.
	submit(*device, renderer, testing::wall({0.0f, 1.0f, 0.0f}), {{display, wide}});
	CHECK(copy.picture().extent().width == 80);
	CHECK(testing::codes(copy.read(), 40, 32)[1] == 255);

	// A host may size it first; the picture made is the one drawn into.
	Target sized(*device, Target::Kind::Display);
	REQUIRE_FALSE(sized.resize({80, 64}));
	CHECK_FALSE(sized.read().valid()); // made, and nothing drawn into it yet
	const auto* made = sized.picture().backend();
	submit(*device, renderer, testing::wall(), {{sized, wide}});
	CHECK(sized.picture().backend() == made);
	CHECK(sized.resize({0, 0})); // the device refuses it, and it keeps what it had
	CHECK(sized.picture().backend() == made);

	// Moved from, it is still the target it was.
	Target from = sized;
	const Target to = std::move(from);
	CHECK(from.kind() == Target::Kind::Display); // NOLINT: asked on purpose
	CHECK(from.read().valid());
}
