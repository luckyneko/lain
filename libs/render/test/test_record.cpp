// Integration: Renderer::record into targets of each kind, as a window's pre-pass records a pane's
// picture, with an overlay over the scene, then read back as the pane would show it. SKIPs where the
// machine has no device.

#include <lain/image/transfercurve.h>
#include <lain/render/renderer.h>
#include <lain/render/target.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace lain;
using namespace lain::render;

// The renderer under test, on each kind of device this machine offers (testing::device()).
#define REQUIRE_RENDERER(name)                \
	acm::Device* device = &testing::device(); \
	Renderer name(*device);                   \
	REQUIRE(name.problems().empty())

// A `kind` target the size of `view`'s picture.
static std::shared_ptr<const Target> targetFor(acm::Device& device, const Camera& view, Target::Kind kind = Target::Kind::Display)
{
	auto target = std::make_shared<const Target>(device, kind, view.image());
	REQUIRE(target->valid());
	return target;
}

// One command buffer recording each (target, camera, overlay) of `scene`, as one window frame would,
// then submitted.
struct Recording
{
	std::shared_ptr<const Target> target;
	const Camera* camera;
	Overlay overlay;
};
static void submit(acm::Device& device, Renderer& renderer, const Scene& scene, const std::vector<Recording>& recordings)
{
	std::vector<std::string> problems;
	const acm::Error error = device.submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			for (const Recording& r : recordings)
			{
				for (std::string& problem : renderer.record(cmd, r.target, scene, *r.camera, r.overlay))
					problems.push_back(std::move(problem));
			}
		});
	for (const std::string& problem : problems)
		UNSCOPED_INFO(problem);
	REQUIRE(problems.empty());
	REQUIRE_FALSE(error);
}

// `scene` seen by `view` with `overlay` over it, into a new display: recorded, submitted and read back.
static image::Image shown(acm::Device& device, Renderer& renderer, const Scene& scene, const Camera& view, const Overlay& overlay = {})
{
	const std::shared_ptr<const Target> target = targetFor(device, view);
	submit(device, renderer, scene, {{target, &view, overlay}});
	return target->read();
}

// A test's straight marks: each a stroke `width` pixels wide in its own colour.
struct Line
{
	math::Vec3d from;
	math::Vec3d to;
	image::ColorRGBf colour;
	float width = 1;
};
static Overlay overlayOf(const std::vector<Line>& lines)
{
	Overlay overlay;
	for (const Line& line : lines)
		overlay.strokes.push_back(Stroke{line.from, line.to, line.colour, line.width});
	return overlay;
}
static Overlay overlayOf(const Grid& grid)
{
	Overlay overlay;
	overlay.grids.push_back(grid);
	return overlay;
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
	REQUIRE_RENDERER(renderer);

	const Scene scene = wall({0.2f, 0.5f, 0.05f});
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const std::shared_ptr<const Target> display = targetFor(*device, view);
	submit(*device, renderer, scene, {{display, &view, {}}});
	CHECK(display->texture().valid());
	const image::Image picture = display->read();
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

TEST_CASE("a stroke in front of a surface is drawn, one behind it hidden, and one on it drawn", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	const Scene scene = wall();
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	// A horizontal line across the whole view at `depth`, along pixel row `row`.
	auto across = [&](double depth, int row, image::ColorRGBf colour)
	{
		const double y = (row - 31.5) * depth / 64;
		const double x = 32 * depth / 64;
		return Line{{-x, y, depth}, {x, y, depth}, colour};
	};
	const std::vector<Line> lines = {
		across(1.5, 24, {1.0f, 0.0f, 0.0f}),  // in front of the wall
		across(2.05, 32, {0.0f, 1.0f, 0.0f}), // 5 cm behind it
		across(2.0, 40, {0.0f, 0.0f, 1.0f}),  // on it
	};
	const image::Image picture = shown(*device, renderer, scene, view, overlayOf(lines));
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
	const std::array<int, 4> below = pixel(picture, 31, 41); // a stroke is as wide as asked: one pixel
	CHECK(near(below[2], grey));
}

TEST_CASE("a stroke lying on a surface seen obliquely keeps its coverage", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	// A floor `drop` metres below strokes 0.5 m below the camera, running away from it and across it.
	// Unlit, so it is one grey everywhere.
	auto floorAt = [&](double drop)
	{
		Scene scene;
		// 8 m across and from 1 m to 12 m ahead, so its edges are pixels away from the strokes in the
		// picture and the drop moves none of them through a pixel compared.
		math::Mat4d placement = math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.5 + drop, 6.5});
		placement = math::rotate(placement, 3.14159265358979323846 / 2, math::Vec3d{1.0, 0.0, 0.0});
		placement = math::scale(placement, math::Vec3d{4.0, 5.5, 1.0});
		scene.instances.push_back(Instance{testing::square(), placement, {Material{{0.5f, 0.5f, 0.5f}}}});
		scene.ambient = {1.0f, 1.0f, 1.0f};
		return scene;
	};
	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const std::vector<Line> lines = {
		{{0.3, 0.5, 1.2}, {0.3, 0.5, 6.8}, {1.0f, 0.0f, 0.0f}},	 // away from the camera
		{{-2.5, 0.5, 2.5}, {2.5, 0.5, 2.5}, {1.0f, 0.0f, 0.0f}}, // across
	};
	auto drawn = [&](double drop)
	{
		return shown(*device, renderer, floorAt(drop), view, overlayOf(lines));
	};
	// The floor under the strokes, and 5 cm below them, where it cannot hide any part of them.
	const image::Image on = drawn(0.0);
	const image::Image clear = drawn(0.05);
	REQUIRE(on.valid());
	REQUIRE(clear.valid());

	// What the device's own depth test cannot give a mark: its samples are tested each against the
	// surface at that sample, and a 1 px line's depth is the same across its width while an oblique
	// floor's is not, so the floor won up to half a pixel's coverage on Metal and three quarters on the
	// CPU device. A mark compares its own distance with the scene's instead, allowing for the scene's
	// slope across the pixel (overlay.glsl), so a stroke on the floor is the stroke with the floor out of
	// its way. Coverage is read from the green channel, which the red stroke lacks: blended in the
	// encoding, a pixel the stroke covers a fraction c of is (1 - c) of the floor's green. Compared over
	// the 3 x 3 pixels round each point along it.
	const camera::CameraModel model = testing::modelOf(view);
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

TEST_CASE("a stroke is as wide as asked, whatever the device draws a line as", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	// Five pixels wide along pixel row 32, over nothing: rows 30 to 34 lie within its half width, rows
	// 29 and 35 a pixel and a half out, past its fade.
	Scene scene;
	scene.background = {0.0f, 0.0f, 0.0f};
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double y = 0.5 * 2.0 / 64; // pixel row 32 at 2 m
	const image::Image picture = shown(*device, renderer, scene, view, overlayOf({{{-1.0, y, 2.0}, {1.0, y, 2.0}, {1.0f, 0.0f, 0.0f}, 5.0f}}));
	REQUIRE(picture.valid());
	for (int row = 26; row <= 38; ++row)
	{
		INFO("row " << row);
		CHECK(pixel(picture, 20, row)[0] == (row >= 30 && row <= 34 ? 255 : 0));
	}
}

TEST_CASE("a stroke reaching behind the camera is drawn from where it crosses the near plane", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	// From 1 m behind the camera to 3 m ahead, 0.2 m to the right, on the plane through the camera that
	// pixel row 32 sees. Ahead it runs from off the picture's right edge in to column 35.8, where it
	// ends, so column 35 is partly covered by its round end; behind the camera, through a pinhole, it
	// would come back in from the left.
	Scene scene;
	scene.background = {0.0f, 0.0f, 0.0f};
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double k = 0.5 / 64; // y / z on that plane
	const image::Image picture = shown(*device, renderer, scene, view, overlayOf({{{0.2, -k, -1.0}, {0.2, 3 * k, 3.0}, {1.0f, 0.0f, 0.0f}}}));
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
	REQUIRE_RENDERER(renderer);

	const Scene scene = wall();
	const Camera facing = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Camera small = testing::pinhole(32, 32, 32, 15.5, 15.5);
	const math::RigidTransformd away{math::Quatd{1.0, 0.0, 0.0, 0.0}, math::Vec3d{10.0, 0.0, 0.0}};
	const Camera aside(away, small.lens(), small.depth());
	const Camera asideFacing(away, facing.lens(), facing.depth());
	// Every one in one command buffer, as a window's two frames in flight would overlap, and as two
	// panes would draw in one frame: two of one size and camera, one of another size, one of another camera.
	const std::shared_ptr<const Target> first = targetFor(*device, facing);
	const std::shared_ptr<const Target> again = targetFor(*device, facing);
	const std::shared_ptr<const Target> smaller = targetFor(*device, aside);
	const std::shared_ptr<const Target> moved = targetFor(*device, asideFacing);
	submit(*device, renderer, scene, {{first, &facing, {}}, {again, &facing, {}}, {smaller, &aside, {}}, {moved, &asideFacing, {}}});

	const image::Image a = first->read();
	const image::Image b = again->read();
	const image::Image c = smaller->read();
	const image::Image d = moved->read();
	REQUIRE(a.width() == 64);
	REQUIRE(c.width() == 32);
	CHECK(near(pixel(a, 32, 32)[0], encoded(0.5f))); // the wall
	CHECK(pixel(b, 32, 32) == pixel(a, 32, 32));
	CHECK(near(pixel(c, 16, 16)[2], encoded(0.8f))); // the background: the wall is 10 m to the side
	CHECK(near(pixel(c, 16, 16)[0], encoded(0.05f)));
	CHECK(near(pixel(d, 32, 32)[0], encoded(0.05f)));
}

TEST_CASE("a target shows the scene it is given, not the one it last showed", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const std::shared_ptr<const Target> display = targetFor(*device, view);
	submit(*device, renderer, wall({1.0f, 0.0f, 0.0f}), {{display, &view, {}}});
	CHECK(pixel(display->read(), 32, 32)[0] == 255);
	submit(*device, renderer, wall({0.0f, 1.0f, 0.0f}), {{display, &view, {}}});
	const std::array<int, 4> now = pixel(display->read(), 32, 32);
	CHECK(now[0] == 0);
	CHECK(now[1] == 255);
}

TEST_CASE("a target holds what its kind says, read back as its kind says", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	const Scene scene = wall({0.2f, 0.5f, 0.05f});
	const Camera view = testing::pinhole(64, 48, 64, 31.5, 23.5);
	const std::shared_ptr<const Target> light = targetFor(*device, view, Target::Kind::Light);
	const std::shared_ptr<const Target> distances = targetFor(*device, view, Target::Kind::Distance);
	const std::shared_ptr<const Target> display = targetFor(*device, view, Target::Kind::Display);
	CHECK(light->size() == view.image());
	submit(*device, renderer, scene, {{light, &view, {}}, {distances, &view, {}}, {display, &view, {}}});

	const image::Image lit = light->read();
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

	const image::Image far = distances->read();
	REQUIRE(far.pixelFormat() == image::PixelFormat::Gray32F);
	const float* metres = reinterpret_cast<const float*>(far.data());
	CHECK(std::abs(metres[24 * 64 + 32] - 2.0f) < 2e-3f); // the wall 2 m ahead, the pixel just off its axis
	CHECK(metres[1 * 64 + 1] == kNoSurface);

	const image::Image encodedPicture = display->read();
	REQUIRE(encodedPicture.pixelFormat() == image::PixelFormat::RGBA8);
	CHECK(encodedPicture.colorSpace() == image::ColorSpace::sRGB);
	CHECK(near(pixel(encodedPicture, 32, 24)[1], encoded(0.5f)));
	CHECK(pixel(encodedPicture, 1, 1)[3] == 255); // opaque
}

TEST_CASE("a stroke into a target of light is its own colour, linear", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	Scene scene; // nothing but the background
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const double y = 0.5 * 2.0 / 64; // pixel row 32 at 2 m
	const std::shared_ptr<const Target> light = targetFor(*device, view, Target::Kind::Light);
	submit(*device, renderer, scene, {{light, &view, overlayOf({{{-1.0, y, 2.0}, {1.0, y, 2.0}, {0.25f, 0.5f, 0.75f}, 3.0f}})}});
	const image::ColorRGBAf on = testing::pixel(light->read(), 20, 32);
	CHECK(std::abs(on.r - 0.25f) < 1e-6f);
	CHECK(std::abs(on.g - 0.5f) < 1e-6f);
	CHECK(std::abs(on.b - 0.75f) < 1e-6f);
}

TEST_CASE("a target and a camera that cannot be recorded together are refused, saying why", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	const Scene scene = wall();
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const Camera blind(view.worldFromCamera(), view.lens(), DepthRange{0, 20});
	Scene broken = wall();
	broken.instances.push_back(Instance{nullptr, math::Mat4d{1.0}, {}}); // no mesh
	Grid unspaced;
	unspaced.spacing = 0;
	const Overlay hairless = overlayOf({{{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f}, 0.0f}});
	const Overlay mark = overlayOf({{{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f}, 1.0f}});
	const auto fisheyeModel = std::make_shared<const camera::CameraModel>(*camera::CameraModel::create(testing::strongCamera(5, 0.125)).model);
	const Camera fisheye(math::RigidTransformd{}, ModelLens(fisheyeModel));
	CaptureSettings exacting; // a tolerance no interpolation meets, so the model's ray table is refused
	exacting.interpolationTolerance = 1e-12;
	const Camera unbuildable(math::RigidTransformd{}, ModelLens(fisheyeModel, exacting));

	const std::shared_ptr<const Target> display = targetFor(*device, view);
	const std::shared_ptr<const Target> distances = targetFor(*device, view, Target::Kind::Distance);
	const std::shared_ptr<const Target> wrongSize = targetFor(*device, testing::pinhole(32, 64, 64, 15.5, 31.5));
	const std::shared_ptr<const Target> fisheyeDistances = targetFor(*device, fisheye, Target::Kind::Distance);
	const std::shared_ptr<const Target> fisheyeLight = targetFor(*device, fisheye, Target::Kind::Light);
	const auto empty = std::make_shared<const Target>(*device, Target::Kind::Light, camera::ImageGeometry{0, 0});
	CHECK_FALSE(empty->valid());
	CHECK(empty->problems().size() == 1);

	// Each records nothing.
	std::vector<std::vector<std::string>> problems;
	const acm::Error error = device->submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			problems.push_back(renderer.record(cmd, nullptr, scene, view));
			problems.push_back(renderer.record(cmd, empty, scene, view));
			problems.push_back(renderer.record(cmd, display, broken, view));
			problems.push_back(renderer.record(cmd, display, scene, blind));
			problems.push_back(renderer.record(cmd, display, scene, view, overlayOf(unspaced)));
			problems.push_back(renderer.record(cmd, display, scene, view, hairless));
			problems.push_back(renderer.record(cmd, wrongSize, scene, view));
			problems.push_back(renderer.record(cmd, distances, scene, view, mark));
			problems.push_back(renderer.record(cmd, fisheyeDistances, scene, fisheye));
			problems.push_back(renderer.record(cmd, fisheyeLight, scene, fisheye, mark));
			problems.push_back(renderer.record(cmd, fisheyeLight, scene, unbuildable));
		});
	REQUIRE_FALSE(error);
	REQUIRE(problems.size() == 11);
	for (const std::vector<std::string>& refused : problems)
	{
		for (const std::string& problem : refused)
			UNSCOPED_INFO(problem);
		CHECK(refused.size() == 1);
	}
	CHECK(problems[6][0].find("32 x 64") != std::string::npos);
	CHECK(problems[9][0].find("overlay") != std::string::npos);
	CHECK(problems[10][0].find("interpolate") != std::string::npos);
}

TEST_CASE("a target given a scene that changed only a material shows the new material", "[render][gpu]")
{
	REQUIRE_RENDERER(renderer);

	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);
	const std::shared_ptr<const Target> display = targetFor(*device, view);
	const Scene red = wall({1.0f, 0.0f, 0.0f});
	submit(*device, renderer, red, {{display, &view, {}}});
	CHECK(pixel(display->read(), 32, 32)[0] == 255);
	const std::size_t meshes = renderer.uploaded().meshes;

	// The same mesh, another material: the target's sets for the old one must not survive it.
	const Instance& wallOf = red.instances[0];
	Scene green;
	green.instances.push_back(Instance{wallOf.mesh, wallOf.worldFromMesh, {Material{{0.0f, 1.0f, 0.0f}}}});
	green.ambient = red.ambient;
	green.background = red.background;
	submit(*device, renderer, green, {{display, &view, {}}});
	CHECK(renderer.uploaded().meshes == meshes);
	const std::array<int, 4> now = pixel(display->read(), 32, 32);
	CHECK(now[0] == 0);
	CHECK(now[1] == 255);
}

// --- The grid (render::Grid) ------------------------------------------------------------------------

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
	placement = math::rotate(placement, 3.14159265358979323846 / 2, math::Vec3d{1.0, 0.0, 0.0});
	placement = math::scale(placement, math::Vec3d{4.0, 5.5, 1.0});
	scene.instances.push_back(Instance{testing::square(), placement, {Material{colour}}});
	return scene;
}

// A grid on the horizontal plane `height` metres below a camera at rest: its lines run across (X) and
// away (Z), `spacing` apart, in `colour`, with no major lines.
static Grid gridBelow(double height, double spacing, image::ColorRGBf colour)
{
	return Grid{math::Vec3d{0.0, height, 0.0}, math::Vec3d{1.0, 0.0, 0.0}, math::Vec3d{0.0, 0.0, 1.0}, math::Vec2d{20.0}, spacing, 0, colour, colour};
}

TEST_CASE("a grid line on a surface seen obliquely is drawn as it is with nothing under it", "[render][gpu]")
{
	// A floor lying on the grid's plane is the same distance from the eye as the grid at every pixel,
	// since both are where that pixel's centre ray meets the plane, so it hides none of it (overlay.glsl),
	// and over a floor the colour of the background, a line drawn on the floor and a line drawn with no
	// floor are one line.
	REQUIRE_RENDERER(renderer);

	const image::ColorRGBf grey{0.5f, 0.5f, 0.5f};
	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Grid grid = gridBelow(0.5, 0.5, {1.0f, 0.0f, 0.0f});
	auto drawn = [&](std::optional<double> floor)
	{
		return shown(*device, renderer, floorScene(floor, grey, grey), view, overlayOf(grid));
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
	REQUIRE_RENDERER(renderer);

	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Scene scene = floorScene(std::nullopt, {}, {0.0f, 0.0f, 0.0f});
	const image::Image picture = shown(*device, renderer, scene, view, overlayOf(gridBelow(0.5, 0.5, {1.0f, 0.0f, 0.0f})));
	REQUIRE(picture.valid());

	// A line is 1 px wide and fades over a pixel each side. Pixel centres lie at most half a pixel
	// apart across any line, so among the 3 x 3 pixels around a point of it, one is at least half
	// covered: red at least half of 255 over the black. Halfway between lines there is none.
	const camera::CameraModel model = testing::modelOf(view);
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
	REQUIRE_RENDERER(renderer);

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
		return shown(*device, renderer, scene, view, overlayOf(gridBelow(0.8, 0.5, {1.0f, 0.0f, 0.0f})));
	};
	const image::Image open = drawn(false);
	const image::Image walled = drawn(true);
	REQUIRE(open.valid());
	REQUIRE(walled.valid());

	const camera::CameraModel model = testing::modelOf(testing::pinhole(96, 96, 64, 47.5, 47.5));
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
	REQUIRE_RENDERER(renderer);

	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	const Grid grid = gridBelow(0.5, 0.5, {1.0f, 0.0f, 0.0f});
	const image::ColorRGBf green{0.0f, 0.5f, 0.0f};
	const camera::CameraModel model = testing::modelOf(view);
	auto drawnWithFloorAt = [&](double height)
	{
		return shown(*device, renderer, floorScene(height, green, {0.0f, 0.0f, 0.3f}), view, overlayOf(grid));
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

TEST_CASE("an overlay is drawn only where it is recorded, and a capture takes none", "[render][gpu]")
{
	// An overlay is not part of the scene: render() takes none, and draws nothing of what a display of
	// the same scene drew over it, and a capture refuses one. Here the overlay is a grid on the default
	// Grid's plane, Z = 0, with a camera 2 m above it looking down, so it lands on the floor.
	REQUIRE_RENDERER(renderer);

	Scene scene;
	scene.instances.push_back(Instance{testing::square(), math::scale(math::Mat4d{1.0}, math::Vec3d{3.0, 3.0, 1.0}), {Material{{0.2f, 0.6f, 0.3f}}}});
	scene.ambient = {1.0f, 1.0f, 1.0f};
	const Camera atRest = testing::pinhole(64, 64, 48, 31.5, 31.5);
	const Camera view(math::RigidTransformd{math::angleAxis(3.14159265358979323846, math::Vec3d{1.0, 0.0, 0.0}), math::Vec3d{0.0, 0.0, 2.0}},
					  atRest.lens(), atRest.depth());
	Grid grid; // the default: Z = 0, lines every 0.1 m
	grid.minorColour = grid.majorColour = {1.0f, 0.0f, 0.0f};

	const image::Image shownPicture = shown(*device, renderer, scene, view, overlayOf(grid));
	REQUIRE(shownPicture.valid());
	int red = 0;
	for (int y = 0; y < 64; ++y)
	{
		for (int x = 0; x < 64; ++x)
			red = std::max(red, pixel(shownPicture, x, y)[0]);
	}
	// The display shows it: a major line every metre, over a floor whose red alone is encoded(0.2),
	// 124. (A line straddling two pixels covers each by half, measured 189.)
	CHECK(red > 160);

	// The floor fills both pictures, so every pixel is its colour, and no line is anywhere.
	auto worstOffFloor = [&](const image::Image& picture)
	{
		double worst = 0;
		for (int y = 0; y < picture.height(); ++y)
		{
			for (int x = 0; x < picture.width(); ++x)
			{
				const image::ColorRGBAf p = testing::pixel(picture, x, y);
				worst = std::max({worst, std::abs(p.r - 0.2), std::abs(p.g - 0.6), std::abs(p.b - 0.3)});
			}
		}
		return worst;
	};
	const RenderResult rendered = renderer.render(scene, view);
	REQUIRE(rendered.problems.empty());
	CHECK(worstOffFloor(rendered.image) < 1e-3);

	const Camera captureCamera(view.worldFromCamera(), ModelLens(std::make_shared<const camera::CameraModel>(testing::modelOf(view))), view.depth());
	const RenderResult captured = renderer.render(scene, captureCamera);
	REQUIRE(captured.problems.empty());
	CHECK(worstOffFloor(captured.image) < 1e-3);

	std::vector<std::string> refused;
	const std::shared_ptr<const Target> light = targetFor(*device, captureCamera, Target::Kind::Light);
	const acm::Error error = device->submitSync([&](acm::CommandBuffer& cmd)
												{ refused = renderer.record(cmd, light, scene, captureCamera, overlayOf(grid)); });
	REQUIRE_FALSE(error);
	CHECK(refused.size() == 1);
}
