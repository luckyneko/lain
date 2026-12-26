// Integration: scenes drawn through a camera model's ray table (ADR-0028) on a real device and read back,
// each judged against what lain's own camera geometry and the shading model say the picture must be: the
// ray table's own sub-sample rays cast on the CPU, never stored pixels; it looks inside a table through
// what the table shows of itself, built here from the model the renderer builds its own from. And how a
// renderer builds a model's table: once while the model stays, waited for or not. SKIPs where the machine
// has no device.

#include "raytable.h"

#include <lain/image/transfercurve.h>
#include <lain/render/renderer.h>
#include <lain/render/testing/gpu.h>
#include <lain/render/testing/rendered.h>
#include <lain/render/testing/testcameras.h>
#include <lain/render/testing/testscene.h>
#include <lain/testing/threadpool.h>

#include <archimedes/acmCommandPool.h>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace lain;
using namespace lain::render;
using render::testing::modelOf;

// A camera model and its ray table as it shows what is inside it: the renderer builds its own from the
// same model, so its rays are this table's.
using Table = std::shared_ptr<const detail::RayTable>;

static Table tableOf(const camera::CameraModel& model)
{
	detail::RayTableResult result = detail::RayTable::build(model);
	UNSCOPED_INFO(result.problem);
	REQUIRE(result.table);
	return std::move(result.table);
}

// Keeps the pool's one worker busy until let go, so what is handed to the pool meanwhile has not begun: a
// ray table asked for then is still being built however fast the machine is.
class HeldWorker
{
public:
	HeldWorker()
		: m_held(task::async([this]()
							 {
								 m_begun.set_value();
								 m_release.get_future().wait(); }))
	{
		m_begun.get_future().wait();
	}
	HeldWorker(const HeldWorker&) = delete;
	HeldWorker& operator=(const HeldWorker&) = delete;
	~HeldWorker()
	{
		m_release.set_value();
		task::waitAll(m_held);
	}

private:
	std::promise<void> m_begun;
	std::promise<void> m_release;
	task::Handle<void> m_held; // last: it uses the two above
};

static constexpr int kSamples = 4; // rays a side per pixel, a target's own default

// `scene` as `table`'s camera sees it from `worldFromCamera`, `samples` rays a side per pixel.
static image::Image drawnThrough(acm::Device& device, Renderer& renderer, const Scene& scene, const Table& table, const math::RigidTransformd& worldFromCamera = {},
								 int samples = kSamples)
{
	return render::testing::rendered(device, renderer, scene, Camera{table->model(), worldFromCamera}, Target::Kind::Light, std::uint32_t(samples));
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
		scene.lights.push_back(Light{light, {1.0f, 1.0f, 1.0f}, radiance});
		scene.ambient = image::ColorRGBf{float(ambient), float(ambient), float(ambient)};
	}
};

// A wide plane `depth` ahead of the camera, facing it, wider than any of the test cameras sees.
static Scene litPlane(const Lighting& lighting, double depth = 2)
{
	Scene scene;
	scene.instances.push_back(placed(render::testing::square(), {0.0, 0.0, depth}, {100.0, 0.0, 0.0}, {0.0, 100.0, 0.0}, {0.0, 0.0, 1.0}));
	lighting.into(scene);
	return scene;
}

// A box room of half-size `half` about the camera, turned by `turn`, every wall matte white.
static Scene boxRoom(const Lighting& lighting, double half, const math::Mat3d& turn)
{
	Scene scene;
	const std::shared_ptr<const mesh::Mesh> square = render::testing::square();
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

static Expected expect(const Table& table, const std::function<std::pair<double, int>(const math::Vec3d&)>& ray, int s = kSamples)
{
	const int w = int(table->model().image().width), h = int(table->model().image().height);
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
			worst = std::max(worst, std::abs(render::testing::pixel(picture, x, y).r - want) / want);
		}
	}
	return worst;
}

// What a ray from the middle of boxRoom(lighting, half, turn) sees, and which wall it met.
static std::function<std::pair<double, int>(const math::Vec3d&)> roomRay(const Lighting& lighting, double half, const math::Mat3d& turn)
{
	return [=](const math::Vec3d& d)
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
	};
}

TEST_CASE("an undistorted camera of many samples a pixel is the mean of one drawn that much finer", "[render][raytable][gpu]")
{
	// The remap's texel convention, bilinear weights and front face, held against the renderer's own
	// rasterising: where the picture is smooth a pixel of 4 x 4 rays is the mean of the 4 x 4 pixels that a
	// camera four times as fine sees there, a half texel's slip apart showing as the light's gradient.
	DEVICE_AND_RENDERER(renderer);
	const camera::CameraModel model = modelOf(render::testing::strongCamera(0, 0.25));
	const Scene scene = litPlane(Lighting{});
	const image::Image picture = drawnThrough(*device, renderer, scene, tableOf(model));
	const image::Image finer =
		render::testing::rendered(*device, renderer, scene, Camera{*camera::scaled(model, {model.image().width * kSamples, model.image().height * kSamples}).model});

	double worst = 0;
	for (int y = 0; y < picture.height(); ++y)
	{
		for (int x = 0; x < picture.width(); ++x)
		{
			double want = 0;
			for (int j = 0; j < kSamples; ++j)
			{
				for (int k = 0; k < kSamples; ++k)
					want += render::testing::pixel(finer, kSamples * x + k, kSamples * y + j).r / double(kSamples * kSamples);
			}
			worst = std::max(worst, std::abs(render::testing::pixel(picture, x, y).r - want) / want);
		}
	}
	INFO("worst relative difference: " << worst);
	CHECK(worst < 3e-4);
}

TEST_CASE("a lit plane through every model is the shading where each of its rays meets it", "[render][raytable][gpu]")
{
	DEVICE_AND_RENDERER(renderer);
	const Lighting lighting;
	const Scene scene = litPlane(lighting);
	for (int i = 0; i < render::testing::kStrongModelCount; ++i)
	{
		const Table table = tableOf(modelOf(render::testing::strongCamera(i, 0.25)));
		const image::Image picture = drawnThrough(*device, renderer, scene, table);
		const Expected expected = expect(table,
										 [&](const math::Vec3d& d)
										 { return std::pair{lighting.at(d * (2 / d.z), {0.0, 0.0, -1.0}), 0}; });
		const double worst = worstRelative(picture, expected);
		// Measured: 3.4e-5 (inverse Brown-Conrady) to 1.3e-4 (the fisheye), on both devices.
		INFO(camera::displayName(table->model().distortion()) << ": worst relative difference " << worst);
		CHECK(worst < 3e-4);
		std::size_t uncovered = 0;
		for (int y = 0; y < picture.height(); ++y)
		{
			for (int x = 0; x < picture.width(); ++x)
				uncovered += render::testing::pixel(picture, x, y).a != 1.0f;
		}
		CHECK(uncovered == 0); // every ray met the plane, so every pixel is covered exactly
	}
}

TEST_CASE("a fisheye in a lit room shows no seam where the intermediate image's faces meet", "[render][raytable][gpu]")
{
	// The room is turned against the camera, so its creases cross the cube's seams rather than lying
	// on them: every seam runs through the middle of a wall, where the picture must be smooth.
	DEVICE_AND_RENDERER(renderer);
	const Lighting lighting{{0.3, -0.2, 0.1}, 3.0, 0.05};
	const math::Mat3d turn = math::mat3_cast(math::angleAxis(0.35, math::Vec3d{0, 1, 0}) * math::angleAxis(0.2, math::Vec3d{1, 0, 0}));
	const double half = 2;
	const Scene scene = boxRoom(lighting, half, turn);
	const Table table = tableOf(modelOf(render::testing::strongCamera(5, 0.25)));
	REQUIRE(table->cube());
	const image::Image picture = drawnThrough(*device, renderer, scene, table);
	const Expected expected = expect(table, roomRay(lighting, half, turn));
	const double worst = worstRelative(picture, expected);
	// Measured: 3.1e-5 to 3.6e-5.
	INFO("worst relative difference " << worst);
	CHECK(worst < 2e-4);
}

TEST_CASE("a picture through a ray table holds everything farther than the near plane, at any angle off a face's axis", "[render][raytable][gpu]")
{
	// A room nearer than the near plane in the middle of each wall and farther toward its corners. A face
	// measures depth along its own axis, so what lies 54 degrees off it is only 0.58 of its distance
	// deep there: drawn with the camera's near plane unscaled, it would be cut away.
	DEVICE_AND_RENDERER(renderer);
	const Lighting lighting{{0.1, 0.1, 0.1}, 1.0, 0.5};
	const math::Mat3d turn = math::mat3_cast(math::angleAxis(0.35, math::Vec3d{0, 1, 0}));
	const double half = 0.9;
	const Table table = tableOf(modelOf(render::testing::strongCamera(5, 0.25)));
	Camera camera{table->model()};
	camera.nearPlane = 1;
	const image::Image picture = render::testing::rendered(*device, renderer, boxRoom(lighting, half, turn), camera, Target::Kind::Light, kSamples);

	const int w = picture.width(), h = picture.height(), s = kSamples;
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
			missing += render::testing::pixel(picture, x, y).a != 1.0f;
		}
	}
	INFO(far << " pixels see only walls farther than 1.05 m");
	CHECK(far > 1000);
	CHECK(missing == 0);
}

// A square 1 m across, 2 m ahead and a little off the axis, white under white ambient light, on a background
// that is not black.
static Scene squareAhead()
{
	Scene scene;
	scene.instances.push_back(placed(render::testing::square(), {0.1, -0.05, 2.0}, {0.5, 0.0, 0.0}, {0.0, 0.5, 0.0}, {0.0, 0.0, 1.0}));
	scene.ambient = image::ColorRGBf{1.0f, 1.0f, 1.0f};
	scene.background = image::ColorRGBf{0.25f, 0.5f, 0.75f};
	return scene;
}

// How far inside squareAhead()'s square (positive) the coordinate `q` of `face` is, in texels: its edges are
// straight there.
static double insideSquare(const detail::RayTable::Face& face, const math::Vec2d& q)
{
	const std::array<math::Vec3d, 4> world = {math::Vec3d{-0.4, -0.55, 2.0}, math::Vec3d{0.6, -0.55, 2.0}, math::Vec3d{0.6, 0.45, 2.0},
											  math::Vec3d{-0.4, 0.45, 2.0}};
	double least = std::numeric_limits<double>::infinity();
	for (std::size_t c = 0; c < 4; ++c)
	{
		const math::Vec2d a = face.texel(world[c]), b = face.texel(world[(c + 1) % 4]), e = math::normalize(b - a);
		least = std::min(least, (q - a).y * e.x - (q - a).x * e.y);
	}
	return least;
}

TEST_CASE("a square's coverage is exact wherever its edges are more than a texel away", "[render][raytable][gpu]")
{
	// Away from the square's edges a pixel's rays are all on it or all off it, and its light and coverage
	// are exactly the surface's or exactly the background's. At its edges the face pass's single sample a
	// texel places the edge to half a texel, which is measured.
	DEVICE_AND_RENDERER(renderer);
	const Scene scene = squareAhead();
	for (int i = 0; i < render::testing::kStrongModelCount - 1; ++i) // the front-face cameras: the square is one convex shape on it
	{
		const Table table = tableOf(modelOf(render::testing::strongCamera(i, 0.25)));
		REQUIRE_FALSE(table->cube());
		const image::Image picture = drawnThrough(*device, renderer, scene, table);

		const int w = picture.width(), h = picture.height(), s = kSamples;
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
						const double depth = insideSquare(table->faces()[0], table->faces()[0].texel(table->direction(x + (k + 0.5) / s - 0.5, y + (j + 0.5) / s - 0.5)));
						least = std::min(least, std::abs(depth));
						coverage += depth > 0 ? 1.0 / (s * s) : 0.0;
					}
				}
				const image::ColorRGBAf p = render::testing::pixel(picture, x, y);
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

TEST_CASE("a pixel of a target of light is the mean of as many rays as the target's samples say", "[render][raytable][gpu]")
{
	// What tells one number of rays from another is a square's edge, through a lens that puts no whole number
	// of texels in a pixel: each ray blends four texels, each on the square or off it by where its centre is.
	// Judged where the rasteriser's own rounding of the edge cannot change which.
	DEVICE_AND_RENDERER(renderer);
	const Table table = tableOf(modelOf(render::testing::strongCamera(4, 0.25)));
	REQUIRE_FALSE(table->cube());
	const detail::RayTable::Face& face = table->faces()[0];
	for (const int s : {1, 2, 3, 4})
	{
		const image::Image picture = drawnThrough(*device, renderer, squareAhead(), table, {}, s);
		double worst = 0;
		std::size_t edges = 0;
		for (int y = 0; y < picture.height(); ++y)
		{
			for (int x = 0; x < picture.width(); ++x)
			{
				double coverage = 0, nearest = std::numeric_limits<double>::infinity();
				for (int ray = 0; ray < s * s; ++ray)
				{
					const math::Vec2d q = face.texel(table->direction(x + (ray % s + 0.5) / s - 0.5, y + (ray / s + 0.5) / s - 0.5));
					const math::Vec2d low = math::floor(q), t = q - low;
					for (int corner = 0; corner < 4; ++corner)
					{
						const int right = corner % 2, down = corner / 2;
						const double depth = insideSquare(face, low + math::Vec2d{right, down});
						nearest = std::min(nearest, std::abs(depth));
						if (depth > 0)
							coverage += (right ? t.x : 1 - t.x) * (down ? t.y : 1 - t.y) / (s * s);
					}
				}
				if (nearest < 0.02)
					continue;
				edges += coverage > 0.01 && coverage < 0.99;
				worst = std::max(worst, std::abs(render::testing::pixel(picture, x, y).a - coverage));
			}
		}
		INFO(s << " rays a side: " << edges << " pixels at an edge, worst coverage difference " << worst);
		CHECK(edges > 100);
		CHECK(worst < 1e-3);
	}
}

TEST_CASE("a picture whose intermediate image takes many tiles shows no seam between them", "[render][raytable][gpu]")
{
	// Four times the resolution, so its one face is wider than a tile both ways. One ray a pixel, which the
	// tiles' seams run between whatever the samples.
	DEVICE_AND_RENDERER(renderer);
	const Lighting lighting;
	const Table table = tableOf(modelOf(render::testing::strongCamera(1, 4)));
	REQUIRE_FALSE(table->cube());
	REQUIRE(table->tiles().size() >= 4);
	const image::Image picture = drawnThrough(*device, renderer, litPlane(lighting), table, {}, 1);
	const Expected expected = expect(table, [&](const math::Vec3d& d)
									 { return std::pair{lighting.at(d * (2 / d.z), {0.0, 0.0, -1.0}), 0}; }, 1);
	const double worst = worstRelative(picture, expected);
	INFO(table->tiles().size() << " tiles, worst relative difference " << worst);
	CHECK(worst < 3e-4);
}

TEST_CASE("a cube-faced picture whose faces take several tiles shows no seam between them", "[render][raytable][gpu]")
{
	// A fisheye strip, so wide that its front face takes more than one tile across, and low, so there is
	// little of it to draw: its picture crosses seams between tiles and between faces.
	DEVICE_AND_RENDERER(renderer);
	camera::CameraModelParameters p = render::testing::strongCamera(5);
	p.image = {2560, 240};
	p.intrinsics = {1040, 1050, 1290.25, 116.75};
	const Table table = tableOf(modelOf(p));
	REQUIRE(table->cube());
	std::array<int, 6> tilesOf{};
	for (const detail::RayTable::Tile& tile : table->tiles())
		++tilesOf[tile.face];
	REQUIRE(*std::max_element(tilesOf.begin(), tilesOf.end()) >= 2);
	const Lighting lighting{{0.3, -0.2, 0.1}, 3.0, 0.05};
	const math::Mat3d turn = math::mat3_cast(math::angleAxis(0.35, math::Vec3d{0, 1, 0}) * math::angleAxis(0.2, math::Vec3d{1, 0, 0}));
	const image::Image picture = drawnThrough(*device, renderer, boxRoom(lighting, 2, turn), table, {}, 1);
	const double worst = worstRelative(picture, expect(table, roomRay(lighting, 2, turn), 1));
	INFO(table->tiles().size() << " tiles, worst relative difference " << worst);
	CHECK(worst < 3e-4);
}

TEST_CASE("a distortion of no strength, through a ray table, is the camera drawn directly", "[render][raytable][gpu]")
{
	// One ray a pixel: the remap's own picture, with no averaging to hide where each ray lands.
	DEVICE_AND_RENDERER(renderer);
	const Scene scene = litPlane(Lighting{});
	camera::CameraModelParameters p = render::testing::strongCamera(0, 0.5);
	const image::Image direct = render::testing::rendered(*device, renderer, scene, Camera{modelOf(p)});
	p.distortion = camera::BrownConrady5{};
	const image::Image remapped = render::testing::rendered(*device, renderer, scene, Camera{modelOf(p)});
	REQUIRE(remapped.byteSize() == direct.byteSize());
	double worst = 0;
	bool covered = true;
	for (int y = 0; y < direct.height(); ++y)
	{
		for (int x = 0; x < direct.width(); ++x)
		{
			const image::ColorRGBAf want = render::testing::pixel(direct, x, y), got = render::testing::pixel(remapped, x, y);
			worst = std::max(worst, std::abs(double(got.r) - want.r) / want.r);
			covered = covered && got.a == 1.0f && want.a == 1.0f;
		}
	}
	INFO("worst relative difference: " << worst);
	CHECK(worst < 3e-4);
	CHECK(covered);
}

TEST_CASE("a renderer drawing through one model after another keeps one ray table on the device", "[render][raytable][gpu]")
{
	// Each model's corners take over half a block of the device's memory, so a second table beside the first
	// would need another block, and blocks are never given back: the count is the most ever needed at once.
	// The models differ by too little to change a tile, so nothing else is made anew.
	lain::testing::ThreadPool pool(1); // before the renderer, which waits for a table still being built as it goes
	DEVICE_AND_RENDERER(renderer);
	camera::CameraModelParameters p;
	p.image = {1920, 1200};
	p.intrinsics = {1500, 1510, 961.25, 598.75};
	Target target(*device, Target::Kind::Light, 1);
	std::size_t blocks = 0;
	for (int i = 0; i < 6; ++i)
	{
		p.distortion = camera::BrownConrady5{-0.01 - 1e-12 * i, 0.0, 0.0, 0.0, 0.0};
		const Camera camera{modelOf(p)};
		Result result;
		const auto frame = [&]()
		{
			REQUIRE_FALSE(device->submitSync([&](acm::CommandBuffer& cmd)
											 { result = renderer.render(cmd, target, Scene{}, camera); }));
		};
		if (i < 3)
			result = renderer.render(target, Scene{}, camera);
		else // frame by frame, the first of which lets the table before go
		{
			{
				const HeldWorker held;
				frame();
				CHECK(result.status == Result::Status::Building);
			}
			while (result.status == Result::Status::Building)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				frame();
			}
		}
		INFO("model " << i << " " << result.reason);
		REQUIRE(result.drawn());
		if (i == 0)
			blocks = device->memoryBlockCount();
		CHECK(device->memoryBlockCount() == blocks);
	}
}

TEST_CASE("a host with a frame to draw is told a camera's ray table is being built, and never waits", "[render][raytable][gpu]")
{
	// Before the renderer, so that it stops after the renderer has gone, as an application stops its pool last:
	// the last frame leaves a table being built, which the renderer waits for as it goes.
	lain::testing::ThreadPool pool(1);
	DEVICE_AND_RENDERER(renderer);
	const Scene scene = litPlane(Lighting{});
	const Camera camera{modelOf(render::testing::strongCamera(5, 0.5))};
	Target target(*device, Target::Kind::Light, 1);
	const auto frame = [&](const Camera& through)
	{
		Result result;
		const acm::Error error = device->submitSync([&](acm::CommandBuffer& cmd)
													{ result = renderer.render(cmd, target, scene, through); });
		REQUIRE_FALSE(error);
		INFO(result.reason);
		REQUIRE(result.status != Result::Status::Refused);
		return result.status;
	};
	{
		const HeldWorker held; // so its build has not begun, whichever frame asks
		CHECK(frame(camera) == Result::Status::Building);
		CHECK(frame(camera) == Result::Status::Building);
		CHECK_FALSE(target.picture().valid());
	}
	while (frame(camera) == Result::Status::Building)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	CHECK(target.picture().extent().width == 320);

	// Built, it serves the camera wherever it moves; and a render that waits needs no second frame.
	Camera moved = camera;
	moved.worldFromCamera = math::RigidTransformd{math::angleAxis(0.4, math::Vec3d{0.0, 1.0, 0.0}), {0.0, 0.0, 0.5}};
	CHECK(frame(moved) == Result::Status::Drawn);
	{
		const HeldWorker held;																		   // so a table that had to be built again would be waited for
		CHECK(frame(Camera{modelOf(render::testing::strongCamera(5, 0.5))}) == Result::Status::Drawn); // made again, the same model
	}
	CHECK(renderer.render(target, scene, Camera{modelOf(render::testing::strongCamera(1, 0.25))}).drawn());
	const HeldWorker held;
	CHECK(frame(camera) == Result::Status::Building); // the one it held was let go
}

TEST_CASE("a model whose ray table is refused says why each time it is drawn through", "[render][raytable][gpu]")
{
	// Near its fold, as test_raytable.cpp has it: accepted as a camera, but misplaced by 0.017 px.
	DEVICE_AND_RENDERER(renderer);
	camera::CameraModelParameters p = render::testing::strongCamera(1);
	p.intrinsics.fx = 534.5;
	p.intrinsics.fy = 1.01 * 534.5;
	p.distortion = camera::BrownConrady5{-0.25, 0.0, 0.0, 0.0, 0.0};
	Target target(*device, Target::Kind::Light);
	for (int i = 0; i < 2; ++i)
	{
		const Result result = renderer.render(target, litPlane(Lighting{}), Camera{modelOf(p)});
		CHECK(result.status == Result::Status::Refused);
		INFO(result.reason);
		CHECK(result.reason.find("distorted") != std::string::npos);
	}
	// And the next camera is drawn.
	CHECK(renderer.render(target, litPlane(Lighting{}), Camera{modelOf(render::testing::strongCamera(1, 0.125))}).drawn());
}

TEST_CASE("a display drawn through a ray table is the light drawn through it, by lain's sRGB curve and opaque", "[render][raytable][gpu]")
{
	// The resolve divides each pixel's sum on the device, into whatever the target holds: a display
	// gets the same light encoded, as its pane shows it.
	DEVICE_AND_RENDERER(renderer);
	const Table table = tableOf(modelOf(render::testing::strongCamera(5, 0.25)));
	const Scene scene = boxRoom(Lighting{}, 3, math::Mat3d{1.0});
	const image::Image light = drawnThrough(*device, renderer, scene, table);
	const image::Image shown = render::testing::rendered(*device, renderer, scene, Camera{table->model()}, Target::Kind::Display, kSamples);
	REQUIRE(shown.pixelFormat() == image::PixelFormat::RGBA8);
	CHECK(shown.colorSpace() == image::ColorSpace::sRGB);

	const image::TransferCurve srgb = image::transferCurve(image::ColorSpace::sRGB);
	int worst = 0;
	bool opaque = true;
	for (int y = 0; y < light.height(); ++y)
	{
		for (int x = 0; x < light.width(); ++x)
		{
			const image::ColorRGBAf linear = render::testing::pixel(light, x, y);
			const std::uint8_t* code = shown.data() + 4 * (std::size_t(y) * shown.width() + x);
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

TEST_CASE("renders through ray tables in one command buffer each keep their own picture", "[render][raytable][gpu]")
{
	// They share the renderer's intermediate image and sums, so each must clear what the one before added
	// and not overtake its reads: two through one model, as two panes would be, then one of another size,
	// whose scratch replaces theirs while the command buffer still needs it.
	DEVICE_AND_RENDERER(renderer);
	const Table table = tableOf(modelOf(render::testing::strongCamera(1, 0.25)));
	const Scene scene = litPlane(Lighting{});
	const Camera near{table->model()};
	Camera turned = near;
	turned.worldFromCamera = math::RigidTransformd{math::angleAxis(0.3, math::Vec3d{0.0, 1.0, 0.0}), math::Vec3d{0.0, 0.0, 0.5}};
	const Camera undistorted{modelOf(render::testing::strongCamera(0, 0.125))};
	const std::array<Camera, 3> cameras{near, turned, undistorted};
	std::array<image::Image, 3> alone;
	for (std::size_t i = 0; i < cameras.size(); ++i)
		alone[i] = render::testing::rendered(*device, renderer, scene, cameras[i], Target::Kind::Light, kSamples);

	std::array<Target, 3> targets{Target(*device, Target::Kind::Light), Target(*device, Target::Kind::Light), Target(*device, Target::Kind::Light)};
	acm::CommandPool pool = device->createCommandPool();
	acm::CommandBuffer cmd = pool.allocate();
	REQUIRE_FALSE(cmd.begin());
	for (std::size_t i = 0; i < cameras.size(); ++i)
	{
		Result result = renderer.render(cmd, targets[i], scene, cameras[i]);
		while (result.status == Result::Status::Building)
			result = renderer.render(cmd, targets[i], scene, cameras[i]);
		INFO(result.reason);
		REQUIRE(result.drawn());
	}
	REQUIRE_FALSE(cmd.end());
	REQUIRE_FALSE(device->submitSync(cmd));
	for (std::size_t i = 0; i < cameras.size(); ++i)
	{
		const image::Image together = targets[i].read();
		REQUIRE(together.byteSize() == alone[i].byteSize());
		CHECK(std::memcmp(together.data(), alone[i].data(), together.byteSize()) == 0);
	}
}
