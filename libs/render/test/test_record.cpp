// Integration: renders recorded into a host's command buffer, as a window's pre-pass records a pane's
// picture, into targets of each kind and with marks over the scene, then read back as the pane would show
// them. SKIPs where the machine has no device.

#include <lain/camera/projection.h>
#include <lain/image/transfercurve.h>
#include <lain/render/renderer.h>
#include <lain/render/target.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/rendered.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace lain;
using namespace lain::render;

// The renderer under test, on each kind of device this machine offers (testing::device()).
#define DEVICE_AND_RENDERER(name)             \
	acm::Device* device = &testing::device(); \
	Renderer name(*device)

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

// `scene` seen by `view` with `draw` over it, into a new display: recorded, submitted and read back.
static image::Image shown(acm::Device& device, Renderer& renderer, const Scene& scene, const Camera& view, const Draw& draw = {})
{
	const Target target(device, Target::Kind::Display);
	submit(device, renderer, scene, {{target, view, draw}});
	return target.read();
}

// A test's lines: each `width` pixels wide in its own colour.
struct Line
{
	math::Vec3d from;
	math::Vec3d to;
	image::ColorRGBAf colour;
	float width = 1;
};
static Draw drawOf(const std::vector<Line>& lines)
{
	Draw draw;
	for (const Line& line : lines)
		draw.line(line.from, line.to, line.colour, line.width);
	return draw;
}

static std::array<int, 4> pixel(const image::Image& picture, int x, int y)
{
	const std::uint8_t* p = picture.data() + 4 * (std::size_t(y) * picture.width() + x);
	return {p[0], p[1], p[2], p[3]};
}

// Linear light as an 8-bit sRGB code, through lain's own curve.
static int encoded(float linear)
{
	return int(std::lround(image::transferCurve(image::ColorSpace::sRGB).fromLinear(linear) * 255));
}

static bool near(int actual, int expected)
{
	return std::abs(actual - expected) <= 1;
}

// A grey wall half a metre each side of the axis, 2 m away, in front of a blue background.
static Scene wall(image::ColorRGBf colour = {0.5f, 0.5f, 0.5f})
{
	Scene scene;
	scene.instances.push_back(Instance{testing::square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), math::Vec3d{0.5}), {Material{colour}}});
	scene.ambient = {1.0f, 1.0f, 1.0f};
	scene.background = {0.05f, 0.1f, 0.8f};
	return scene;
}

TEST_CASE("a display shows its scene through lain's sRGB curve", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = wall({0.2f, 0.5f, 0.05f});
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	submit(*device, renderer, scene, {{display, view}});
	CHECK(display.picture().texture().valid());
	const image::Image picture = display.read();
	REQUIRE(picture.valid());
	CHECK(picture.colorSpace() == image::ColorSpace::sRGB);

	const std::array<int, 4> centre = pixel(picture, 32, 32);
	CHECK(near(centre[0], encoded(0.2f)));
	CHECK(near(centre[1], encoded(0.5f)));
	CHECK(near(centre[2], encoded(0.05f)));
	CHECK(centre[3] == 255);
	const std::array<int, 4> corner = pixel(picture, 2, 2);
	CHECK(near(corner[0], encoded(0.05f)));
	CHECK(near(corner[1], encoded(0.1f)));
	CHECK(near(corner[2], encoded(0.8f)));
	CHECK(corner[3] == 255);
}

TEST_CASE("a line in front of a surface is drawn, one behind it hidden, and one on it drawn", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = wall();
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	// A horizontal line across the whole view at `depth`, along pixel row `row`.
	auto across = [&](double depth, int row, image::ColorRGBAf colour)
	{
		const double y = (row - 31.5) * depth / 64;
		const double x = 32 * depth / 64;
		return Line{{-x, y, depth}, {x, y, depth}, colour};
	};
	const std::vector<Line> lines = {
		across(1.5, 24, {1.0f, 0.0f, 0.0f, 1.0f}),	// in front of the wall
		across(2.05, 32, {0.0f, 1.0f, 0.0f, 1.0f}), // 5 cm behind it
		across(2.0, 40, {0.0f, 0.0f, 1.0f, 1.0f}),	// on it
	};
	const image::Image picture = shown(*device, renderer, scene, view, drawOf(lines));
	REQUIRE(picture.valid());

	const int grey = encoded(0.5f);
	// The wall covers pixels 16 to 47 each way.
	const std::array<int, 4> front = pixel(picture, 31, 24);
	CHECK(front[0] == 255);
	CHECK(front[1] == 0);
	const std::array<int, 4> hidden = pixel(picture, 31, 32);
	CHECK(near(hidden[0], grey));
	CHECK(near(hidden[1], grey));
	const std::array<int, 4> beside = pixel(picture, 6, 32); // past the wall's edge, nothing hides it
	CHECK(beside[1] == 255);
	CHECK(beside[0] == 0);
	const std::array<int, 4> on = pixel(picture, 31, 40);
	CHECK(on[2] == 255);
	CHECK(on[0] == 0);
	const std::array<int, 4> below = pixel(picture, 31, 41); // a line is as wide as asked: one pixel
	CHECK(near(below[2], grey));
}

TEST_CASE("a line lying on a surface seen obliquely keeps its coverage", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// A floor `drop` metres below lines 0.5 m below the camera, running away from it and across it.
	// Unlit, so it is one grey everywhere.
	auto floorAt = [&](double drop)
	{
		Scene scene;
		// 8 m across and from 1 m to 12 m ahead, so its edges are pixels away from the lines in the
		// picture and the drop moves none of them through a pixel compared.
		math::Mat4d placement = math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.5 + drop, 6.5});
		placement = math::rotate(placement, math::pi<double>() / 2, math::Vec3d{1.0, 0.0, 0.0});
		placement = math::scale(placement, math::Vec3d{4.0, 5.5, 1.0});
		scene.instances.push_back(Instance{testing::square(), placement, {Material{{0.5f, 0.5f, 0.5f}}}});
		scene.ambient = {1.0f, 1.0f, 1.0f};
		return scene;
	};
	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const std::vector<Line> lines = {
		{{0.3, 0.5, 1.2}, {0.3, 0.5, 6.8}, {1.0f, 0.0f, 0.0f, 1.0f}},  // away from the camera
		{{-2.5, 0.5, 2.5}, {2.5, 0.5, 2.5}, {1.0f, 0.0f, 0.0f, 1.0f}}, // across
	};
	auto drawn = [&](double drop)
	{
		return shown(*device, renderer, floorAt(drop), view, drawOf(lines));
	};
	// The floor under the lines, and 5 cm below them, where it cannot hide any part of them.
	const image::Image on = drawn(0.0);
	const image::Image clear = drawn(0.05);
	REQUIRE(on.valid());
	REQUIRE(clear.valid());

	// What the device's own depth test cannot give a mark: its samples are tested each against the
	// surface at that sample, and a 1 px line's depth is the same across its width while an oblique
	// floor's is not, so the floor won up to half a pixel's coverage on Metal and three quarters on the
	// CPU device. A mark compares its own distance with the scene's instead, allowing for the scene's
	// slope across the pixel (hidden.glsl), so a line on the floor is the line with the floor out of
	// its way. Coverage is read from the green channel, which the red line lacks: blended in the
	// encoding, a pixel the line covers a fraction c of is (1 - c) of the floor's green. Compared over
	// the 3 x 3 pixels round each point along it.
	const camera::CameraModel model = view.model;
	const double floorGreen = encoded(0.5f);
	auto coverage = [&](const image::Image& picture, int x, int y)
	{ return 1 - pixel(picture, x, y)[1] / floorGreen; };
	int points = 0;
	double worstKept = 1;
	for (const Line& line : lines)
	{
		for (int i = 5; i <= 95; ++i)
		{
			const math::Vec3d p = line.from + (line.to - line.from) * (i / 100.0);
			const camera::Projection<double> at = camera::project(model, p.x, p.y, p.z);
			REQUIRE(at.ok());
			double kept = 0, there = 0;
			for (int dy = -1; dy <= 1; ++dy)
			{
				for (int dx = -1; dx <= 1; ++dx)
				{
					const int x = int(std::lround(at.u)) + dx;
					const int y = int(std::lround(at.v)) + dy;
					if (x < 0 || y < 0 || x >= 128 || y >= 128)
						continue;
					kept += coverage(on, x, y);
					there += coverage(clear, x, y);
				}
			}
			if (there < 0.5)
				continue; // off the picture's edge
			++points;
			worstKept = std::min(worstKept, kept / there);
		}
	}
	INFO("points compared: " << points << "; least coverage kept: " << worstKept);
	CHECK(points > 100);
	CHECK(worstKept >= 0.99); // measured 1 on Metal and on the CPU device
}

TEST_CASE("a line is as wide as asked, whatever the device draws a line as", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// Five pixels wide along pixel row 32, over nothing: rows 30 to 34 lie within its half width, rows
	// 29 and 35 a pixel and a half out, past its fade.
	Scene scene;
	scene.background = {0.0f, 0.0f, 0.0f};
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double y = 0.5 * 2.0 / 64; // pixel row 32 at 2 m
	const image::Image picture = shown(*device, renderer, scene, view, drawOf({{{-1.0, y, 2.0}, {1.0, y, 2.0}, {1.0f, 0.0f, 0.0f, 1.0f}, 5.0f}}));
	REQUIRE(picture.valid());
	for (int row = 26; row <= 38; ++row)
	{
		INFO("row " << row);
		CHECK(pixel(picture, 20, row)[0] == (row >= 30 && row <= 34 ? 255 : 0));
	}
}

TEST_CASE("a line reaching behind the camera is drawn from where it crosses the near plane", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// From 1 m behind the camera to 3 m ahead, 0.2 m to the right, on the plane through the camera that
	// pixel row 32 sees. Ahead it runs from off the picture's right edge in to column 35.8, where it
	// ends, so column 35 is partly covered by its round end; behind the camera, through a pinhole, it
	// would come back in from the left.
	Scene scene;
	scene.background = {0.0f, 0.0f, 0.0f};
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double k = 0.5 / 64; // y / z on that plane
	const image::Image picture = shown(*device, renderer, scene, view, drawOf({{{0.2, -k, -1.0}, {0.2, 3 * k, 3.0}, {1.0f, 0.0f, 0.0f, 1.0f}}}));
	REQUIRE(picture.valid());
	for (int column = 0; column < 64; ++column)
	{
		INFO("column " << column);
		if (column >= 36)
			CHECK(pixel(picture, column, 32)[0] == 255);
		else if (column <= 34)
			CHECK(pixel(picture, column, 32)[0] == 0);
	}
	for (int column = 0; column < 64; ++column) // and nowhere else
	{
		for (const int row : {30, 34})
			CHECK(pixel(picture, column, row)[0] == 0);
	}
}

TEST_CASE("targets recorded in one command buffer each keep their own picture", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = wall();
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
	CHECK(near(pixel(a, 32, 32)[0], encoded(0.5f))); // the wall
	CHECK(pixel(b, 32, 32) == pixel(a, 32, 32));
	CHECK(near(pixel(c, 16, 16)[2], encoded(0.8f))); // the background: the wall is 10 m to the side
	CHECK(near(pixel(c, 16, 16)[0], encoded(0.05f)));
	CHECK(near(pixel(d, 32, 32)[0], encoded(0.05f)));
}

TEST_CASE("targets with marks recorded in one command buffer are each as drawn alone", "[render][gpu]")
{
	// They share the renderer's picture of how far the scene is, which hides their marks: each from a place
	// of its own, so another's distances would hide other marks, and of two sizes, so it is made again
	// while the command buffer still needs the last.
	DEVICE_AND_RENDERER(renderer);
	const Scene scene = wall();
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
		const image::Image alone = shown(*device, fresh, scene, cameras[i], draw);
		REQUIRE(together.byteSize() == alone.byteSize());
		CHECK(std::memcmp(together.data(), alone.data(), alone.byteSize()) == 0);
	}
}

TEST_CASE("a target shows the scene it is given, not the one it last showed", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	submit(*device, renderer, wall({1.0f, 0.0f, 0.0f}), {{display, view}});
	CHECK(pixel(display.read(), 32, 32)[0] == 255);
	submit(*device, renderer, wall({0.0f, 1.0f, 0.0f}), {{display, view}});
	const std::array<int, 4> now = pixel(display.read(), 32, 32);
	CHECK(now[0] == 0);
	CHECK(now[1] == 255);
}

TEST_CASE("a target holds what its kind says, read back as its kind says", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Scene scene = wall({0.2f, 0.5f, 0.05f});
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
	const float* metres = reinterpret_cast<const float*>(far.data());
	CHECK(std::abs(metres[24 * 64 + 32] - 2.0f) < 2e-3f); // the wall 2 m ahead, the pixel just off its axis
	CHECK(metres[1 * 64 + 1] == kNoSurface);

	const image::Image encodedPicture = display.read();
	REQUIRE(encodedPicture.pixelFormat() == image::PixelFormat::RGBA8);
	CHECK(encodedPicture.colorSpace() == image::ColorSpace::sRGB);
	CHECK(near(pixel(encodedPicture, 32, 24)[1], encoded(0.5f)));
	CHECK(pixel(encodedPicture, 1, 1)[3] == 255); // opaque
}

TEST_CASE("a line into a target of light is its own colour, linear", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	Scene scene; // nothing but the background
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double y = 0.5 * 2.0 / 64; // pixel row 32 at 2 m
	const Target light(*device, Target::Kind::Light, 1);
	submit(*device, renderer, scene, {{light, view, drawOf({{{-1.0, y, 2.0}, {1.0, y, 2.0}, {0.25f, 0.5f, 0.75f, 1.0f}, 3.0f}})}});
	const image::ColorRGBAf on = testing::pixel(light.read(), 20, 32);
	CHECK(std::abs(on.r - 0.25f) < 1e-6f);
	CHECK(std::abs(on.g - 0.5f) < 1e-6f);
	CHECK(std::abs(on.b - 0.75f) < 1e-6f);
}

TEST_CASE("a target changes its picture only when it is drawn into, and with its camera's size", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	const Target copy = display; // one picture, whoever holds it
	CHECK_FALSE(display.picture().valid());
	submit(*device, renderer, wall({1.0f, 0.0f, 0.0f}), {{display, view}});
	CHECK(copy.picture().backend() == display.picture().backend());
	CHECK(pixel(copy.read(), 32, 32)[0] == 255);

	// Each refused, recording nothing, whichever part of it is at fault.
	Camera blind = view;
	blind.nearPlane = 0;
	Camera wide = testing::pinhole(80, 64, 64, 39.5, 31.5);
	Scene broken = wall();
	broken.instances.push_back(Instance{});
	const Draw hairless = drawOf({{{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f, 1.0f}, 0.0f}});
	const Draw mark = drawOf({{{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f, 1.0f}}});
	const Camera distorted{*camera::CameraModel::create(testing::strongCamera(5, 0.125)).model};
	Target into = display;
	std::vector<Result> results;
	const acm::Error error = device->submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			results.push_back(renderer.render(cmd, into, broken, wide));
			results.push_back(renderer.render(cmd, into, wall(), blind));
			results.push_back(renderer.render(cmd, into, wall(), wide, hairless));
			results.push_back(renderer.render(cmd, into, wall(), distorted, mark));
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
	CHECK(pixel(display.read(), 32, 32)[0] == 255);

	// Drawn into, it takes its camera's size, for every copy.
	submit(*device, renderer, wall({0.0f, 1.0f, 0.0f}), {{display, wide}});
	CHECK(copy.picture().extent().width == 80);
	CHECK(pixel(copy.read(), 40, 32)[1] == 255);

	// A host may size it first; the picture made is the one drawn into.
	Target sized(*device, Target::Kind::Display);
	REQUIRE_FALSE(sized.resize({80, 64}));
	CHECK_FALSE(sized.read().valid()); // made, and nothing drawn into it yet
	const auto* made = sized.picture().backend();
	submit(*device, renderer, wall(), {{sized, wide}});
	CHECK(sized.picture().backend() == made);
	CHECK(sized.resize({0, 0})); // the device refuses it, and it keeps what it had
	CHECK(sized.picture().backend() == made);

	// Moved from, it is still the target it was.
	Target from = sized;
	const Target to = std::move(from);
	CHECK(from.kind() == Target::Kind::Display); // NOLINT: asked on purpose
	CHECK(from.read().valid());
}

TEST_CASE("marks are drawn in the order they were added, whatever their shapes", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// Behind the wall at 2 m, on top or not; and red, green and blue over one another in front of it.
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const image::ColorRGBAf red{1.0f, 0.0f, 0.0f, 1.0f}, green{0.0f, 1.0f, 0.0f, 1.0f}, blue{0.0f, 0.0f, 1.0f, 1.0f};
	const auto triangle = [](Draw& draw, double depth, const image::ColorRGBAf& colour, Draw::Depth hidden)
	{ draw.triangle({-0.4, -0.4, depth}, {0.4, -0.4, depth}, {0.0, 0.4, depth}, colour, hidden); };
	const double y = 0.5 * 1.5 / 64; // pixel row 32 at 1.5 m

	Draw lineLast;
	triangle(lineLast, 1.0, red, Draw::Depth::InScene);
	triangle(lineLast, 1.5, green, Draw::Depth::InScene); // farther, but later
	lineLast.line({-0.5, y, 1.5}, {0.5, y, 1.5}, blue, 3);
	const image::Image over = shown(*device, renderer, wall(), view, lineLast);
	CHECK(pixel(over, 32, 28) == std::array<int, 4>{0, 255, 0, 255});
	CHECK(pixel(over, 32, 32) == std::array<int, 4>{0, 0, 255, 255});

	Draw lineFirst;
	lineFirst.line({-0.5, y, 1.5}, {0.5, y, 1.5}, blue, 3);
	triangle(lineFirst, 1.5, green, Draw::Depth::InScene);
	CHECK(pixel(shown(*device, renderer, wall(), view, lineFirst), 32, 32) == std::array<int, 4>{0, 255, 0, 255});

	// Behind the wall: hidden in the scene, shown on top. Half opaque, half of each.
	Draw behind;
	triangle(behind, 3.0, red, Draw::Depth::InScene);
	CHECK(near(pixel(shown(*device, renderer, wall(), view, behind), 32, 32)[1], encoded(0.5f)));
	behind.clear();
	triangle(behind, 3.0, {1.0f, 0.0f, 0.0f, 0.5f}, Draw::Depth::OnTop);
	const std::array<int, 4> through = pixel(shown(*device, renderer, wall(), view, behind), 32, 32);
	CHECK(near(through[0], (255 + encoded(0.5f)) / 2));
	CHECK(near(through[1], encoded(0.5f) / 2));
}

TEST_CASE("a target given a scene that changed only a material shows the new material", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Target display(*device, Target::Kind::Display);
	Scene scene = wall({1.0f, 0.0f, 0.0f});
	submit(*device, renderer, scene, {{display, view}});
	CHECK(pixel(display.read(), 32, 32)[0] == 255);
	scene.instances[0].materials[0].diffuse = {0.0f, 1.0f, 0.0f};
	submit(*device, renderer, scene, {{display, view}});
	const std::array<int, 4> now = pixel(display.read(), 32, 32);
	CHECK(now[0] == 0);
	CHECK(now[1] == 255);
}

// --- Grids (Draw::grid) -------------------------------------------------------------------------

// A floor 8 m across and from 1 m to 12 m ahead, `height` metres below a camera at rest (the camera
// frame's +Y is down), lit by ambient light alone so it is `colour` everywhere; or no floor when
// `height` is empty. Over a background of `background`.
static Scene floorScene(std::optional<double> height, image::ColorRGBf colour, image::ColorRGBf background)
{
	Scene scene;
	scene.ambient = {1.0f, 1.0f, 1.0f};
	scene.background = background;
	if (!height)
		return scene;
	math::Mat4d placement = math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, *height, 6.5});
	placement = math::rotate(placement, math::pi<double>() / 2, math::Vec3d{1.0, 0.0, 0.0});
	placement = math::scale(placement, math::Vec3d{4.0, 5.5, 1.0});
	scene.instances.push_back(Instance{testing::square(), placement, {Material{colour}}});
	return scene;
}

// A grid on the horizontal plane `height` metres below a camera at rest: its lines run across (X) and
// away (Z), `spacing` apart, in red.
static Draw gridBelow(double height, double spacing)
{
	Draw draw;
	const math::RigidTransformd lying{math::angleAxis(math::pi<double>() / 2, math::Vec3d{1.0, 0.0, 0.0}), {0.0, height, 0.0}};
	draw.grid(lying, math::Vec2d{20.0}, spacing, {1.0f, 0.0f, 0.0f, 1.0f});
	return draw;
}

TEST_CASE("a grid line on a surface seen obliquely is drawn as it is with nothing under it", "[render][gpu]")
{
	// A floor lying on the grid's plane is the same distance from the eye as the grid at every pixel,
	// since both are where that pixel's centre ray meets the plane, so it hides none of it (hidden.glsl),
	// and over a floor the colour of the background, a line drawn on the floor and a line drawn with no
	// floor are one line.
	DEVICE_AND_RENDERER(renderer);

	const image::ColorRGBf grey{0.5f, 0.5f, 0.5f};
	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Draw grid = gridBelow(0.5, 0.5);
	auto drawn = [&](std::optional<double> floor)
	{
		return shown(*device, renderer, floorScene(floor, grey, grey), view, grid);
	};
	const image::Image on = drawn(0.5);				// the floor on the grid's plane
	const image::Image clear = drawn(std::nullopt); // no floor: the grid alone
	REQUIRE(on.valid());
	REQUIRE(clear.valid());

	// Coverage from the green channel, which the red line lacks: blended in the encoding, a pixel the
	// line covers a fraction c of is (1 - c) of the grey's green.
	const double greyGreen = encoded(0.5f);
	auto coverage = [&](const image::Image& picture, int x, int y)
	{ return 1 - pixel(picture, x, y)[1] / greyGreen; };
	int lined = 0;
	double worst = 0;
	for (int y = 0; y < 128; ++y)
	{
		for (int x = 0; x < 128; ++x)
		{
			const double without = coverage(clear, x, y);
			lined += without > 0.5 ? 1 : 0;
			worst = std::max(worst, std::abs(coverage(on, x, y) - without));
		}
	}
	INFO("pixels a line covers more than half of: " << lined << "; worst difference in coverage: " << worst);
	CHECK(lined > 500);	  // the grid is there to compare: measured 620 on Metal, 684 on the CPU device
	CHECK(worst <= 0.01); // measured 0 on both: one drawing of the grid, over the floor or over nothing
}

// The red code of the pixel lain's projection puts `point` in, and the most red among the 3 x 3 pixels
// around it.
static int redAt(const image::Image& picture, const camera::CameraModel& model, const math::Vec3d& point)
{
	const camera::Projection<double> p = camera::project(model, point.x, point.y, point.z);
	REQUIRE(p.ok());
	return pixel(picture, int(std::lround(p.u)), int(std::lround(p.v)))[0];
}
static int redNear(const image::Image& picture, const camera::CameraModel& model, const math::Vec3d& point)
{
	const camera::Projection<double> p = camera::project(model, point.x, point.y, point.z);
	REQUIRE(p.ok());
	int most = 0;
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int x = int(std::lround(p.u)) + dx;
			const int y = int(std::lround(p.v)) + dy;
			if (x >= 0 && y >= 0 && x < picture.width() && y < picture.height())
				most = std::max(most, pixel(picture, x, y)[0]);
		}
	}
	return most;
}

TEST_CASE("a grid's lines fall where lain's projection puts the plane's lines", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Scene scene = floorScene(std::nullopt, {}, {0.0f, 0.0f, 0.0f});
	const image::Image picture = shown(*device, renderer, scene, view, gridBelow(0.5, 0.5));
	REQUIRE(picture.valid());

	// A line is 1 px wide and fades over a pixel each side. Pixel centres lie at most half a pixel
	// apart across any line, so among the 3 x 3 pixels around a point of it, one is at least half
	// covered: red at least half of 255 over the black. Halfway between lines there is none.
	const camera::CameraModel model = view.model;
	int checked = 0;
	for (int tenths = 12; tenths <= 40; ++tenths) // along the line x = 0.5, running away
	{
		const double z = tenths / 10.0;
		INFO("x = 0.5, z = " << z);
		CHECK(redNear(picture, model, {0.5, 0.5, z}) >= 128);
		++checked;
	}
	for (int tenths = -10; tenths <= 10; ++tenths) // along the line z = 1.5, running across
	{
		const double x = tenths / 10.0;
		INFO("x = " << x << ", z = 1.5");
		CHECK(redNear(picture, model, {x, 0.5, 1.5}) >= 128);
		++checked;
	}
	for (const double x : {-0.75, -0.25, 0.25, 0.75}) // halfway between lines both ways
	{
		for (const double z : {1.25, 1.75})
		{
			INFO("between lines at x = " << x << ", z = " << z);
			CHECK(redAt(picture, model, {x, 0.5, z}) <= 2);
			++checked;
		}
	}
	CHECK(checked == 29 + 21 + 8);
}

TEST_CASE("a wall standing on the grid hides the grid behind it, and not the grid in front of it", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// A green wall 2 m ahead, its foot on the grid's plane 0.8 m below the camera, so the grid behind it
	// falls on its pixels and the grid in front of it below them. The points are where the grid's lines
	// are well apart on screen, which the same view without the wall shows: further down the plane the
	// lines fade out (grid.frag), and there would be nothing for the wall to hide.
	auto drawn = [&](bool withWall)
	{
		Scene scene;
		scene.ambient = {1.0f, 1.0f, 1.0f};
		scene.background = {0.0f, 0.0f, 0.3f};
		if (withWall)
		{
			math::Mat4d placement = math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.15, 2.0});
			placement = math::scale(placement, math::Vec3d{1.0, 0.65, 1.0}); // x from -1 to 1, y from -0.5 to 0.8
			scene.instances.push_back(Instance{testing::square(), placement, {Material{{0.0f, 0.5f, 0.0f}}}});
		}
		const Camera view = testing::pinhole(96, 96, 64, 47.5, 47.5);
		return shown(*device, renderer, scene, view, gridBelow(0.8, 0.5));
	};
	const image::Image open = drawn(false);
	const image::Image walled = drawn(true);
	REQUIRE(open.valid());
	REQUIRE(walled.valid());

	const camera::CameraModel model = testing::pinhole(96, 96, 64, 47.5, 47.5).model;
	for (const double z : {2.25, 2.5, 2.75}) // behind the wall, on the line x = 0.5
	{
		INFO("behind, z = " << z);
		CHECK(redNear(open, model, {0.5, 0.8, z}) >= 128); // there to be hidden
		const camera::Projection<double> p = camera::project(model, 0.5, 0.8, z);
		REQUIRE(p.ok());
		for (int dy = -1; dy <= 1; ++dy)
		{
			for (int dx = -1; dx <= 1; ++dx) // the wall's green, and no red, all round the point
			{
				const std::array<int, 4> behind = pixel(walled, int(std::lround(p.u)) + dx, int(std::lround(p.v)) + dy);
				CHECK(behind[0] <= 1);
				CHECK(near(behind[1], encoded(0.5f)));
			}
		}
	}
	for (const double z : {1.5, 1.75}) // in front of it: below its foot, red
	{
		INFO("in front, z = " << z);
		CHECK(redNear(walled, model, {0.5, 0.8, z}) >= 128);
	}
}

TEST_CASE("a grid draws its lines over a surface behind its plane, and nothing over one in front", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Draw grid = gridBelow(0.5, 0.5);
	const image::ColorRGBf green{0.0f, 0.5f, 0.0f};
	const camera::CameraModel model = view.model;
	auto drawnWithFloorAt = [&](double height)
	{
		return shown(*device, renderer, floorScene(height, green, {0.0f, 0.0f, 0.3f}), view, grid);
	};
	// 5 cm below the plane, seen through it: the lines are drawn over the floor, and the floor shows
	// between them, since the grid is transparent there.
	const image::Image below = drawnWithFloorAt(0.55);
	REQUIRE(below.valid());
	for (const double z : {2.0, 3.0})
	{
		INFO("on the line x = 0.5 at z = " << z);
		CHECK(redNear(below, model, {0.5, 0.5, z}) >= 128);
	}
	for (const double x : {-0.25, 0.25})
	{
		INFO("between lines at x = " << x);
		const camera::Projection<double> p = camera::project(model, x, 0.5, 1.75);
		REQUIRE(p.ok());
		const std::array<int, 4> floor = pixel(below, int(std::lround(p.u)), int(std::lround(p.v)));
		CHECK(floor[0] <= 1);
		CHECK(floor[1] >= encoded(0.5f) - 8); // the floor, a few codes off where a line's fade reaches
	}

	// 5 cm above the plane, in front of it: nowhere the floor covers does any of the grid show. (Its
	// near edge is 1 m ahead, and the grid shows below that, where nothing is in front of it.)
	const image::Image above = drawnWithFloorAt(0.45);
	REQUIRE(above.valid());
	for (double z = 1.5; z <= 6.0; z += 0.25)
	{
		INFO("on the line x = 0.5 at z = " << z);
		CHECK(redNear(above, model, {0.5, 0.5, z}) <= 1);
	}
}

TEST_CASE("marks go over light of many samples a pixel, and never into distances", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// The wall through a ray table, 16 rays a pixel, with a line in front of it and one behind.
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double y = 0.5 / 64; // over the depth, pixel row 32
	Draw draw;
	draw.line({-1.0, 1.5 * y, 1.5}, {1.0, 1.5 * y, 1.5}, {1.0f, 0.0f, 0.0f, 1.0f});
	draw.line({-1.0, 3 * (y + 8.0 / 64), 3.0}, {1.0, 3 * (y + 8.0 / 64), 3.0}, {0.0f, 1.0f, 0.0f, 1.0f});
	const image::Image light = testing::rendered(*device, renderer, wall(), view, Target::Kind::Light, 4, draw);
	CHECK(std::abs(testing::pixel(light, 32, 32).r - 1.0f) < 1e-5f);
	CHECK(std::abs(testing::pixel(light, 32, 32).g) < 1e-5f);
	CHECK(std::abs(testing::pixel(light, 32, 40).g - 0.5f) < 1e-5f); // the wall hides the second
	CHECK(testing::pixel(light, 13, 40).g > 0.9f);					 // but not beside it

	const image::Image marked = testing::rendered(*device, renderer, wall(), view, Target::Kind::Distance, 1, draw);
	const image::Image plain = testing::rendered(*device, renderer, wall(), view, Target::Kind::Distance);
	CHECK(std::memcmp(marked.data(), plain.data(), plain.byteSize()) == 0);
}
