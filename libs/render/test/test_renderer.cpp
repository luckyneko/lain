// Integration: scenes drawn on a real device and read back, each judged against what lain's own
// geometry and the shading model say the picture must be. SKIPs where the machine has no device.

#include "assets.h"

#include <lain/camera/projection.h>
#include <lain/image/convert.h>
#include <lain/image/pixelformat.h>
#include <lain/render/renderer.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/rendered.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace lain;
using namespace lain::render;

// The four corners of testing::square(), in its mesh's frame.
static std::array<math::Vec3d, 4> squareCorners()
{
	return {math::Vec3d{-1.0, -1.0, 0.0}, math::Vec3d{1.0, -1.0, 0.0}, math::Vec3d{1.0, 1.0, 0.0}, math::Vec3d{-1.0, 1.0, 0.0}};
}

// The point a pixel's centre sees on the plane Z = depth, for a camera at rest.
static math::Vec3d onPlane(const Camera& view, int x, int y, double depth)
{
	const camera::Intrinsics& k = view.model.intrinsics();
	return math::Vec3d{(x - k.cx) / k.fx, (y - k.cy) / k.fy, 1.0} * depth;
}

static double relativeError(double actual, double expected)
{
	return std::abs(actual - expected) / std::max(std::abs(expected), 1e-6);
}

TEST_CASE("a surface covers exactly the pixel centres its projected outline encloses", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// A tilted, stretched square off the axis, so its outline is a general quadrilateral, seen
	// through a pinhole whose principal point is not the image's centre.
	math::Mat4d placement = math::translate(math::Mat4d{1.0}, math::Vec3d{0.1, -0.05, 3.0});
	placement = math::rotate(placement, 0.4, math::Vec3d{0.0, 1.0, 0.0});
	placement = math::rotate(placement, -0.3, math::Vec3d{1.0, 0.0, 0.0});
	placement = math::scale(placement, math::Vec3d{0.8, 0.6, 1.0});
	Scene scene;
	scene.instances.push_back(Instance{testing::square(), placement, {Material{{1.0f, 1.0f, 1.0f}}}});
	scene.ambient = {0.5f, 0.5f, 0.5f};
	scene.background = {0.1f, 0.2f, 0.3f};
	const Camera view = testing::pinhole(96, 72, 80, 47.3, 35.6);

	const image::Image picture = testing::rendered(*device, renderer, scene, view);
	REQUIRE(picture.width() == 96);
	REQUIRE(picture.height() == 72);

	// The outline lain's projection gives the corners. A pixel's centre is covered when it lies inside;
	// those within a thousandth of a pixel of an edge are left out, since a rasteriser's tie rule and
	// float arithmetic decide them.
	const camera::CameraModel model = view.model;
	std::array<math::Vec2d, 4> outline;
	const std::array<math::Vec3d, 4> corners = squareCorners();
	for (std::size_t c = 0; c < 4; ++c)
	{
		const math::Vec3d world{placement * math::Vec4d{corners[c], 1.0}};
		const camera::Projection<double> p = camera::project(model, world.x, world.y, world.z);
		REQUIRE(p.ok());
		outline[c] = {p.u, p.v};
	}
	const double area = (outline[1].x - outline[0].x) * (outline[2].y - outline[0].y) -
						(outline[2].x - outline[0].x) * (outline[1].y - outline[0].y);

	int inside = 0, outside = 0, wrong = 0;
	for (int y = 0; y < 72; ++y)
	{
		for (int x = 0; x < 96; ++x)
		{
			double nearest = 1e9;
			bool enclosed = true;
			for (std::size_t c = 0; c < 4; ++c)
			{
				const math::Vec2d a = outline[c];
				const math::Vec2d b = outline[(c + 1) % 4];
				const math::Vec2d edge = b - a;
				const double side = (edge.x * (y - a.y) - edge.y * (x - a.x)) / math::length(edge) * (area > 0 ? 1 : -1);
				enclosed = enclosed && side > 0;
				nearest = std::min(nearest, std::abs(side));
			}
			if (nearest < 1e-3)
				continue;
			const image::ColorRGBAf p = testing::pixel(picture, x, y);
			const bool covered = p.a == 1.0f;
			(enclosed ? inside : outside) += 1;
			if (covered != enclosed)
				++wrong;
			else if (covered && std::abs(p.r - 0.5f) > 1e-6f)
				++wrong;
			else if (!covered && (p.a != 0.0f || std::abs(p.b - 0.3f) > 1e-6f))
				++wrong;
		}
	}
	CHECK(inside > 500);
	CHECK(outside > 500);
	CHECK(wrong == 0);
}

TEST_CASE("a nearer surface hides a farther one whichever is drawn first", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const Instance nearer{testing::square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), math::Vec3d{0.5}), {Material{{1.0f, 0.0f, 0.0f}}}};
	const Instance farther{testing::square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 4.0}), math::Vec3d{3.0}), {Material{{0.0f, 1.0f, 0.0f}}}};
	const Camera view = testing::pinhole(64, 64, 64, 31.5, 31.5);

	for (const std::vector<Instance>& order : {std::vector<Instance>{nearer, farther}, std::vector<Instance>{farther, nearer}})
	{
		Scene scene;
		scene.ambient = {1.0f, 1.0f, 1.0f};
		for (const Instance& instance : order)
			scene.instances.push_back(instance);
		const image::Image picture = testing::rendered(*device, renderer, scene, view);
		const image::ColorRGBAf centre = testing::pixel(picture, 32, 32);
		CHECK(centre.r == 1.0f);
		CHECK(centre.g == 0.0f);
		const image::ColorRGBAf rim = testing::pixel(picture, 4, 32); // beyond the near square's edge
		CHECK(rim.r == 0.0f);
		CHECK(rim.g == 1.0f);
	}
}

TEST_CASE("a surface reaching into the camera's own plane hides nothing in front of it", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// A floor whose near edge lies at the camera's plane, or within a hair of it, as a wall's corners do
	// for a camera mounted flush on it, and a red square standing on the floor 3 m ahead. The CPU device
	// drew the floor over the square wherever the edge came within about 1e-5 of the floor's width of
	// the plane, until offPlane (shaders/frame.glsl) moved such vertices off it.
	const Camera view = testing::pinhole(128, 128, 96, 63.5, 63.5);
	for (const double width : {10.0, 40.0})
	{
		for (const double edge : {0.0, 1e-6, -1e-6, 1e-4, -1e-4, 3e-4})
		{
			INFO("a floor " << 2 * width << " m wide, its near edge " << edge << " m from the camera's plane");
			const double half = (20.0 - edge) / 2;
			math::Mat4d floor = math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.55, edge + half});
			floor = math::rotate(floor, math::pi<double>() / 2, math::Vec3d{1.0, 0.0, 0.0});
			floor = math::scale(floor, math::Vec3d{width, half, 1.0});
			const math::Mat4d square = math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.3, 3.0}), math::Vec3d{0.3});
			Scene scene;
			scene.instances.push_back(Instance{testing::square(), floor, {Material{{0.5f, 0.5f, 0.5f}}}});
			scene.instances.push_back(Instance{testing::square(), square, {Material{{1.0f, 0.0f, 0.0f}}}});
			scene.ambient = {1.0f, 1.0f, 1.0f};
			const image::Image picture = testing::rendered(*device, renderer, scene, view);
			const image::ColorRGBAf ahead = testing::pixel(picture, 64, 72); // the square's middle
			CHECK(ahead.r == 1.0f);
			CHECK(ahead.g == 0.0f);
			CHECK(testing::pixel(picture, 64, 110).g == 0.5f); // and the floor below it
		}
	}
}

TEST_CASE("a surface is lit as the inverse square and the angle of incidence say", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const double depth = 2.0;
	const image::ColorRGBf albedo{0.6f, 0.5f, 0.4f};
	const Light light{{0.5, -0.4, 1.0}, {1.0f, 0.8f, 0.6f}, 3};
	const Camera view = testing::pinhole(64, 48, 40, 31.5, 23.5);

	// The light a pixel's centre should receive from the plane Z = depth facing the camera, from a
	// light at `at`.
	auto expected = [&](int x, int y, const math::Vec3d& at, int channel)
	{
		const math::Vec3d p = onPlane(view, x, y, depth);
		const math::Vec3d toLight = at - p;
		const double distanceSquared = math::dot(toLight, toLight);
		const double lambert = std::max(0.0, -math::normalize(toLight).z); // the normal is -Z
		return albedo[channel] * light.colour[channel] * light.intensity * lambert / distanceSquared;
	};
	// Every pixel against `expected`: the plane fills the view.
	auto compare = [&](const image::Image& picture, const math::Vec3d& at)
	{
		double worst = 0;
		for (int y = 0; y < 48; ++y)
		{
			for (int x = 0; x < 64; ++x)
			{
				const image::ColorRGBAf p = testing::pixel(picture, x, y);
				REQUIRE(p.a == 1.0f);
				for (int c = 0; c < 3; ++c)
					worst = std::max(worst, relativeError(p[c], expected(x, y, at, c)));
			}
		}
		return worst;
	};

	// The plane, a square of `mesh` filling the view, lit by `by` alone.
	const math::Mat4d placement = math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, depth}), math::Vec3d{4.0});
	auto litPlane = [&](std::shared_ptr<const mesh::Mesh> mesh, const Light& by)
	{
		Scene scene;
		scene.instances.push_back(Instance{std::move(mesh), placement, {Material{albedo}}});
		scene.lights.push_back(by);
		return testing::rendered(*device, renderer, scene, view);
	};

	SECTION("with the mesh's own normals")
	{
		CHECK(compare(litPlane(testing::square(), light), light.position) < 1e-4);
	}
	SECTION("by the face's own normal, when the mesh gives none")
	{
		CHECK(compare(litPlane(testing::square(false), light), light.position) < 1e-4);
	}
	SECTION("from the side the camera sees, when its normals face away")
	{
		CHECK(compare(litPlane(testing::square(true, 1, {0.0f, 0.0f, 1.0f}), light), light.position) < 1e-4);
	}
	SECTION("not at all, by a light behind it")
	{
		const image::Image picture = litPlane(testing::square(), Light{{0.0, 0.0, 3.0}, light.colour, light.intensity});
		for (int y = 0; y < 48; y += 7)
		{
			for (int x = 0; x < 64; x += 7)
				CHECK(testing::pixel(picture, x, y).r == 0.0f);
		}
	}
}

TEST_CASE("a spot lights its cone, and its highlight is Blinn-Phong's", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	const double depth = 2.0;
	const Camera view = testing::pinhole(96, 96, 60, 47.5, 47.5);
	// Its direction not unit length: the renderer normalises it.
	const Light spot{{0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 2, {0.0, 0.0, 3.0}, 10, 20};

	Material shiny{{0.5f, 0.5f, 0.5f}};
	shiny.specular = {0.25f, 0.25f, 0.25f};
	shiny.shininess = 20;
	Scene scene;
	scene.instances.push_back(Instance{testing::square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, depth}), math::Vec3d{4.0}), {shiny}});
	scene.lights.push_back(spot);
	const image::Image picture = testing::rendered(*device, renderer, scene, view);

	const double cosInner = std::cos(math::radians(10.0));
	const double cosOuter = std::cos(math::radians(20.0));
	int full = 0, dark = 0, between = 0;
	double worst = 0;
	for (int y = 0; y < 96; ++y)
	{
		for (int x = 0; x < 96; ++x)
		{
			const math::Vec3d p = onPlane(view, x, y, depth);
			const math::Vec3d l = math::normalize(spot.position - p);
			const double c = -l.z; // the angle from the spot's axis, and the angle of incidence
			const double t = std::clamp((c - cosOuter) / (cosInner - cosOuter), 0.0, 1.0);
			const double cone = t * t * (3 - 2 * t);
			// The camera and the light are both at the origin, so the half vector is the light's.
			const double unconed = (0.5 * c + 0.25 * std::pow(c, 20.0)) * spot.intensity / math::dot(p, p);
			const double actual = testing::pixel(picture, x, y).r;
			(cone == 1 ? full : cone == 0 ? dark
										  : between) += 1;
			// Against what the pixel would receive with no cone, since near the outer edge the light is
			// a small difference of cosines and a relative error there measures float, not the model.
			if (cone == 0)
				CHECK(actual == 0.0);
			else
				worst = std::max(worst, std::abs(actual - cone * unconed) / unconed);
		}
	}
	CHECK(full > 100);
	CHECK(dark > 100);
	CHECK(between > 100);
	CHECK(worst < 1e-4);
}

TEST_CASE("a light shines every way unless narrowed, and a cone of one angle is cut off sharply", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// A light at the camera, pointed straight away from the wall ahead.
	const double depth = 2.0;
	const Camera view = testing::pinhole(96, 96, 60, 47.5, 47.5);
	Scene scene;
	scene.instances.push_back(Instance{testing::square(), math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, depth}), math::Vec3d{4.0}), {Material{{1.0f, 1.0f, 1.0f}}}});
	scene.lights.push_back(Light{{0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 2, {0.0, 0.0, -1.0}});
	const image::Image everyWay = testing::rendered(*device, renderer, scene, view);
	CHECK(testing::pixel(everyWay, 47, 47).r > 0.49f);

	// Turned to it, with one angle: all its light within, none without.
	scene.lights[0].direction = {0.0, 0.0, 1.0};
	scene.lights[0].innerDegrees = scene.lights[0].outerDegrees = 15;
	const image::Image sharp = testing::rendered(*device, renderer, scene, view);
	int wrong = 0, lit = 0, dark = 0;
	for (int y = 0; y < 96; ++y)
	{
		for (int x = 0; x < 96; ++x)
		{
			const double angle = math::degrees(std::acos(math::normalize(onPlane(view, x, y, depth)).z));
			if (std::abs(angle - 15) < 0.01)
				continue;
			const float expected = angle < 15 ? testing::pixel(everyWay, x, y).r : 0.0f;
			(angle < 15 ? lit : dark) += 1;
			wrong += testing::pixel(sharp, x, y).r == expected ? 0 : 1;
		}
	}
	CHECK(lit > 500);
	CHECK(dark > 500);
	CHECK(wrong == 0);
}

TEST_CASE("a part whose material the instance does not list is drawn as the default", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// Two halves of one square, of materials 0 and 1, and a list that reaches only the first.
	mesh::Mesh halves = *testing::square();
	halves.materials.push_back(mesh::Material{});
	halves.parts = {{0, 0, 3}, {1, 3, 3}};
	Scene scene;
	scene.instances.push_back(Instance{std::make_shared<const mesh::Mesh>(halves), math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), {Material{{1.0f, 0.0f, 0.0f}}}});
	scene.ambient = {1.0f, 1.0f, 1.0f};
	const image::Image picture = testing::rendered(*device, renderer, scene, testing::pinhole(64, 64, 32, 31.5, 31.5));
	const image::ColorRGBAf listed = testing::pixel(picture, 44, 20);
	CHECK(listed.r == 1.0f);
	CHECK(listed.g == 0.0f);
	const image::ColorRGBAf unlisted = testing::pixel(picture, 20, 44);
	CHECK(unlisted.r == Material{}.diffuse.r);
	CHECK(unlisted.g == Material{}.diffuse.g);
}

TEST_CASE("a texture is sampled where the mesh's coordinates say, in linear light", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);

	// Four 2 x 2 blocks of 8-bit sRGB: 128 decodes to 0.2158605, so a value that came back encoded
	// would read 0.502.
	auto texture = std::make_shared<image::Image>(4, 4, image::PixelFormat::RGBA8, image::ColorSpace::sRGB, image::AlphaMode::Straight);
	const std::array<std::array<std::uint8_t, 3>, 4> blocks = {{{128, 0, 0}, {0, 128, 0}, {0, 0, 128}, {128, 128, 128}}};
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			const std::array<std::uint8_t, 3>& block = blocks[std::size_t((y / 2) * 2 + x / 2)];
			std::uint8_t* p = texture->data() + 4 * (y * 4 + x);
			p[0] = block[0];
			p[1] = block[1];
			p[2] = block[2];
			p[3] = 255;
		}
	}
	const double decoded = 0.2158605;

	// A square of `mesh` textured with `picture`, filling the middle of the view: 2 m across at 2 m
	// through f = 32 is 32 px.
	const Camera view = testing::pinhole(64, 64, 32, 31.5, 31.5);
	auto textured = [&](std::shared_ptr<const mesh::Mesh> mesh, std::shared_ptr<const image::Image> picture)
	{
		Scene scene;
		scene.instances.push_back(Instance{std::move(mesh), math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), {Material{{1.0f, 1.0f, 1.0f}, std::move(picture)}}});
		scene.ambient = {1.0f, 1.0f, 1.0f};
		return testing::rendered(*device, renderer, scene, view);
	};

	SECTION("upright, its top-left block at the top left")
	{
		const image::Image picture = textured(testing::square(), texture);
		// Each block's middle is 8 px into its quarter of the square, which spans pixels 16 to 47.
		const image::ColorRGBAf topLeft = testing::pixel(picture, 23, 23);
		const image::ColorRGBAf topRight = testing::pixel(picture, 40, 23);
		const image::ColorRGBAf bottomLeft = testing::pixel(picture, 23, 40);
		const image::ColorRGBAf bottomRight = testing::pixel(picture, 40, 40);
		CHECK(std::abs(topLeft.r - decoded) < 1e-3);
		CHECK(topLeft.g == 0.0f);
		CHECK(std::abs(topRight.g - decoded) < 1e-3);
		CHECK(topRight.r == 0.0f);
		CHECK(std::abs(bottomLeft.b - decoded) < 1e-3);
		CHECK(bottomLeft.r == 0.0f);
		CHECK(std::abs(bottomRight.r - decoded) < 1e-3);
		CHECK(std::abs(bottomRight.b - decoded) < 1e-3);
	}
	SECTION("repeated where its coordinates run past 1")
	{
		const image::Image picture = textured(testing::square(true, 2), texture);
		// Twice across, so each block is 4 px: the top-left block of the bottom-right repeat sits at 34.
		const image::ColorRGBAf first = testing::pixel(picture, 18, 18);
		const image::ColorRGBAf repeat = testing::pixel(picture, 34, 34);
		CHECK(std::abs(first.r - decoded) < 1e-3);
		CHECK(std::abs(repeat.r - decoded) < 1e-3);
		CHECK(repeat.g == 0.0f);
	}
	SECTION("a linear texture is encoded once and decoded back")
	{
		auto grey = std::make_shared<image::Image>(4, 4, image::PixelFormat::Gray32F, image::ColorSpace::Linear);
		float* values = reinterpret_cast<float*>(grey->data());
		std::fill(values, values + 16, 0.3f);
		const image::Image picture = textured(testing::square(), grey);
		const image::ColorRGBAf p = testing::pixel(picture, 31, 31);
		CHECK(std::abs(p.r - 0.3) < 0.004); // half an 8-bit sRGB step near 0.3
		CHECK(p.r == p.g);
		CHECK(p.g == p.b);
	}
	SECTION("converted ahead (image::convert), it draws exactly what it draws converted by the upload")
	{
		// A ramp, so each block is its own code and a conversion that differed would show somewhere.
		auto ramp = std::make_shared<image::Image>(4, 4, image::PixelFormat::Gray32F, image::ColorSpace::Linear);
		float* values = reinterpret_cast<float*>(ramp->data());
		for (int i = 0; i < 16; ++i)
			values[i] = float(i) / 15.0f;
		const auto ahead = std::make_shared<const image::Image>(image::convert(*ramp, image::PixelFormat::RGBA8, image::ColorSpace::sRGB));
		REQUIRE(ahead->pixelFormat() == image::PixelFormat::RGBA8);
		REQUIRE(ahead->colorSpace() == image::ColorSpace::sRGB);
		const image::Image byUpload = textured(testing::square(), ramp);
		const image::Image converted = textured(testing::square(), ahead);
		REQUIRE(converted.byteSize() == byUpload.byteSize());
		CHECK(std::memcmp(converted.data(), byUpload.data(), byUpload.byteSize()) == 0);
	}
}

TEST_CASE("the renderer refuses what it cannot draw, and says why", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);
	const Camera sighted = testing::pinhole(64, 48, 40, 31.5, 23.5);
	Target target(*device, Target::Kind::Light, 1);
	const auto refusal = [&](const Scene& scene, const Camera& camera, Target& into)
	{
		const Result result = renderer.render(into, scene, camera);
		CHECK(result.status == Result::Status::Refused);
		return result.reason;
	};

	Scene missing;
	missing.instances.push_back(Instance{});
	CHECK(refusal(missing, sighted, target).find("mesh") != std::string::npos);

	// A mesh's own faults are found when it is first copied, not by the scene's check.
	mesh::Mesh ragged = *testing::square();
	ragged.indices.pop_back(); // not whole triangles
	Scene unusable;
	unusable.instances.push_back(Instance{std::make_shared<const mesh::Mesh>(ragged)});
	CHECK(refusal(unusable, sighted, target).find("mesh") != std::string::npos);

	Camera blind = sighted;
	blind.nearPlane = blind.farPlane;
	CHECK(refusal(Scene{}, blind, target).find("near") != std::string::npos);

	Target sampleless(*device, Target::Kind::Light, 0);
	CHECK(refusal(Scene{}, sighted, sampleless).find("samples") != std::string::npos);
	CHECK_FALSE(target.picture().valid()); // a refusal does not touch its target
	CHECK_FALSE(target.read().valid());

	// Nothing in it draws the background, with no coverage.
	const image::Image nothing = testing::rendered(*device, renderer, Scene{}, testing::pinhole(8, 8, 8, 3.5, 3.5));
	CHECK(testing::pixel(nothing, 3, 3).a == 0.0f);
}

TEST_CASE("a renderer made on no device refuses, saying so", "[render]")
{
	acm::Device none;
	Renderer renderer(none);
	Target target(none, Target::Kind::Light);
	const Result result = renderer.render(target, Scene{}, testing::pinhole(16, 16, 16, 7.5, 7.5));
	CHECK(result.status == Result::Status::Refused);
	CHECK(result.reason.find("no device") != std::string::npos);
	CHECK_FALSE(target.read().valid());
}

// Where a square of the two below sits: `x` metres across, 3 m ahead.
static math::Mat4d squareAt(double x)
{
	return math::scale(math::translate(math::Mat4d{1.0}, math::Vec3d{x, 0.0, 3.0}), math::Vec3d{0.5});
}

// Two squares side by side under ambient light, `left` plain and `leftAt` across, `right` textured with
// `texture`: what a renderer is asked to follow from one drawing to the next.
static Scene twoSquares(std::shared_ptr<const mesh::Mesh> left, std::shared_ptr<const mesh::Mesh> right,
						std::shared_ptr<const image::Image> texture, double leftAt = -0.8)
{
	Scene scene;
	scene.instances.push_back(Instance{std::move(left), squareAt(leftAt), {Material{{0.2f, 0.4f, 0.8f}}}});
	scene.instances.push_back(Instance{std::move(right), squareAt(0.8), {Material{{1.0f, 1.0f, 1.0f}, std::move(texture)}}});
	scene.ambient = {1.0f, 1.0f, 1.0f};
	return scene;
}

static std::shared_ptr<const image::Image> flatTexture(std::uint8_t code)
{
	auto texture = std::make_shared<image::Image>(2, 2, image::PixelFormat::RGBA8, image::ColorSpace::sRGB, image::AlphaMode::Straight);
	for (int i = 0; i < 4; ++i)
	{
		std::uint8_t* p = texture->data() + 4 * i;
		p[0] = p[1] = p[2] = code;
		p[3] = 255;
	}
	return texture;
}

static bool samePicture(const image::Image& a, const image::Image& b)
{
	return a.byteSize() == b.byteSize() && std::memcmp(a.data(), b.data(), a.byteSize()) == 0;
}

TEST_CASE("a renderer draws what a scene holds now, whatever it drew before", "[render][gpu]")
{
	DEVICE_AND_RENDERER(renderer);
	const Camera view = testing::pinhole(96, 48, 48, 47.5, 23.5);
	const std::shared_ptr<const mesh::Mesh> left = testing::square();
	const std::shared_ptr<const mesh::Mesh> right = testing::square();
	const Scene first = twoSquares(left, right, flatTexture(200));
	const image::Image firstPicture = testing::rendered(*device, renderer, first, view);
	CHECK(testing::pixel(firstPicture, 35, 24).r == 0.2f); // each square its own material: the left one's colour
	CHECK(std::abs(testing::pixel(firstPicture, 60, 24).r - image::transferCurve(image::ColorSpace::sRGB).toLinear(200 / 255.0f)) < 1e-3f);
	CHECK(samePicture(testing::rendered(*device, renderer, first, view), firstPicture));

	// One that moved, one with another colour alone, one with another texture and a mesh more, each as a
	// renderer that never drew the first draws it.
	Scene recoloured = first;
	recoloured.instances[0].materials[0].diffuse = {0.8f, 0.4f, 0.2f};
	Scene more = twoSquares(left, right, flatTexture(40));
	more.instances.push_back(Instance{testing::square(false), math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 6.0}), {Material{{0.2f, 0.4f, 0.8f}}}});
	for (const Scene& next : {twoSquares(left, right, flatTexture(200), -0.5), recoloured, more})
	{
		const image::Image picture = testing::rendered(*device, renderer, next, view);
		CHECK_FALSE(samePicture(picture, firstPicture));
		Renderer fresh(*device);
		CHECK(samePicture(picture, testing::rendered(*device, fresh, next, view)));
	}

	// And one it refused changes nothing.
	Scene broken = first;
	broken.instances.push_back(Instance{});
	Target target(*device, Target::Kind::Light, 1);
	CHECK_FALSE(renderer.render(target, broken, view).drawn());
	CHECK(samePicture(testing::rendered(*device, renderer, first, view), firstPicture));
}

TEST_CASE("a mesh or a texture is copied to the device once, and let go once nothing holds it", "[render][gpu]")
{
	acm::Device& device = testing::device();
	detail::Assets assets(device);
	REQUIRE_FALSE(assets.error());

	std::shared_ptr<const mesh::Mesh> square = testing::square();
	std::shared_ptr<const image::Image> texture = flatTexture(200);
	detail::MeshBuffers first, again, another;
	acm::Texture firstTexture, againTexture;
	REQUIRE_FALSE(assets.mesh(square, first));
	REQUIRE_FALSE(assets.texture(texture, firstTexture));
	assets.prune(); // held still, by this case
	REQUIRE_FALSE(assets.mesh(square, again));
	REQUIRE_FALSE(assets.texture(texture, againTexture));
	CHECK(again.vertices.backend() == first.vertices.backend());
	CHECK(again.indices.backend() == first.indices.backend());
	CHECK(againTexture.backend() == firstTexture.backend());
	REQUIRE_FALSE(assets.mesh(testing::square(), another)); // the same mesh made again is another
	CHECK(another.vertices.backend() != first.vertices.backend());

	square.reset();
	assets.prune();
	CHECK(first.vertices.valid()); // what a drawing still holds lives on

	// The device gets a copy's memory back once its mesh is gone. Each of these takes over half a block of
	// it, so one kept beside the next would need another block, and blocks are never given back: the count is
	// the most ever needed at once. (A texture's is the next case's, through a renderer.)
	std::size_t blocks = 0;
	std::shared_ptr<const mesh::Mesh> source;
	for (int i = 0; i < 3; ++i)
	{
		mesh::Mesh large = *testing::square();
		large.positions.resize(1200000);
		large.normals.resize(large.positions.size(), {0.0f, 0.0f, -1.0f});
		large.uvs.resize(large.positions.size());
		source = std::make_shared<const mesh::Mesh>(std::move(large)); // made before the last goes, so elsewhere
		assets.prune();
		device.waitIdle();
		detail::MeshBuffers copy;
		const acm::Error refused = assets.mesh(source, copy);
		INFO(refused.message());
		REQUIRE_FALSE(refused);
		if (i == 0)
			blocks = device.memoryBlockCount();
		CHECK(device.memoryBlockCount() == blocks);
	}
}

TEST_CASE("a renderer lets go of a texture once no scene holds it", "[render][gpu]")
{
	// Each texture takes over half a block of the device's memory, so one kept beside the next would need
	// another block, and blocks are never given back: the count is the most ever needed at once.
	acm::Device& device = testing::device();
	Renderer renderer(device);
	Target target(device, Target::Kind::Light, 1);
	const Camera view = testing::pinhole(16, 16, 16, 7.5, 7.5);
	std::size_t blocks = 0;
	std::shared_ptr<const image::Image> texture;
	for (int i = 0; i < 3; ++i)
	{
		texture = std::make_shared<image::Image>(3000, 3000, image::PixelFormat::RGBA8, image::ColorSpace::sRGB); // made before the last goes, so elsewhere
		// A render of anything else lets the last one go, and the wait frees it with the command buffer and the
		// set that held it.
		REQUIRE(renderer.render(target, Scene{}, view).drawn());
		device.waitIdle();

		Scene textured;
		Material material;
		material.texture = texture;
		textured.instances.push_back(Instance{testing::square(), math::translate(math::Mat4d{1.0}, math::Vec3d{0.0, 0.0, 2.0}), {material}});
		REQUIRE(renderer.render(target, textured, view).drawn());
		if (i == 0)
			blocks = device.memoryBlockCount();
		CHECK(device.memoryBlockCount() == blocks);
	}
}
