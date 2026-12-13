// Unit: what makes a render scene undrawable, one problem per fault, and when two scenes are the same.
// No device.

#include <lain/render/scene.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <memory>
#include <vector>

using namespace lain;
using namespace lain::render;

static std::shared_ptr<const image::Image> picture()
{
	return std::make_shared<image::Image>(2, 2, image::PixelFormat::RGBA8, image::ColorSpace::sRGB);
}

static Scene usable()
{
	Scene scene;
	scene.instances.push_back(Instance{testing::square(), math::Mat4d{1.0}, {Material{{0.8f, 0.8f, 0.8f}, picture()}}});
	scene.lights.push_back(Light({0.0, 0.0, 0.0}));
	scene.lights.push_back(Light({0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 1, Light::Cone{{0.0, 0.0, 1.0}, 20, 30}));
	return scene;
}

TEST_CASE("a usable scene has nothing wrong with it", "[render][scene]")
{
	CHECK(usable().problems().empty());
	CHECK(Scene{}.problems().empty()); // nothing to draw is still drawable: the background
}

TEST_CASE("each fault in a scene is one problem", "[render][scene]")
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const math::Mat4d rest{1.0};

	SECTION("a mesh that is missing")
	{
		Scene scene = usable();
		scene.instances.push_back(Instance{nullptr, rest, {}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a mesh that is not usable")
	{
		mesh::Mesh broken = *testing::square();
		broken.indices.pop_back(); // not whole triangles, and the part now runs past the indices
		Scene scene = usable();
		scene.instances.push_back(Instance{std::make_shared<const mesh::Mesh>(broken), rest, {Material{}}});
		CHECK(!scene.problems().empty());
	}
	SECTION("a mesh shared by two instances is checked once")
	{
		mesh::Mesh broken = *testing::square();
		broken.indices.pop_back();
		const auto shared = std::make_shared<const mesh::Mesh>(broken);
		Scene once;
		once.instances.push_back(Instance{shared, rest, {Material{}}});
		Scene twice = once;
		twice.instances.push_back(Instance{shared, rest, {Material{}}});
		CHECK(twice.problems().size() == once.problems().size());
	}
	SECTION("an instance with a material too few for its mesh")
	{
		Scene scene = usable();
		scene.instances.push_back(Instance{testing::square(), rest, {}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a transform that is not finite")
	{
		Scene scene = usable();
		math::Mat4d lost{1.0};
		lost[3][0] = nan;
		scene.instances.push_back(Instance{testing::square(), lost, {Material{}}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a texture that is empty")
	{
		Scene scene = usable();
		scene.instances.push_back(Instance{testing::square(), rest, {Material{{1.0f, 1.0f, 1.0f}, std::make_shared<const image::Image>()}}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a texture that does not say what it is encoded in")
	{
		Scene scene = usable();
		const auto untagged = std::make_shared<image::Image>(2, 2, image::PixelFormat::RGBA8);
		scene.instances.push_back(Instance{testing::square(), rest, {Material{{1.0f, 1.0f, 1.0f}, untagged}}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a negative colour")
	{
		Scene scene = usable();
		scene.instances.push_back(Instance{testing::square(), rest, {Material{{0.8f, -0.1f, 0.8f}}}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a negative shininess")
	{
		Material shiny;
		shiny.specular = {0.2f, 0.2f, 0.2f};
		shiny.shininess = -1;
		Scene scene = usable();
		scene.instances.push_back(Instance{testing::square(), rest, {shiny}});
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a light with a negative intensity")
	{
		Scene scene = usable();
		scene.lights.push_back(Light({0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, -2));
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a cone with no direction")
	{
		Scene scene = usable();
		scene.lights.push_back(Light({0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 1, Light::Cone{{0.0, 0.0, 0.0}, 20, 30}));
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a cone whose inner angle is not inside its outer one")
	{
		Scene scene = usable();
		scene.lights.push_back(Light({0.0, 0.0, 0.0}, {1.0f, 1.0f, 1.0f}, 1, Light::Cone{{0.0, 0.0, 1.0}, 30, 30}));
		CHECK(scene.problems().size() == 1);
	}
	SECTION("a negative ambient light")
	{
		Scene scene = usable();
		scene.ambient = {-1.0f, 0.0f, 0.0f};
		CHECK(scene.problems().size() == 1);
	}
}

TEST_CASE("scenes are equal when a renderer would draw them the same", "[render][scene]")
{
	// What a renderer reuses an upload by: its meshes and textures by pointer, everything else by value.
	CHECK_FALSE(usable() == usable()); // each usable() makes its own mesh and picture

	const std::shared_ptr<const mesh::Mesh> square = testing::square();
	const std::shared_ptr<const image::Image> texture = picture();
	const auto built = [&](const math::Mat4d& worldFromMesh)
	{
		Scene scene;
		scene.instances.push_back(Instance{square, worldFromMesh, {Material{{0.8f, 0.8f, 0.8f}, texture}}});
		scene.lights.push_back(Light({0.0, 0.0, 0.0}));
		return scene;
	};
	const Scene scene = built(math::Mat4d{1.0});
	CHECK(built(math::Mat4d{1.0}) == scene); // built again from the same assets

	Scene copy = scene;
	CHECK(copy == scene);
	copy.background = {0.1f, 0.1f, 0.1f};
	CHECK(copy != scene);
	math::Mat4d moved{1.0};
	moved[3][0] = 1;
	CHECK(built(moved) != scene);
	copy = scene;
	copy.lights.push_back(Light({1.0, 0.0, 0.0}));
	CHECK(copy != scene);
}
