// Unit: what makes a scene, or a list of marks, undrawable, and that it says which part of it. No device.

#include "checks.h"

#include <lain/render/draw.h>
#include <lain/render/scene.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <memory>
#include <string>

using namespace lain;
using namespace lain::render;

static Scene usable()
{
	Scene scene;
	const auto picture = std::make_shared<image::Image>(2, 2, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
	scene.instances.push_back(Instance{testing::square(), math::Mat4d{1.0}, {Material{{0.8f, 0.8f, 0.8f}, picture}}});
	scene.lights.push_back(Light{});
	scene.lights.push_back(Light{{0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 1, {0.0, 0.0, 1.0}, 20, 30});
	return scene;
}

// Whether the renderer's own check of `scene` finds something wrong with `part`.
static bool blames(const Scene& scene, const std::string& part)
{
	const std::string problem = detail::sceneProblem(scene);
	UNSCOPED_INFO(problem);
	return problem.find(part) != std::string::npos;
}

TEST_CASE("a usable scene has nothing wrong with it", "[render][scene]")
{
	CHECK(detail::sceneProblem(usable()).empty());
	CHECK(detail::sceneProblem(Scene{}).empty()); // nothing to draw is still drawable: the background
	Scene bare = usable();
	bare.instances.push_back(Instance{testing::square()}); // a material the list does not reach has a default
	CHECK(detail::sceneProblem(bare).empty());
}

TEST_CASE("a fault in a scene is said of the part it is in", "[render][scene]")
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	Scene scene = usable();
	Instance second{testing::square(), math::Mat4d{1.0}, {Material{}}};
	Light third;
	std::string blamed = "instance 1";

	SECTION("a mesh that is missing")
	{
		second.mesh = nullptr;
	}
	SECTION("a transform that is not finite")
	{
		second.worldFromMesh[3][0] = nan;
	}
	SECTION("a texture that is empty")
	{
		second.materials[0].texture = std::make_shared<const image::Image>();
	}
	SECTION("a texture that does not say what it is encoded in")
	{
		second.materials[0].texture = std::make_shared<const image::Image>(2, 2, image::PixelFormat::RGBA8);
	}
	SECTION("a negative colour")
	{
		second.materials[0].diffuse = {0.8f, -0.1f, 0.8f};
	}
	SECTION("a negative shininess")
	{
		second.materials[0].shininess = -1;
	}
	SECTION("a light with a negative intensity")
	{
		third.intensity = -2;
		blamed = "light 2";
	}
	SECTION("a light with no direction")
	{
		third.direction = {0.0, 0.0, 0.0};
		blamed = "light 2";
	}
	SECTION("a light whose inner angle is outside its outer one")
	{
		third.innerDegrees = 40;
		third.outerDegrees = 30;
		blamed = "light 2";
	}
	SECTION("a negative ambient light")
	{
		scene.ambient = {-1.0f, 0.0f, 0.0f};
		blamed = "ambient";
	}
	scene.instances.push_back(second);
	scene.lights.push_back(third);
	CHECK(blames(scene, blamed));
}

TEST_CASE("a mark that cannot be drawn is named by its place in the list", "[render][draw]")
{
	const image::ColorRGBAf white{1.0f, 1.0f, 1.0f, 1.0f};
	Draw draw;
	draw.line({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, white);
	draw.triangle({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {0.0, 1.0, 1.0}, {1.0f, 0.0f, 0.0f, 0.5f});
	draw.grid({}, {1.0, 1.0}, 0.1, white);
	CHECK(detail::drawProblem(draw).empty());

	SECTION("a line with no width")
	{
		draw.line({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, white, 0);
	}
	SECTION("a grid with no spacing")
	{
		draw.grid({}, {1.0, 1.0}, 0, white);
	}
	SECTION("a grid with no extent")
	{
		draw.grid({}, {1.0, 0.0}, 0.1, white);
	}
	SECTION("a point that is not finite")
	{
		draw.triangle({0.0, 0.0, 1.0}, {std::numeric_limits<double>::infinity(), 0.0, 1.0}, {0.0, 1.0, 1.0}, white);
	}
	SECTION("an alpha past opaque")
	{
		draw.line({0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0f, 1.0f, 1.0f, 1.5f});
	}
	CHECK(detail::drawProblem(draw).find("mark 3") != std::string::npos);
	draw.clear();
	CHECK(draw.marks().empty());
}
