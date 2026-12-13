// Integration: capture renders (ADR-0028) drawn on a real device and read back, each judged against
// what lain's own camera geometry and the shading model say the picture must be: the ray table's
// own sub-sample rays cast on the CPU, never stored pixels; it looks inside a table through what the
// table shows of itself, built here from the model and settings the renderer builds its own from. And
// how a renderer builds a model's table: once a model and settings, waited for or not. SKIPs where the
// machine has no device.

#include "assets.h"
#include "raytable.h"

#include <lain/image/transfercurve.h>
#include <lain/render/renderer.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace lain;
using namespace lain::render;

#define REQUIRE_RENDERER(name)                \
	acm::Device* device = &testing::device(); \
	Renderer name(*device);                   \
	REQUIRE(name.problems().empty())

static camera::CameraModel modelOf(const camera::CameraModelParameters& parameters)
{
	const camera::ModelResult result = camera::CameraModel::create(parameters);
	REQUIRE(result.model.has_value());
	return *result.model;
}

// A model as a capture draws through it, and its ray table as it shows what is inside it: the renderer
// builds its own from the same model and settings, so a capture's rays are this table's.
struct Table
{
	ModelLens lens;
	std::shared_ptr<const detail::RayTable> rays;

	const detail::RayTable* operator->() const { return rays.get(); }
};

static Table tableOf(const camera::CameraModel& model, const CaptureSettings& settings = {})
{
	detail::RayTableResult result = detail::RayTable::build(model, settings);
	for (const std::string& problem : result.problems)
		UNSCOPED_INFO(problem);
	REQUIRE(result.table);
	return Table{ModelLens(std::make_shared<const camera::CameraModel>(model), settings), std::move(result.table)};
}

// `scene` as `table`'s camera records it from `worldFromCamera`, as deep as `depth`.
static image::Image capture(Renderer& renderer, const Scene& scene, const Table& table, const math::RigidTransformd& worldFromCamera = {},
							const DepthRange& depth = {})
{
	RenderResult captured = renderer.render(scene, Camera(worldFromCamera, table.lens, depth));
	for (const std::string& problem : captured.problems)
		UNSCOPED_INFO(problem);
	REQUIRE(captured.problems.empty());
	REQUIRE(captured.image.valid());
	return std::move(captured.image);
}

// `square` (testscene.h's square(), two metres across) placed by columns, matte white: its X across `b`,
// its Y across `c`, its face toward `a`, all in the world, at `centre`. So `b` and `c` are half-sides.
static Instance placed(const std::shared_ptr<const mesh::Mesh>& square, const math::Vec3d& centre, const math::Vec3d& b, const math::Vec3d& c,
					   const math::Vec3d& a)
{
	return Instance{square, math::Mat4d{math::Vec4d{b, 0.0}, math::Vec4d{c, 0.0}, math::Vec4d{a, 0.0}, math::Vec4d{centre, 1.0}}, {Material{{1.0f, 1.0f, 1.0f}}}};
}

// A point light, an ambient light and a matte white material: what every lit case shades with.
struct Lighting
{
	math::Vec3d light{0.4, -0.3, 1.2};
	double radiance = 2.0;
	double ambient = 0.05;

	// What a surface with normal `n` at `p`, seen from the origin, sends back: scene.frag's model.
	double at(const math::Vec3d& p, math::Vec3d n) const
	{
		if (math::dot(n, -p) < 0)
			n = -n; // lit from whichever side the camera sees
		const math::Vec3d toLight = light - p;
		const double distanceSquared = math::dot(toLight, toLight);
		const double lambert = math::dot(n, toLight / std::sqrt(distanceSquared));
		return ambient + (lambert > 0 ? radiance * lambert / distanceSquared : 0.0);
	}

	void into(Scene& scene) const
	{
		scene.lights.push_back(Light(light, {1.0f, 1.0f, 1.0f}, radiance));
		scene.ambient = image::ColorRGBf{float(ambient), float(ambient), float(ambient)};
	}
};

// A wide plane `depth` ahead of the camera, facing it, wider than any of the test cameras sees.
static Scene litPlane(const Lighting& lighting, double depth = 2)
{
	Scene scene;
	scene.instances.push_back(placed(testing::square(), {0.0, 0.0, depth}, {100.0, 0.0, 0.0}, {0.0, 100.0, 0.0}, {0.0, 0.0, 1.0}));
	lighting.into(scene);
	return scene;
}

// A box room of half-size `half` about the camera, turned by `turn`, every wall matte white.
static Scene boxRoom(const Lighting& lighting, double half, const math::Mat3d& turn)
{
	Scene scene;
	const std::shared_ptr<const mesh::Mesh> square = testing::square();
	for (int axis = 0; axis < 3; ++axis)
	{
		for (double sign : {-1.0, 1.0})
		{
			math::Vec3d a{0.0}, b{0.0}, c{0.0};
			a[axis] = sign;
			b[(axis + 1) % 3] = 1;
			c[(axis + 2) % 3] = 1;
			scene.instances.push_back(placed(square, turn * (half * a), turn * (half * b), turn * (half * c), turn * a));
		}
	}
	lighting.into(scene);
	return scene;
}

// For every pixel of `table`'s camera, the mean over its rays of what `ray(d)` says a ray sees, and
// which surface they met, for telling creases apart.
struct Expected
{
	std::vector<double> value;
	std::vector<int> surface; // the surface the pixel's rays met, or -1 when they met more than one
};

static Expected expect(const Table& table, const std::function<std::pair<double, int>(const math::Vec3d&)>& ray)
{
	const int w = int(table->model().image().width), h = int(table->model().image().height), s = int(table->settings().samples);
	Expected expected{std::vector<double>(std::size_t(w) * h, 0.0), std::vector<int>(std::size_t(w) * h, -1)};
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			double sum = 0;
			int surface = -1;
			bool crease = false;
			for (int j = 0; j < s; ++j)
			{
				for (int k = 0; k < s; ++k)
				{
					const auto [value, id] = ray(table->direction(x + (k + 0.5) / s - 0.5, y + (j + 0.5) / s - 0.5));
					sum += value;
					crease = crease || (surface >= 0 && id != surface);
					surface = id;
				}
			}
			expected.value[std::size_t(y) * w + x] = sum / (s * s);
			expected.surface[std::size_t(y) * w + x] = crease ? -1 : surface;
		}
	}
	return expected;
}

// The worst relative difference between `picture`'s red channel and `expected`, over the pixels no
// crease is within a pixel of: whose rays, and their neighbours', all met one surface. A crease can
// pass between two pixels' rays, so a pixel's own rays alone do not find it.
static double worstRelative(const image::Image& picture, const Expected& expected)
{
	const int w = picture.width(), h = picture.height();
	double worst = 0;
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			const int surface = expected.surface[std::size_t(y) * w + x];
			bool nearCrease = surface < 0;
			for (int dy = -1; dy <= 1; ++dy)
			{
				for (int dx = -1; dx <= 1; ++dx)
				{
					const int nx = std::clamp(x + dx, 0, w - 1), ny = std::clamp(y + dy, 0, h - 1);
					nearCrease = nearCrease || expected.surface[std::size_t(ny) * w + nx] != surface;
				}
			}
			if (nearCrease)
				continue;
			const double want = expected.value[std::size_t(y) * w + x];
			worst = std::max(worst, std::abs(testing::pixel(picture, x, y).r - want) / want);
		}
	}
	return worst;
}

TEST_CASE("a capture through a pinhole at one ray a pixel is what the pinhole renders", "[render][capture][gpu]")
{
	// The remap's texel convention, bilinear weights and front face, held against the renderer's own
	// pinhole: where the picture is smooth they must agree, a half texel's slip apart showing as the
	// light's gradient.
	REQUIRE_RENDERER(renderer);
	const camera::CameraModel model = modelOf(testing::strongCamera(0, 0.25));
	CaptureSettings settings;
	settings.samples = 1;
	const Table table = tableOf(model, settings);
	const Scene scene = litPlane(Lighting{});
	const image::Image captured = capture(renderer, scene, table);

	const RenderResult rendered = renderer.render(scene, Camera(math::RigidTransformd{}, Pinhole{model.image(), model.intrinsics()}));
	REQUIRE(rendered.problems.empty());

	double worst = 0;
	for (int y = 0; y < captured.height(); ++y)
	{
		for (int x = 0; x < captured.width(); ++x)
		{
			const double want = testing::pixel(rendered.image, x, y).r;
			worst = std::max(worst, std::abs(testing::pixel(captured, x, y).r - want) / want);
		}
	}
	// Measured: 9.8e-5 and 1.1e-4 on the two devices, the bilinear blend of a curved light between
	// texels half a pixel apart.
	INFO("worst relative difference: " << worst);
	CHECK(worst < 3e-4);
}

TEST_CASE("a lit plane through every model is the shading where each of its rays meets it", "[render][capture][gpu]")
{
	REQUIRE_RENDERER(renderer);
	const Lighting lighting;
	const Scene scene = litPlane(lighting);
	for (int i = 0; i < testing::kStrongModelCount; ++i)
	{
		const Table table = tableOf(modelOf(testing::strongCamera(i, 0.25)));
		const image::Image captured = capture(renderer, scene, table);
		const Expected expected = expect(table,
										 [&](const math::Vec3d& d)
										 { return std::pair{lighting.at(d * (2 / d.z), {0.0, 0.0, -1.0}), 0}; });
		const double worst = worstRelative(captured, expected);
		// Measured: 3.4e-5 (inverse Brown-Conrady) to 1.3e-4 (the fisheye), on both devices.
		INFO(camera::displayName(table->model().distortion()) << ": worst relative difference " << worst);
		CHECK(worst < 3e-4);
		std::size_t uncovered = 0;
		for (int y = 0; y < captured.height(); ++y)
		{
			for (int x = 0; x < captured.width(); ++x)
				uncovered += testing::pixel(captured, x, y).a != 1.0f;
		}
		CHECK(uncovered == 0); // every ray met the plane, so every pixel is covered exactly
	}
}

TEST_CASE("a fisheye in a lit room shows no seam where the intermediate image's faces meet", "[render][capture][gpu]")
{
	// The room is turned against the camera, so its creases cross the cube's seams rather than lying
	// on them: every seam runs through the middle of a wall, where the picture must be smooth.
	REQUIRE_RENDERER(renderer);
	const Lighting lighting{{0.3, -0.2, 0.1}, 3.0, 0.05};
	const math::Mat3d turn = math::mat3_cast(math::angleAxis(0.35, math::Vec3d{0, 1, 0}) * math::angleAxis(0.2, math::Vec3d{1, 0, 0}));
	const double half = 2;
	const Scene scene = boxRoom(lighting, half, turn);
	for (std::uint32_t side : {std::uint32_t{4096}, std::uint32_t{64}})
	{
		CaptureSettings settings;
		settings.maxTileSide = side;
		const Table table = tableOf(modelOf(testing::strongCamera(5, 0.25)), settings);
		REQUIRE(table->cube());
		const image::Image captured = capture(renderer, scene, table);
		const Expected expected = expect(table,
										 [&](const math::Vec3d& d)
										 {
											 const math::Vec3d inBox = math::transpose(turn) * d;
											 int axis = 0;
											 for (int a = 1; a < 3; ++a)
											 {
												 if (std::abs(inBox[a]) > std::abs(inBox[axis]))
													 axis = a;
											 }
											 math::Vec3d normal{0.0};
											 normal[axis] = inBox[axis] > 0 ? -1 : 1;
											 const math::Vec3d hit = d * (half / std::abs(inBox[axis]));
											 return std::pair{lighting.at(hit, turn * normal), 2 * axis + (inBox[axis] > 0)};
										 });
		const double worst = worstRelative(captured, expected);
		// Measured: 3.1e-5 to 3.6e-5, the same whether its five faces are five tiles or 102.
		INFO("tiles at most " << side << " a side (" << table->tiles().size() << "): worst relative difference " << worst);
		CHECK(worst < 2e-4);
	}
}

TEST_CASE("a capture draws everything farther than its near plane, at any angle off a face's axis", "[render][capture][gpu]")
{
	// A room nearer than the near plane in the middle of each wall and farther toward its corners. A face
	// measures depth along its own axis, so what lies 54 degrees off it is only 0.58 of its distance
	// deep there: drawn with the capture's near plane unscaled, it would be cut away.
	REQUIRE_RENDERER(renderer);
	const Lighting lighting{{0.1, 0.1, 0.1}, 1.0, 0.5};
	const math::Mat3d turn = math::mat3_cast(math::angleAxis(0.35, math::Vec3d{0, 1, 0}));
	const double half = 0.9;
	const Table table = tableOf(modelOf(testing::strongCamera(5, 0.25)));
	const image::Image captured = capture(renderer, boxRoom(lighting, half, turn), table, math::RigidTransformd{}, DepthRange{1.0, 100});

	const int w = captured.width(), h = captured.height(), s = int(table->settings().samples);
	std::size_t far = 0, missing = 0;
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			double nearest = std::numeric_limits<double>::infinity();
			for (int j = 0; j < s; ++j)
			{
				for (int k = 0; k < s; ++k)
				{
					const math::Vec3d inBox = math::transpose(turn) * table->direction(x + (k + 0.5) / s - 0.5, y + (j + 0.5) / s - 0.5);
					nearest = std::min(nearest, half / std::max({std::abs(inBox.x), std::abs(inBox.y), std::abs(inBox.z)}));
				}
			}
			if (nearest < 1.05)
				continue;
			++far;
			missing += testing::pixel(captured, x, y).a != 1.0f;
		}
	}
	INFO(far << " pixels see only walls farther than 1.05 m");
	CHECK(far > 1000);
	CHECK(missing == 0);
}

TEST_CASE("a square's coverage is exact wherever its edges are more than a texel away", "[render][capture][gpu]")
{
	// A square 1 m across, 2 m ahead, on a background that is not black: away from its edges a pixel's
	// rays are all on it or all off it, and its light and coverage are exactly the surface's or exactly
	// the background's. At its edges the face pass's single sample a texel places the edge to half a
	// texel, which is measured.
	REQUIRE_RENDERER(renderer);
	Scene scene;
	scene.instances.push_back(placed(testing::square(), {0.1, -0.05, 2.0}, {0.5, 0.0, 0.0}, {0.0, 0.5, 0.0}, {0.0, 0.0, 1.0}));
	scene.ambient = image::ColorRGBf{1.0f, 1.0f, 1.0f};
	scene.background = image::ColorRGBf{0.25f, 0.5f, 0.75f};
	for (int i = 0; i < testing::kStrongModelCount - 1; ++i) // the front-face cameras: the square is one convex shape on it
	{
		const Table table = tableOf(modelOf(testing::strongCamera(i, 0.25)));
		REQUIRE_FALSE(table->cube());
		const image::Image captured = capture(renderer, scene, table);

		// The square's corners on the face, where its edges are straight.
		std::array<math::Vec2d, 4> corner;
		const std::array<math::Vec3d, 4> world = {math::Vec3d{-0.4, -0.55, 2.0}, math::Vec3d{0.6, -0.55, 2.0}, math::Vec3d{0.6, 0.45, 2.0},
												  math::Vec3d{-0.4, 0.45, 2.0}};
		for (std::size_t c = 0; c < 4; ++c)
			corner[c] = table->faces()[0].texel(world[c]);
		// How far inside the square (positive) a face coordinate is, in texels.
		const auto inside = [&](const math::Vec2d& q)
		{
			double least = std::numeric_limits<double>::infinity();
			for (std::size_t c = 0; c < 4; ++c)
			{
				const math::Vec2d a = corner[c], b = corner[(c + 1) % 4], e = math::normalize(b - a);
				least = std::min(least, (q - a).y * e.x - (q - a).x * e.y);
			}
			return least;
		};

		const int w = captured.width(), h = captured.height(), s = int(table->settings().samples);
		std::size_t clear = 0, wrong = 0, edges = 0;
		double worstEdge = 0;
		for (int y = 0; y < h; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				double least = std::numeric_limits<double>::infinity(), coverage = 0;
				for (int j = 0; j < s; ++j)
				{
					for (int k = 0; k < s; ++k)
					{
						const double depth = inside(table->faces()[0].texel(table->direction(x + (k + 0.5) / s - 0.5, y + (j + 0.5) / s - 0.5)));
						least = std::min(least, std::abs(depth));
						coverage += depth > 0 ? 1.0 / (s * s) : 0.0;
					}
				}
				const image::ColorRGBAf p = testing::pixel(captured, x, y);
				if (least > 2)
				{
					++clear;
					const bool on = coverage == 1.0;
					const bool exact = on ? (p.r == 1.0f && p.b == 1.0f && p.a == 1.0f) : (p.r == 0.25f && p.b == 0.75f && p.a == 0.0f);
					wrong += !exact;
				}
				else
				{
					++edges;
					worstEdge = std::max(worstEdge, std::abs(double(p.a) - coverage));
				}
			}
		}
		INFO(camera::displayName(table->model().distortion()) << ": " << clear << " pixels clear of the edges, " << edges
															  << " at them, worst coverage difference there " << worstEdge);
		CHECK(clear > 10000);
		CHECK(wrong == 0);
		// Measured: 0.13 (Brown-Conrady) to 0.34 (modified Brown-Conrady), on both devices: an edge placed
		// to half a texel, a quarter of a pixel at m = 2, plus a sixteenth for the rays.
		CHECK(worstEdge < 0.5);
	}
}

TEST_CASE("a capture tiled finely is the capture tiled coarsely", "[render][capture][gpu]")
{
	REQUIRE_RENDERER(renderer);
	const Scene scene = litPlane(Lighting{});
	for (int i : {1, 5})
	{
		const camera::CameraModel model = modelOf(testing::strongCamera(i, 0.25));
		CaptureSettings fine;
		fine.maxTileSide = 64;
		const Table coarseTable = tableOf(model);
		const Table fineTable = tableOf(model, fine);
		REQUIRE(fineTable->tiles().size() > coarseTable->tiles().size());
		const image::Image coarse = capture(renderer, scene, coarseTable);
		const image::Image tiled = capture(renderer, scene, fineTable);
		double worst = 0;
		for (int y = 0; y < coarse.height(); ++y)
		{
			for (int x = 0; x < coarse.width(); ++x)
			{
				const double a = testing::pixel(coarse, x, y).r, b = testing::pixel(tiled, x, y).r;
				worst = std::max(worst, std::abs(a - b) / a);
			}
		}
		// Measured: 1.4e-5 to 4.8e-5. Each tile draws the plane's two triangles, 200 m across, through
		// its own clip mapping, so the float interpolation of where a texel lands differs a little.
		INFO(camera::displayName(model.distortion()) << ": " << fineTable->tiles().size() << " tiles against "
													 << coarseTable->tiles().size() << ", worst relative difference " << worst);
		CHECK(worst < 1e-4);
	}
}

TEST_CASE("a capture's tiles are no larger than its device draws, whatever its settings allow", "[render][capture][gpu]")
{
	acm::Device& device = testing::device();
	detail::AssetCache cache(device);
	const std::uint32_t most = cache.maxTileSide();
	const acm::DeviceLimits& limits = device.deviceInfo().limits;
	INFO("a tile at most " << most << " a side on " << device.deviceInfo().name);
	CHECK(most >= 4096);
	CHECK(most <= limits.maxImageDimension2D);
	CHECK(most <= std::min(limits.maxFramebufferWidth, limits.maxFramebufferHeight));
	CHECK(most <= std::min(limits.maxViewportDimensions[0], limits.maxViewportDimensions[1]));

	// A small pinhole, oversampled until its one face is twice as wide as the device draws, its settings
	// allowing a tile four times as wide: built as asked, it would be one tile the device cannot draw.
	camera::CameraModelParameters p;
	p.image = {160, 120};
	p.intrinsics = {150.0, 150.0, 79.5, 59.5};
	p.distortion = camera::NoDistortion{};
	CaptureSettings settings;
	settings.oversampling = 2.0 * most / 160;
	settings.maxTileSide = 4 * most;
	REQUIRE(tableOf(modelOf(p), settings)->tiles().size() == 1);

	const ModelLens lens(std::make_shared<const camera::CameraModel>(modelOf(p)), settings);
	const detail::AssetCache::DeviceRayTableResult uploaded = cache.upload(lens);
	for (const std::string& problem : uploaded.problems)
		UNSCOPED_INFO(problem);
	REQUIRE(uploaded.table);
	CHECK(uploaded.table->source->tiles().size() > 1);
	CHECK(std::max(uploaded.table->largest.width, uploaded.table->largest.height) <= most);
}

TEST_CASE("a model's ray table is built once for every camera through it, and let go with it", "[render][capture][gpu]")
{
	REQUIRE_RENDERER(renderer);
	const Scene scene = litPlane(Lighting{});
	CHECK(renderer.ready(testing::pinhole(64, 48, 40, 31.5, 23.5))); // a pinhole always is
	{
		const auto model = std::make_shared<const camera::CameraModel>(modelOf(testing::strongCamera(5, 0.125)));
		const Camera through(math::RigidTransformd{}, ModelLens(model));
		const Camera turned(math::RigidTransformd{math::angleAxis(0.4, math::Vec3d{0.0, 1.0, 0.0}), {0.0, 0.0, 0.5}}, ModelLens(model));

		// Ready once prepared, for every camera through the model.
		CHECK(renderer.prepare(through).empty());
		CHECK(renderer.ready(through));
		CHECK(renderer.ready(turned));

		// Two cameras through one model, at one setting, draw from one device copy.
		CHECK(renderer.render(scene, through).problems.empty());
		CHECK(renderer.render(scene, turned).problems.empty());
		CHECK(renderer.uploaded().rayTables == 1);

		// Another setting is another table.
		CaptureSettings fewer;
		fewer.samples = 2;
		CHECK(renderer.render(scene, Camera(math::RigidTransformd{}, ModelLens(model, fewer))).problems.empty());
		CHECK(renderer.uploaded().rayTables == 2);
		CHECK(renderer.held().rayTables == 2);
	}

	// Nothing holds the model now, so its tables are let go when the next one is copied.
	const auto other = std::make_shared<const camera::CameraModel>(modelOf(testing::strongCamera(0, 0.125)));
	const RenderResult drawn = renderer.render(scene, Camera(math::RigidTransformd{}, ModelLens(other)));
	for (const std::string& problem : drawn.problems)
		UNSCOPED_INFO(problem);
	CHECK(drawn.problems.empty());
	CHECK(renderer.uploaded().rayTables == 3);
	CHECK(renderer.held().rayTables == 1);
}

TEST_CASE("a model whose ray table is refused is ready, and says why each time it is drawn", "[render][capture][gpu]")
{
	REQUIRE_RENDERER(renderer);
	CaptureSettings exacting; // a tolerance no interpolation meets
	exacting.interpolationTolerance = 1e-12;
	const Camera refused(math::RigidTransformd{}, ModelLens(std::make_shared<const camera::CameraModel>(modelOf(testing::strongCamera(5, 0.125))), exacting));
	CHECK(refused.problems().empty()); // the settings are drawable; the table is what is refused

	const std::vector<std::string> why = renderer.prepare(refused);
	for (const std::string& problem : why)
		UNSCOPED_INFO(problem);
	REQUIRE(why.size() == 1);
	CHECK(why[0].find("interpolate") != std::string::npos);
	CHECK(renderer.ready(refused));
	CHECK(renderer.prepare(refused) == why);

	const RenderResult drawn = renderer.render(litPlane(Lighting{}), refused);
	CHECK_FALSE(drawn.image.valid());
	CHECK(drawn.problems == why);
	CHECK(renderer.uploaded().rayTables == 0);
}

TEST_CASE("a capture refuses a scene, depth range or pose it cannot draw", "[render][capture][gpu]")
{
	REQUIRE_RENDERER(renderer);
	const Table table = tableOf(modelOf(testing::strongCamera(0, 0.125)));
	const Scene scene = litPlane(Lighting{});

	const math::RigidTransformd atRest;
	CHECK(renderer.render(scene, Camera(atRest, table.lens)).problems.empty());
	const auto refusal = [](const RenderResult& result)
	{
		CHECK_FALSE(result.image.valid());
		REQUIRE(result.problems.size() == 1);
		return result.problems[0];
	};
	Scene broken = scene;
	broken.instances.push_back(Instance{nullptr, math::Mat4d{1.0}, {}});
	CHECK(refusal(renderer.render(broken, Camera(atRest, table.lens))).find("mesh") != std::string::npos);
	CHECK(refusal(renderer.render(scene, Camera(atRest, table.lens, DepthRange{0, 100}))).find("depth range") != std::string::npos);
	const math::RigidTransformd lost{math::Quatd{1, 0, 0, 0}, math::Vec3d{std::nan(""), 0, 0}};
	CHECK(refusal(renderer.render(scene, Camera(lost, table.lens))).find("pose") != std::string::npos);
}

TEST_CASE("a capture into a display is the capture of light through lain's sRGB curve, opaque", "[render][capture][gpu]")
{
	// The resolve divides each pixel's sum on the device, into whatever the target holds: a display
	// gets the same light encoded, as its pane shows it.
	REQUIRE_RENDERER(renderer);
	const Table table = tableOf(modelOf(testing::strongCamera(5, 0.25)));
	const Scene scene = boxRoom(Lighting{}, 3, math::Mat3d{1.0});
	const Camera camera(math::RigidTransformd{}, table.lens);
	const image::Image light = capture(renderer, scene, table);
	const RenderResult shown = renderer.render(scene, camera, Target::Kind::Display);
	REQUIRE(shown.problems.empty());
	REQUIRE(shown.image.pixelFormat() == image::PixelFormat::RGBA8);
	CHECK(shown.image.colorSpace() == image::ColorSpace::sRGB);

	const image::TransferCurve srgb = image::transferCurve(image::ColorSpace::sRGB);
	int worst = 0;
	bool opaque = true;
	for (int y = 0; y < light.height(); ++y)
	{
		for (int x = 0; x < light.width(); ++x)
		{
			const image::ColorRGBAf linear = testing::pixel(light, x, y);
			const std::uint8_t* code = shown.image.data() + 4 * (std::size_t(y) * shown.image.width() + x);
			const float channels[3] = {linear.r, linear.g, linear.b};
			for (int c = 0; c < 3; ++c)
			{
				const int want = int(std::lround(srgb.fromLinear(std::clamp(channels[c], 0.0f, 1.0f)) * 255));
				worst = std::max(worst, std::abs(int(code[c]) - want));
			}
			opaque = opaque && code[3] == 255;
		}
	}
	INFO("worst difference in an 8-bit code: " << worst);
	CHECK(worst <= 1);
	CHECK(opaque);
}

TEST_CASE("two targets captured through one model in one command buffer each keep their own picture", "[render][capture][gpu]")
{
	// Each target gathers its own sums, so two captures through one model recorded together, as two
	// panes or two frames in flight would be, add nothing to each other.
	REQUIRE_RENDERER(renderer);
	const Table table = tableOf(modelOf(testing::strongCamera(1, 0.25)));
	const Scene scene = litPlane(Lighting{});
	const Camera near(math::RigidTransformd{}, table.lens);
	const Camera turned(math::RigidTransformd{math::angleAxis(0.3, math::Vec3d{0.0, 1.0, 0.0}), math::Vec3d{0.0, 0.0, 0.5}}, table.lens);
	const image::Image nearAlone = capture(renderer, scene, table);
	const image::Image turnedAlone = capture(renderer, scene, table, turned.worldFromCamera());

	const auto first = std::make_shared<const Target>(*device, Target::Kind::Light, near.image());
	const auto second = std::make_shared<const Target>(*device, Target::Kind::Light, turned.image());
	std::vector<std::string> problems;
	const acm::Error error = device->submitSync(
		[&](acm::CommandBuffer& cmd)
		{
			for (std::string& problem : renderer.record(cmd, first, scene, near))
				problems.push_back(std::move(problem));
			for (std::string& problem : renderer.record(cmd, second, scene, turned))
				problems.push_back(std::move(problem));
		});
	REQUIRE_FALSE(error);
	REQUIRE(problems.empty());

	const image::Image a = first->read();
	const image::Image b = second->read();
	REQUIRE(a.byteSize() == nearAlone.byteSize());
	REQUIRE(b.byteSize() == turnedAlone.byteSize());
	CHECK(std::memcmp(a.data(), nearAlone.data(), a.byteSize()) == 0);
	CHECK(std::memcmp(b.data(), turnedAlone.data(), b.byteSize()) == 0);
}
